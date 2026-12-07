#include <fincore/optimization/frontier.hpp>

#include "portfolio_solver.hpp"

#include <fincore/detail/optimization.hpp>
#include <fincore/error.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>
#include <vector>

namespace fincore {
namespace {

using detail::portfolio_problem;
using detail::solver_constraints;

// Jacobi rotations drive the off-diagonals away; acceptance is deliberately
// tolerant (relative asymmetry up to 1e-10, diagonals down to -1e-10) because
// the question is whether the quadratic solver downstream can be trusted, not
// whether the matrix is strictly positive definite.
bool positive_semidefinite(std::vector<double> matrix,
                           const std::size_t assets) {
    double max_diag = 0.0;
    for (std::size_t row = 0; row < assets; ++row) {
        for (std::size_t column = 0; column < assets; ++column) {
            const double val = matrix[row * assets + column];
            if (!std::isfinite(val)) {
                return false;
            }
            if (std::abs(val - matrix[column * assets + row]) >
                1e-10 * std::max(1.0, std::abs(val))) {
                return false;
            }
        }
        max_diag = std::max(max_diag, std::abs(matrix[row * assets + row]));
    }
    const double scale = std::max(1.0, max_diag);
    for (std::size_t step = 0; step < assets; ++step) {
        std::size_t piv = step;
        double best = matrix[step * assets + step];
        for (std::size_t i = step; i < assets; ++i) {
            const double d = matrix[i * assets + i];
            if (d < -1e-10 * scale) {
                return false;
            }
            if (d > best) {
                best = d;
                piv = i;
            }
        }
        if (best <= 1e-13 * scale) {
            for (std::size_t i = step; i < assets; ++i) {
                for (std::size_t j = i; j < assets; ++j) {
                    if (std::abs(matrix[i * assets + j]) > 1e-9 * scale) {
                        return false;
                    }
                }
            }
            return true;
        }
        if (piv != step) {
            for (std::size_t c = 0; c < assets; ++c) {
                std::swap(matrix[step * assets + c], matrix[piv * assets + c]);
            }
            for (std::size_t r = 0; r < assets; ++r) {
                std::swap(matrix[r * assets + step], matrix[r * assets + piv]);
            }
        }
        const double inv_piv = 1.0 / matrix[step * assets + step];
        for (std::size_t i = step + 1U; i < assets; ++i) {
            const double factor = matrix[i * assets + step] * inv_piv;
            for (std::size_t j = i; j < assets; ++j) {
                const double updated =
                    matrix[i * assets + j] - factor * matrix[step * assets + j];
                matrix[i * assets + j] = updated;
                matrix[j * assets + i] = updated;
            }
        }
    }
    return true;
}

frontier_point_diagnostics diagnostics_for(
    const portfolio_problem& problem,
    const solver_constraints& constraints,
    const std::vector<double>& weights,
    const frontier_solver solver) {
    frontier_point_diagnostics diagnostics;
    diagnostics.solver = solver;
    diagnostics.sum_residual = std::abs(
        std::accumulate(weights.begin(), weights.end(), 0.0) - 1.0);
    for (const double weight : weights) {
        diagnostics.lower_bound_residual = std::max(
            diagnostics.lower_bound_residual, constraints.lower - weight);
        diagnostics.upper_bound_residual = std::max(
            diagnostics.upper_bound_residual, weight - constraints.upper);
    }
    if (constraints.has_target_return) {
        diagnostics.target_return_residual = std::abs(
            detail::portfolio_return(problem, weights) -
            constraints.target_return);
    }
    return diagnostics;
}

}  // namespace

efficient_frontier_result efficient_frontier(
    const dataframe& returns, const frontier_config& config) {
    if (returns.get_index().empty()) {
        throw input_error{"returns must be a non-empty DataFrame"};
    }
    if (returns.get_index().size() < 2U) {
        throw input_error{
            "At least 2 observations are required for frontier computation"};
    }
    if (config.n_points < 2U) {
        throw input_error{"n_points must be >= 2"};
    }
    if (!std::isfinite(config.max_weight) || config.max_weight <= 0.0) {
        throw input_error{"max_weight must be > 0"};
    }
    if (!std::isfinite(config.periods_per_year) ||
        config.periods_per_year <= 0.0) {
        throw input_error{
            "periods_per_year must be a positive finite value"};
    }
    if (!std::isfinite(config.risk_free_rate)) {
        throw input_error{"risk_free_rate must be finite"};
    }

    const auto problem =
        detail::load_portfolio_problem(returns, config.periods_per_year);
    const std::size_t assets = problem.mean.size();
    if (assets < 2U) {
        throw input_error{
            "At least 2 assets required for frontier computation"};
    }
    if (!positive_semidefinite(problem.covariance, assets)) {
        throw optimization_error{
            "covariance matrix is not positive semidefinite"};
    }

    solver_constraints constraints;
    constraints.lower = config.short_allowed ? -config.max_weight : 0.0;
    constraints.upper = config.max_weight;
    if (static_cast<double>(assets) * config.max_weight < 1.0 - 1e-12) {
        throw optimization_error{
            "weight bounds are infeasible: the sum of maximum asset weights "
            "is below 1"};
    }

    efficient_frontier_result result;
    result.asset_names = problem.asset_names;
    result.periods_per_year = config.periods_per_year;

    const std::vector<double> linear(assets, 0.0);
    const std::vector<double> start(assets,
                                    1.0 / static_cast<double>(assets));
    const auto mv_weights =
        detail::solve_box_equality_qp(problem, constraints, linear, start);
    detail::validate_weights(problem, constraints, mv_weights,
                             "min_variance");
    result.min_variance.weights = mv_weights;
    result.min_variance.expected_return =
        detail::portfolio_return(problem, mv_weights);
    result.min_variance.volatility =
        detail::portfolio_volatility(problem, mv_weights);
    result.min_variance_diagnostics = diagnostics_for(
        problem, constraints, mv_weights, frontier_solver::min_variance);

    const auto ms = detail::solve_max_sharpe_box(
        problem, constraints, config.risk_free_rate, mv_weights);
    detail::validate_weights(problem, constraints, ms, "max_sharpe");
    result.max_sharpe.weights = ms;
    result.max_sharpe.expected_return =
        detail::portfolio_return(problem, ms);
    result.max_sharpe.volatility =
        detail::portfolio_volatility(problem, ms);
    result.max_sharpe_ratio =
        result.max_sharpe.volatility > 1e-12
            ? (result.max_sharpe.expected_return - config.risk_free_rate) /
                  result.max_sharpe.volatility
            : 0.0;
    result.max_sharpe_diagnostics = diagnostics_for(
        problem, constraints, ms, frontier_solver::projected_gradient);

    const auto maximum_weights = detail::greedy_bounded_return_portfolio(
        problem, constraints.lower, constraints.upper, true);
    const double sum_max =
        std::accumulate(maximum_weights.begin(), maximum_weights.end(), 0.0);
    if (std::abs(sum_max - 1.0) > 1e-10) {
        throw optimization_error{
            "weight bounds cannot produce a fully invested portfolio"};
    }
    detail::validate_weights(problem, constraints, maximum_weights,
                             "max_return_endpoint");
    const double minimum_return = result.min_variance.expected_return;
    const double maximum_return =
        detail::portfolio_return(problem, maximum_weights);
    // A span this small means every target asks the solver for the book it
    // already returned, so the whole sweep collapses onto min-variance rather
    // than emitting points that differ only by tolerance noise.
    const bool degenerate =
        std::abs(maximum_return - minimum_return) <= 1e-12;

    result.frontier_returns.resize(config.n_points);
    result.frontier_volatilities.resize(config.n_points);
    result.frontier_sharpe.resize(config.n_points);
    result.frontier_weights.resize(config.n_points);
    result.frontier_diagnostics.reserve(config.n_points);

    std::vector<double> previous = mv_weights;
    for (std::size_t point = 0; point < config.n_points; ++point) {
        const double fraction =
            static_cast<double>(point) /
            static_cast<double>(config.n_points - 1U);
        const double target =
            minimum_return + fraction * (maximum_return - minimum_return);
        std::vector<double> weights;
        frontier_solver solver = frontier_solver::projected_gradient;
        // Only interior points pay for a solve, and each starts from the
        // previous (lower-target) portfolio rather than equal weights, so the
        // sweep walks the frontier instead of re-converging from scratch.
        if (degenerate) {
            weights = mv_weights;
            solver = frontier_solver::min_variance_degenerate;
        } else if (point == 0U) {
            weights = mv_weights;
            solver = frontier_solver::min_variance;
        } else if (point + 1U == config.n_points) {
            weights = maximum_weights;
            solver = frontier_solver::bounded_linear_max_return;
        } else {
            solver_constraints target_constraints = constraints;
            target_constraints.has_target_return = true;
            target_constraints.target_return = target;
            weights = detail::solve_box_equality_qp(
                problem, target_constraints, linear, previous);
            detail::validate_weights(problem, target_constraints, weights,
                                     "frontier_point");
        }
        // Diagnostics have to describe the constraint set the solver actually
        // faced, so a target-return residual is recorded only for interior
        // points, which are the only ones solved against a target.
        solver_constraints point_constraints = constraints;
        if (!degenerate && point != 0U &&
            point + 1U != config.n_points) {
            point_constraints.has_target_return = true;
            point_constraints.target_return = target;
        }
        result.frontier_weights[point] = weights;
        result.frontier_returns[point] =
            detail::portfolio_return(problem, weights);
        result.frontier_volatilities[point] =
            detail::portfolio_volatility(problem, weights);
        result.frontier_sharpe[point] =
            result.frontier_volatilities[point] > 1e-12
                ? (result.frontier_returns[point] - config.risk_free_rate) /
                      result.frontier_volatilities[point]
                : 0.0;
        result.frontier_diagnostics.push_back(
            diagnostics_for(problem, point_constraints, weights, solver));
        previous = std::move(weights);
    }
    return result;
}

}  // namespace fincore
