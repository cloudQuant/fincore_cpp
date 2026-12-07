#include <fincore/optimization/risk_parity.hpp>

#include "portfolio_solver.hpp"

#include <fincore/error.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <vector>

namespace fincore {
namespace {

using detail::portfolio_problem;
using detail::solver_constraints;
using detail::solver_objective;

bool try_solve_spinu_ccd(const portfolio_problem& problem,
                         const std::vector<double>& budget,
                         const solver_constraints& constraints,
                         const std::size_t max_iter,
                         std::vector<double>& out_weights) {
    const std::size_t n = problem.mean.size();
    if (n == 0U) {
        return false;
    }
    double trace = 0.0;
    for (std::size_t i = 0U; i < n; ++i) {
        const double diag = problem.covariance[i * n + i];
        if (!(diag > 1e-18) || !(budget[i] > 0.0)) {
            return false;
        }
        trace += diag;
    }

    // Initialize x_i = 1 / sqrt(Sigma_ii), scaled so x^T Sigma x ~= 1.
    std::vector<double> x(n, 0.0);
    for (std::size_t i = 0U; i < n; ++i) {
        x[i] = std::sqrt(budget[i] / problem.covariance[i * n + i]);
    }
    std::vector<double> sx = detail::covariance_product(problem, x);
    double quad = 0.0;
    for (std::size_t i = 0U; i < n; ++i) {
        quad += x[i] * sx[i];
    }
    if (quad > 1e-18 && std::isfinite(quad)) {
        const double inv_scale = 1.0 / std::sqrt(quad);
        for (std::size_t i = 0U; i < n; ++i) {
            x[i] *= inv_scale;
            sx[i] *= inv_scale;
        }
    } else {
        const double init = 1.0 / std::sqrt(std::max(trace, 1e-12));
        std::fill(x.begin(), x.end(), init);
        sx = detail::covariance_product(problem, x);
    }

    const std::size_t max_sweeps =
        std::clamp<std::size_t>(max_iter * 8U, 128U, 20000U);
    bool converged = false;
    for (std::size_t sweep = 0U; sweep < max_sweeps; ++sweep) {
        for (std::size_t i = 0U; i < n; ++i) {
            const double d_ii = problem.covariance[i * n + i];
            const double old_xi = x[i];
            const double r_i = sx[i] - d_ii * old_xi;
            const double disc = std::sqrt(std::max(0.0, r_i * r_i + 4.0 * d_ii * budget[i]));
            const double new_xi =
                (r_i <= 0.0) ? (-r_i + disc) / (2.0 * d_ii)
                             : (2.0 * budget[i]) / (r_i + disc);
            if (!(new_xi > 0.0) || !std::isfinite(new_xi)) {
                return false;
            }
            const double delta = new_xi - old_xi;
            x[i] = new_xi;
            if (delta != 0.0) {
                const double* col_row = problem.covariance.data() + i * n;
                for (std::size_t j = 0U; j < n; ++j) {
                    sx[j] += delta * col_row[j];
                }
            }
        }
        if ((sweep & 31U) == 31U) {
            sx = detail::covariance_product(problem, x);
        }
        double max_kkt = 0.0;
        for (std::size_t i = 0U; i < n; ++i) {
            max_kkt = std::max(max_kkt, std::abs(x[i] * sx[i] - budget[i]));
        }
        if (max_kkt <= 1e-13) {
            converged = true;
            break;
        }
    }
    if (!converged) {
        return false;
    }

    const double sum_x = std::accumulate(x.begin(), x.end(), 0.0);
    if (!(sum_x > 1e-15) || !std::isfinite(sum_x)) {
        return false;
    }
    out_weights.resize(n);
    for (std::size_t i = 0U; i < n; ++i) {
        const double w_i = x[i] / sum_x;
        if (w_i < constraints.lower || w_i > constraints.upper) {
            return false;
        }
        out_weights[i] = w_i;
    }
    return true;
}

}  // namespace

risk_parity_result risk_parity(
    const dataframe& returns,
    std::optional<std::vector<double>> risk_budget,
    const std::size_t max_iter) {
    if (returns.get_index().empty()) {
        throw input_error{"returns must be a non-empty DataFrame"};
    }
    if (returns.get_index().size() < 2U) {
        throw input_error{
            "At least 2 observations are required for risk parity"};
    }
    if (max_iter < 1U) {
        throw input_error{"max_iter must be >= 1"};
    }

    const auto problem = detail::load_portfolio_problem(returns, 252.0);
    const std::size_t assets = problem.mean.size();
    std::vector<double> budget(assets, 1.0 / static_cast<double>(assets));
    if (risk_budget.has_value()) {
        if (risk_budget->size() != assets) {
            throw input_error{
                "risk_budget length must match number of assets"};
        }
        budget = *risk_budget;
        for (const double value : budget) {
            if (!std::isfinite(value)) {
                throw input_error{
                    "risk_budget contains NaN or infinite values"};
            }
            if (value < 0.0) {
                throw input_error{"risk_budget must be non-negative"};
            }
        }
        double total = 0.0;
        for (const double value : budget) {
            total += value;
        }
        if (total <= 0.0) {
            throw input_error{"risk_budget must have a positive sum"};
        }
        for (double& value : budget) {
            value /= total;
        }
    }

    solver_constraints constraints;
    // A strictly positive lower bound keeps every risk-contribution share
    // defined; a zero weight would make the normalized comparison 0/0.
    constraints.lower = 1e-6;
    constraints.upper = 1.0;

    std::vector<double> weights;
    if (!try_solve_spinu_ccd(problem, budget, constraints, max_iter, weights)) {
        solver_objective objective;
        objective.value = [&problem, &budget](const std::vector<double>& w) {
            const double variance = detail::portfolio_variance(problem, w);
            if (variance < 1e-16) {
                return 1e6;
            }
            const auto marginal = detail::covariance_product(problem, w);
            double error = 0.0;
            for (std::size_t i = 0U; i < w.size(); ++i) {
                const double diff = (w[i] * marginal[i]) / variance - budget[i];
                error += diff * diff;
            }
            return error;
        };
        objective.gradient = [&problem, &budget](const std::vector<double>& w) {
            const std::size_t n = w.size();
            const double variance = detail::portfolio_variance(problem, w);
            if (variance < 1e-16) {
                return std::vector<double>(n, 0.0);
            }
            const auto marginal = detail::covariance_product(problem, w);
            std::vector<double> err(n, 0.0);
            std::vector<double> ew(n, 0.0);
            double gamma = 0.0;
            for (std::size_t i = 0U; i < n; ++i) {
                const double u_i = (w[i] * marginal[i]) / variance;
                err[i] = u_i - budget[i];
                ew[i] = err[i] * w[i];
                gamma += err[i] * u_i;
            }
            const auto sigma_ew = detail::covariance_product(problem, ew);
            std::vector<double> grad(n, 0.0);
            const double scale = 2.0 / variance;
            for (std::size_t k = 0U; k < n; ++k) {
                grad[k] = scale *
                          (err[k] * marginal[k] + sigma_ew[k] -
                           2.0 * gamma * marginal[k]);
            }
            return grad;
        };

        std::vector<double> start(assets, 1.0 / static_cast<double>(assets));
        weights = detail::minimize_projected(problem, constraints, objective,
                                             std::move(start), max_iter);
    }

    detail::validate_weights(problem, constraints, weights, "risk_parity");
    const double total =
        std::accumulate(weights.begin(), weights.end(), 0.0);
    if (std::abs(total) < 1e-12 || total < 0.0) {
        throw optimization_error{
            "Cannot normalize risk-parity weights: sum is too close to zero"};
    }
    for (double& weight : weights) {
        weight /= total;
    }

    risk_parity_result result;
    result.asset_names = problem.asset_names;
    result.volatility = detail::portfolio_volatility(problem, weights);
    result.weights = weights;
    result.risk_contributions.assign(assets, 0.0);
    if (result.volatility > 1e-15) {
        const auto marginal = detail::covariance_product(problem, weights);
        for (std::size_t index = 0; index < assets; ++index) {
            result.risk_contributions[index] =
                weights[index] * marginal[index] / result.volatility;
        }
    }
    return result;
}

}  // namespace fincore
