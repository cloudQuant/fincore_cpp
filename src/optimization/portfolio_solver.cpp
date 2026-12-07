#include "portfolio_solver.hpp"

#include <fincore/detail/optimization.hpp>
#include <fincore/error.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <typeinfo>

namespace fincore::detail {
namespace {

constexpr std::size_t npos = std::numeric_limits<std::size_t>::max();

double dot(const std::vector<double>& left,
           const std::vector<double>& right) {
    double total = 0.0;
    for (std::size_t index = 0; index < left.size(); ++index) {
        total += left[index] * right[index];
    }
    return total;
}

bool cholesky_factor_inplace(std::vector<double>& mat, const std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j <= i; ++j) {
            double sum = mat[i * n + j];
            const double* row_i = mat.data() + i * n;
            const double* row_j = mat.data() + j * n;
            for (std::size_t k = 0; k < j; ++k) {
                sum -= row_i[k] * row_j[k];
            }
            if (i == j) {
                if (!(sum > 0.0) || !std::isfinite(sum)) {
                    return false;
                }
                mat[i * n + i] = std::sqrt(sum);
            } else {
                mat[i * n + j] = sum / mat[j * n + j];
            }
        }
    }
    return true;
}

void cholesky_solve(const std::vector<double>& chol, const std::size_t n,
                    const double* rhs, double* out) {
    for (std::size_t i = 0; i < n; ++i) {
        double sum = rhs[i];
        const double* row_i = chol.data() + i * n;
        for (std::size_t k = 0; k < i; ++k) {
            sum -= row_i[k] * out[k];
        }
        out[i] = sum / row_i[i];
    }
    for (std::size_t rev = 0; rev < n; ++rev) {
        const std::size_t i = n - 1U - rev;
        double sum = out[i];
        for (std::size_t k = i + 1U; k < n; ++k) {
            sum -= chol[k * n + i] * out[k];
        }
        out[i] = sum / chol[i * n + i];
    }
}

double penalty_value(const portfolio_problem& problem,
                     const solver_constraints& constraints,
                     const std::vector<double>& weights) {
    double total = 0.0;
    if (constraints.has_target_return) {
        const double residual =
            portfolio_return(problem, weights) - constraints.target_return;
        total += residual * residual;
    }
    if (constraints.has_target_volatility) {
        const double excess =
            portfolio_volatility(problem, weights) -
            constraints.target_volatility;
        if (excess > 0.0) {
            total += excess * excess;
        }
    }
    for (const auto& sector : constraints.sectors) {
        double allocation = 0.0;
        for (const std::size_t index : sector.indices) {
            allocation += weights[index];
        }
        const double below = std::max(0.0, sector.lower - allocation);
        const double above = std::max(0.0, allocation - sector.upper);
        total += below * below + above * above;
    }
    return total;
}

std::vector<double> penalty_gradient(
    const portfolio_problem& problem,
    const solver_constraints& constraints,
    const std::vector<double>& weights) {
    const std::size_t count = weights.size();
    std::vector<double> gradient(count, 0.0);
    if (constraints.has_target_return) {
        const double residual =
            portfolio_return(problem, weights) - constraints.target_return;
        for (std::size_t index = 0; index < count; ++index) {
            gradient[index] += 2.0 * residual * problem.mean[index];
        }
    }
    if (constraints.has_target_volatility) {
        const double volatility = portfolio_volatility(problem, weights);
        const double excess = volatility - constraints.target_volatility;
        if (excess > 0.0 && volatility > 1e-15) {
            const auto marginal = covariance_product(problem, weights);
            for (std::size_t index = 0; index < count; ++index) {
                gradient[index] +=
                    2.0 * excess * marginal[index] / volatility;
            }
        }
    }
    for (const auto& sector : constraints.sectors) {
        double allocation = 0.0;
        for (const std::size_t index : sector.indices) {
            allocation += weights[index];
        }
        if (allocation < sector.lower) {
            for (const std::size_t index : sector.indices) {
                gradient[index] -= 2.0 * (sector.lower - allocation);
            }
        } else if (allocation > sector.upper) {
            for (const std::size_t index : sector.indices) {
                gradient[index] += 2.0 * (allocation - sector.upper);
            }
        }
    }
    return gradient;
}

}  // namespace

portfolio_problem load_portfolio_problem(const dataframe& returns,
                                         const double periods_per_year) {
    const auto& index = returns.get_index();
    if (index.size() < 2U) {
        throw input_error{
            "returns must contain at least 2 observations"};
    }
    const auto columns = returns.get_columns_info<double>();
    std::vector<std::string> names;
    std::vector<const std::vector<double>*> column_ptrs;
    names.reserve(columns.size());
    column_ptrs.reserve(columns.size());
    for (const auto& info : columns) {
        if (std::get<2>(info) != typeid(double)) {
            continue;
        }
        const std::string name{std::get<0>(info).c_str()};
        if (name.empty()) {
            throw input_error{"return column names must not be empty"};
        }
        const auto& values = returns.get_column<double>(name.c_str());
        if (values.size() != index.size()) {
            throw input_error{
                "return columns must match the frame index length"};
        }
        for (const double value : values) {
            if (!std::isfinite(value)) {
                throw input_error{
                    "returns contains NaN or infinite values"};
            }
        }
        names.push_back(name);
        column_ptrs.push_back(&values);
    }
    if (names.empty()) {
        throw input_error{"returns must contain at least one double column"};
    }

    const std::size_t observations = index.size();
    const std::size_t assets = names.size();
    portfolio_problem problem;
    problem.asset_names = std::move(names);
    problem.observations = observations;
    problem.mean.assign(assets, 0.0);
    problem.covariance.assign(assets * assets, 0.0);

    std::vector<double> centered(assets * observations, 0.0);
    const double inv_obs = 1.0 / static_cast<double>(observations);
    for (std::size_t asset = 0; asset < assets; ++asset) {
        const double* src = column_ptrs[asset]->data();
        double total = 0.0;
        for (std::size_t obs = 0; obs < observations; ++obs) {
            total += src[obs];
        }
        const double raw_mean = total * inv_obs;
        problem.mean[asset] = raw_mean * periods_per_year;
        double* dst = centered.data() + asset * observations;
        for (std::size_t obs = 0; obs < observations; ++obs) {
            dst[obs] = src[obs] - raw_mean;
        }
    }

    const double cov_scale =
        periods_per_year / static_cast<double>(observations - 1U);
    for (std::size_t row = 0; row < assets; ++row) {
        const double* left = centered.data() + row * observations;
        for (std::size_t column = row; column < assets; ++column) {
            const double* right = centered.data() + column * observations;
            double total = 0.0;
            for (std::size_t obs = 0; obs < observations; ++obs) {
                total += left[obs] * right[obs];
            }
            const double cov = total * cov_scale;
            problem.covariance[row * assets + column] = cov;
            problem.covariance[column * assets + row] = cov;
        }
    }
    return problem;
}

double portfolio_return(const portfolio_problem& problem,
                        const std::vector<double>& weights) {
    return dot(problem.mean, weights);
}

double portfolio_variance(const portfolio_problem& problem,
                          const std::vector<double>& weights) {
    const std::size_t assets = weights.size();
    double total = 0.0;
    for (std::size_t row = 0; row < assets; ++row) {
        const double* cov_row = problem.covariance.data() + row * assets;
        double row_dot = 0.0;
        for (std::size_t col = 0; col < assets; ++col) {
            row_dot += cov_row[col] * weights[col];
        }
        total += weights[row] * row_dot;
    }
    return total;
}

double portfolio_volatility(const portfolio_problem& problem,
                            const std::vector<double>& weights) {
    const double variance = portfolio_variance(problem, weights);
    return variance > 0.0 ? std::sqrt(variance) : 0.0;
}

std::vector<double> covariance_product(
    const portfolio_problem& problem, const std::vector<double>& weights) {
    const std::size_t assets = weights.size();
    std::vector<double> product(assets, 0.0);
    for (std::size_t row = 0; row < assets; ++row) {
        const double* cov_row = problem.covariance.data() + row * assets;
        double acc = 0.0;
        for (std::size_t column = 0; column < assets; ++column) {
            acc += cov_row[column] * weights[column];
        }
        product[row] = acc;
    }
    return product;
}

std::vector<double> greedy_bounded_return_portfolio(
    const portfolio_problem& problem, const double lower, const double upper,
    const bool maximize_return) {
    const std::size_t n = problem.mean.size();
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), 0U);
    std::stable_sort(order.begin(), order.end(),
                     [&problem, maximize_return](const std::size_t a,
                                                 const std::size_t b) {
                         return maximize_return
                                    ? (problem.mean[a] > problem.mean[b])
                                    : (problem.mean[a] < problem.mean[b]);
                     });
    std::vector<double> w(n, lower);
    double remaining = 1.0 - static_cast<double>(n) * lower;
    const double capacity = std::max(0.0, upper - lower);
    for (const std::size_t idx : order) {
        if (remaining <= 0.0) {
            break;
        }
        const double add = std::min(capacity, remaining);
        w[idx] += add;
        remaining -= add;
    }
    return w;
}

std::vector<double> solve_box_equality_qp(
    const portfolio_problem& problem,
    const solver_constraints& constraints,
    const std::vector<double>& linear,
    const std::vector<double>& start) {
    const std::size_t n = problem.mean.size();
    const double lower = constraints.lower;
    const double upper = constraints.upper;
    if (n == 0U) {
        return {};
    }
    if (upper <= lower + 1e-15) {
        return std::vector<double>(n, lower);
    }

    std::vector<double> w;
    if (!constraints.has_target_return) {
        w = project_onto_simplex(start, lower, upper, 1.0);
    } else {
        const auto w_min =
            greedy_bounded_return_portfolio(problem, lower, upper, false);
        const auto w_max =
            greedy_bounded_return_portfolio(problem, lower, upper, true);
        const double r_min = portfolio_return(problem, w_min);
        const double r_max = portfolio_return(problem, w_max);
        const double target = constraints.target_return;
        const double r_tol = 1e-14 * std::max(1.0, std::fabs(target));

        if (r_max - r_min <= r_tol) {
            return w_min;
        }
        if (target <= r_min + r_tol) {
            return w_min;
        }
        if (target >= r_max - r_tol) {
            return w_max;
        }

        const double theta =
            std::clamp((target - r_min) / (r_max - r_min), 0.0, 1.0);
        std::vector<double> w_chord(n);
        for (std::size_t i = 0; i < n; ++i) {
            w_chord[i] = (1.0 - theta) * w_min[i] + theta * w_max[i];
        }

        auto w_warm = project_onto_simplex(start, lower, upper, 1.0);
        const double r_warm = portfolio_return(problem, w_warm);
        if (std::fabs(r_warm - target) > 1e-15) {
            if (r_warm < target && r_max > r_warm + 1e-15) {
                const double tau =
                    std::clamp((target - r_warm) / (r_max - r_warm), 0.0, 1.0);
                for (std::size_t i = 0; i < n; ++i) {
                    w_warm[i] = (1.0 - tau) * w_warm[i] + tau * w_max[i];
                }
            } else if (r_warm > target && r_warm > r_min + 1e-15) {
                const double tau =
                    std::clamp((r_warm - target) / (r_warm - r_min), 0.0, 1.0);
                for (std::size_t i = 0; i < n; ++i) {
                    w_warm[i] = (1.0 - tau) * w_warm[i] + tau * w_min[i];
                }
            } else {
                w_warm = w_chord;
            }
        }
        std::size_t interior_cnt = 0U;
        const double warm_eps = 1e-14 * std::max(1.0, upper - lower);
        for (std::size_t i = 0; i < n; ++i) {
            if (w_warm[i] > lower + warm_eps && w_warm[i] < upper - warm_eps) {
                ++interior_cnt;
            }
        }
        w.resize(n);
        if (interior_cnt >= 2U) {
            for (std::size_t i = 0; i < n; ++i) {
                w[i] = std::clamp(w_warm[i], lower, upper);
            }
        } else {
            for (std::size_t i = 0; i < n; ++i) {
                w[i] = std::clamp(0.99 * w_warm[i] + 0.01 * w_chord[i],
                                  lower, upper);
            }
        }
    }

    double trace_h = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        trace_h += 2.0 * problem.covariance[i * n + i];
    }
    const double h_scale =
        std::max(1e-8, trace_h / static_cast<double>(n));
    const double reg_delta = 1e-9 * h_scale;
    const double kkt_tol = 1e-11 * std::max(1.0, h_scale);
    const double bound_eps = 1e-14 * std::max(1.0, upper - lower);

    std::vector<int> state(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        if (w[i] <= lower + bound_eps) {
            state[i] = -1;
            w[i] = lower;
        } else if (w[i] >= upper - bound_eps) {
            state[i] = +1;
            w[i] = upper;
        }
    }

    const bool has_ret = constraints.has_target_return;
    const std::size_t m_eq = has_ret ? 2U : 1U;
    const std::size_t max_iters = 20U * n + 64U;

    std::vector<std::size_t> free_idx;
    free_idx.reserve(n);
    std::vector<double> grad(n, 0.0);
    std::vector<double> sub_h;
    std::vector<double> rhs_ones;
    std::vector<double> rhs_mu;
    std::vector<double> rhs_neg_g;
    std::vector<double> y0;
    std::vector<double> y1;
    std::vector<double> z;
    std::vector<double> step_p;

    for (std::size_t iter = 0; iter < max_iters; ++iter) {
        free_idx.clear();
        double sum_w = 0.0;
        double ret_w = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            if (state[i] == -1) {
                w[i] = lower;
            } else if (state[i] == +1) {
                w[i] = upper;
            } else {
                free_idx.push_back(i);
            }
            sum_w += w[i];
            ret_w += problem.mean[i] * w[i];
        }

        for (std::size_t i = 0; i < n; ++i) {
            const double* cov_row = problem.covariance.data() + i * n;
            double acc = 0.0;
            for (std::size_t j = 0; j < n; ++j) {
                acc += cov_row[j] * w[j];
            }
            grad[i] = 2.0 * acc + (i < linear.size() ? linear[i] : 0.0);
        }

        const double r0 = 1.0 - sum_w;
        const double r1 = has_ret ? (constraints.target_return - ret_w) : 0.0;
        const std::size_t k = free_idx.size();

        bool degenerate = (k < m_eq);
        double nu0 = 0.0;
        double nu1 = 0.0;

        if (!degenerate) {
            sub_h.assign(k * k, 0.0);
            rhs_ones.assign(k, 1.0);
            rhs_neg_g.resize(k);
            if (has_ret) {
                rhs_mu.resize(k);
            }
            double g_bar = 0.0;
            for (std::size_t a = 0; a < k; ++a) {
                g_bar += grad[free_idx[a]];
            }
            g_bar /= static_cast<double>(k);

            for (std::size_t a = 0; a < k; ++a) {
                const std::size_t ia = free_idx[a];
                rhs_neg_g[a] = -(grad[ia] - g_bar);
                if (has_ret) {
                    rhs_mu[a] = problem.mean[ia];
                }
                const double* cov_ia = problem.covariance.data() + ia * n;
                for (std::size_t b = 0; b <= a; ++b) {
                    const std::size_t ib = free_idx[b];
                    double val = 2.0 * cov_ia[ib];
                    if (a == b) {
                        val += reg_delta;
                    }
                    sub_h[a * k + b] = val;
                    sub_h[b * k + a] = val;
                }
            }

            if (!cholesky_factor_inplace(sub_h, k)) {
                degenerate = true;
            } else {
                y0.resize(k);
                z.resize(k);
                cholesky_solve(sub_h, k, rhs_ones.data(), y0.data());
                cholesky_solve(sub_h, k, rhs_neg_g.data(), z.data());

                double s00 = 0.0;
                double b0 = -r0;
                for (std::size_t a = 0; a < k; ++a) {
                    s00 += y0[a];
                    b0 += z[a];
                }

                if (!has_ret) {
                    if (s00 <= 1e-24) {
                        degenerate = true;
                    } else {
                        const double dnu0 = b0 / s00;
                        nu0 = -g_bar + dnu0;
                        step_p.resize(k);
                        for (std::size_t a = 0; a < k; ++a) {
                            step_p[a] = z[a] - y0[a] * dnu0;
                        }
                    }
                } else {
                    y1.resize(k);
                    cholesky_solve(sub_h, k, rhs_mu.data(), y1.data());
                    double s01 = 0.0;
                    double s11 = 0.0;
                    double b1 = -r1;
                    for (std::size_t a = 0; a < k; ++a) {
                        s01 += rhs_mu[a] * y0[a];
                        s11 += rhs_mu[a] * y1[a];
                        b1 += rhs_mu[a] * z[a];
                    }
                    const double det = s00 * s11 - s01 * s01;
                    const double det_scale = std::max(1e-30, s00 * s11);
                    if (det <= 1e-20 * det_scale) {
                        // All free assets share identical expected return.
                        if (std::fabs(r1) <= 1e-11 && s00 > 1e-24) {
                            const double dnu0 = b0 / s00;
                            nu0 = -g_bar + dnu0;
                            nu1 = 0.0;
                            step_p.resize(k);
                            double p_abs = 0.0;
                            for (std::size_t a = 0; a < k; ++a) {
                                step_p[a] = z[a] - y0[a] * dnu0;
                                p_abs = std::max(p_abs, std::fabs(step_p[a]));
                            }
                            if (p_abs <= 1e-12) {
                                degenerate = true;
                            }
                        } else {
                            degenerate = true;
                        }
                    } else {
                        const double dnu0 = (s11 * b0 - s01 * b1) / det;
                        nu0 = -g_bar + dnu0;
                        nu1 = (-s01 * b0 + s00 * b1) / det;
                        step_p.resize(k);
                        for (std::size_t a = 0; a < k; ++a) {
                            step_p[a] = z[a] - y0[a] * dnu0 - y1[a] * nu1;
                        }
                    }
                }
            }
        }

        if (degenerate) {
            if (!has_ret) {
                std::size_t best_lo = npos;
                std::size_t best_hi = npos;
                double min_g_lo = std::numeric_limits<double>::infinity();
                double max_g_hi = -std::numeric_limits<double>::infinity();
                for (std::size_t i = 0; i < n; ++i) {
                    if (state[i] == -1 && grad[i] < min_g_lo) {
                        min_g_lo = grad[i];
                        best_lo = i;
                    } else if (state[i] == +1 && grad[i] > max_g_hi) {
                        max_g_hi = grad[i];
                        best_hi = i;
                    }
                }
                if (best_lo != npos && best_hi != npos &&
                    min_g_lo < max_g_hi - kkt_tol) {
                    state[best_lo] = 0;
                    state[best_hi] = 0;
                    continue;
                }
                break;
            }

            // 2-equality degenerate vertex check: test existence of dual-feasible nu1
            double g_ref = 0.0;
            double mu_ref = 0.0;
            if (!free_idx.empty()) {
                g_ref = grad[free_idx[0]];
                mu_ref = problem.mean[free_idx[0]];
            } else {
                g_ref = grad[0];
                mu_ref = problem.mean[0];
            }

            std::size_t zero_viol_idx = npos;
            double zero_viol_amt = 0.0;
            double lo_max = -std::numeric_limits<double>::infinity();
            std::size_t lo_idx = npos;
            double hi_min = std::numeric_limits<double>::infinity();
            std::size_t hi_idx = npos;

            for (std::size_t i = 0; i < n; ++i) {
                if (state[i] == 0) {
                    continue;
                }
                const double sgn = (state[i] == -1) ? 1.0 : -1.0;
                const double a_coef = sgn * (problem.mean[i] - mu_ref);
                const double b_coef = sgn * (grad[i] - g_ref);
                if (std::fabs(a_coef) <= 1e-14) {
                    if (-b_coef > kkt_tol && -b_coef > zero_viol_amt) {
                        zero_viol_amt = -b_coef;
                        zero_viol_idx = i;
                    }
                } else if (a_coef > 0.0) {
                    const double bound = -b_coef / a_coef;
                    if (bound > lo_max) {
                        lo_max = bound;
                        lo_idx = i;
                    }
                } else {
                    const double bound = -b_coef / a_coef;
                    if (bound < hi_min) {
                        hi_min = bound;
                        hi_idx = i;
                    }
                }
            }
            if (zero_viol_idx != npos) {
                state[zero_viol_idx] = 0;
                continue;
            }
            if (lo_max <= hi_min + kkt_tol) {
                break;
            }
            if (lo_idx != npos) {
                state[lo_idx] = 0;
            }
            if (hi_idx != npos) {
                state[hi_idx] = 0;
            }
            continue;
        }

        double p_max = 0.0;
        for (std::size_t a = 0; a < k; ++a) {
            p_max = std::max(p_max, std::fabs(step_p[a]));
        }

        if (p_max > 1e-12 * std::max(1.0, upper - lower)) {
            double alpha = 1.0;
            std::size_t block_idx = npos;
            int block_dir = 0;
            for (std::size_t a = 0; a < k; ++a) {
                const std::size_t idx = free_idx[a];
                const double pa = step_p[a];
                if (pa < -1e-16) {
                    const double dist = std::max(0.0, w[idx] - lower);
                    const double cand = dist / (-pa);
                    if (cand < alpha) {
                        alpha = cand;
                        block_idx = idx;
                        block_dir = -1;
                    }
                } else if (pa > 1e-16) {
                    const double dist = std::max(0.0, upper - w[idx]);
                    const double cand = dist / pa;
                    if (cand < alpha) {
                        alpha = cand;
                        block_idx = idx;
                        block_dir = +1;
                    }
                }
            }
            for (std::size_t a = 0; a < k; ++a) {
                const std::size_t idx = free_idx[a];
                w[idx] = std::clamp(w[idx] + alpha * step_p[a], lower, upper);
            }
            if (block_idx != npos && alpha < 1.0) {
                state[block_idx] = block_dir;
                w[block_idx] = (block_dir < 0) ? lower : upper;
            }
            continue;
        }

        for (std::size_t a = 0; a < k; ++a) {
            const std::size_t idx = free_idx[a];
            w[idx] = std::clamp(w[idx] + step_p[a], lower, upper);
        }

        std::size_t worst_idx = npos;
        double max_viol = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            if (state[i] == 0) {
                continue;
            }
            const double lam =
                grad[i] + nu0 + (has_ret ? problem.mean[i] * nu1 : 0.0);
            const double viol = (state[i] == -1) ? -lam : lam;
            if (viol > max_viol) {
                max_viol = viol;
                worst_idx = i;
            }
        }
        if (worst_idx == npos || max_viol <= kkt_tol) {
            break;
        }
        state[worst_idx] = 0;
    }

    return w;
}

std::vector<double> solve_max_sharpe_box(
    const portfolio_problem& problem,
    const solver_constraints& constraints,
    const double risk_free_rate,
    const std::vector<double>& start) {
    const std::size_t n = problem.mean.size();
    const std::vector<double> zero_lin(n, 0.0);

    solver_constraints mv_c = constraints;
    mv_c.has_target_return = false;
    mv_c.has_target_volatility = false;
    const auto w_mv = solve_box_equality_qp(problem, mv_c, zero_lin, start);
    const auto w_max = greedy_bounded_return_portfolio(
        problem, constraints.lower, constraints.upper, true);
    const double r_mv = portfolio_return(problem, w_mv);
    const double r_max = portfolio_return(problem, w_max);
    const double vol_mv = portfolio_volatility(problem, w_mv);

    // Fall back to general projected solver if excess return is non-positive
    // or portfolio variance is degenerate near zero.
    if (!(r_max > risk_free_rate + 1e-11) || !(vol_mv > 1e-12)) {
        solver_objective obj;
        obj.value = [&problem, risk_free_rate](const std::vector<double>& w) {
            const double vol = portfolio_volatility(problem, w);
            if (vol <= 1e-12) {
                return 1e6;
            }
            return -(portfolio_return(problem, w) - risk_free_rate) / vol;
        };
        obj.gradient = [&problem, risk_free_rate, n](
                           const std::vector<double>& w) {
            const double vol = portfolio_volatility(problem, w);
            if (vol <= 1e-12) {
                return std::vector<double>(n, 0.0);
            }
            const double excess =
                portfolio_return(problem, w) - risk_free_rate;
            const auto marg = covariance_product(problem, w);
            std::vector<double> g(n, 0.0);
            for (std::size_t i = 0; i < n; ++i) {
                g[i] = -(problem.mean[i] * vol - excess * marg[i] / vol) /
                       (vol * vol);
            }
            return g;
        };
        return minimize_projected(problem, mv_c, obj, w_mv);
    }

    if (r_max - r_mv <= 1e-13) {
        return w_mv;
    }

    const auto eval_sharpe_at = [&](const double target_r,
                                    std::vector<double>& warm_w) -> double {
        solver_constraints tc = mv_c;
        tc.has_target_return = true;
        tc.target_return = target_r;
        warm_w = solve_box_equality_qp(problem, tc, zero_lin, warm_w);
        const double vol = portfolio_volatility(problem, warm_w);
        if (vol <= 1e-12) {
            return -1e6;
        }
        return -(portfolio_return(problem, warm_w) - risk_free_rate) / vol;
    };

    // Brent's 1D minimization of -Sharpe(R) over [a_bound, r_max].
    const double a_bound = std::max(r_mv, risk_free_rate);
    if (r_max <= a_bound + 1e-14) {
        return w_max;
    }

    constexpr double golden = 0.38196601125010515;
    double a = a_bound;
    double b = r_max;
    double x = a + golden * (b - a);
    double w_pt = x;
    double v_pt = x;
    std::vector<double> warm = w_mv;
    std::vector<double> best_weights = w_mv;
    double fx = eval_sharpe_at(x, warm);
    best_weights = warm;
    double fw = fx;
    double fv = fx;
    double d = 0.0;
    double e = 0.0;

    for (int iter = 0; iter < 50; ++iter) {
        const double xm = 0.5 * (a + b);
        const double tol1 = 1e-8 * std::fabs(x) + 1e-10;
        const double tol2 = 2.0 * tol1;
        if (std::fabs(x - xm) <= tol2 - 0.5 * (b - a)) {
            break;
        }
        bool parabolic = false;
        double u = xm;
        if (std::fabs(e) > tol1) {
            const double r = (x - w_pt) * (fx - fv);
            double q = (x - v_pt) * (fx - fw);
            double p = (x - v_pt) * q - (x - w_pt) * r;
            q = 2.0 * (q - r);
            if (q > 0.0) {
                p = -p;
            }
            q = std::fabs(q);
            const double etemp = e;
            e = d;
            if (std::fabs(p) < std::fabs(0.5 * q * etemp) &&
                p > q * (a - x) && p < q * (b - x)) {
                d = p / q;
                u = x + d;
                if (u - a < tol2 || b - u < tol2) {
                    d = (x < xm) ? tol1 : -tol1;
                }
                parabolic = true;
            }
        }
        if (!parabolic) {
            e = (x >= xm) ? (a - x) : (b - x);
            d = golden * e;
        }
        u = (std::fabs(d) >= tol1) ? (x + d) : (x + ((d > 0.0) ? tol1 : -tol1));
        const double fu = eval_sharpe_at(u, warm);
        if (fu <= fx) {
            if (u >= x) {
                a = x;
            } else {
                b = x;
            }
            v_pt = w_pt;
            fv = fw;
            w_pt = x;
            fw = fx;
            x = u;
            fx = fu;
            best_weights = warm;
        } else {
            if (u < x) {
                a = u;
            } else {
                b = u;
            }
            if (fu <= fw || w_pt == x) {
                v_pt = w_pt;
                fv = fw;
                w_pt = u;
                fw = fu;
            } else if (fu <= fv || v_pt == x || v_pt == w_pt) {
                v_pt = u;
                fv = fu;
            }
        }
    }

    // Check boundary endpoints w_mv and w_max as well.
    const double s_mv =
        vol_mv > 1e-12 ? -(r_mv - risk_free_rate) / vol_mv : 1e6;
    if (s_mv < fx) {
        fx = s_mv;
        best_weights = w_mv;
    }
    const double vol_max = portfolio_volatility(problem, w_max);
    const double s_max =
        vol_max > 1e-12 ? -(r_max - risk_free_rate) / vol_max : 1e6;
    if (s_max < fx) {
        best_weights = w_max;
    }
    return best_weights;
}

std::vector<double> minimize_projected(
    const portfolio_problem& problem, const solver_constraints& constraints,
    const solver_objective& objective, std::vector<double> start,
    const std::size_t inner_iterations) {
    const std::size_t assets = start.size();
    const auto project = [&](const std::vector<double>& values) {
        return project_onto_simplex(values, constraints.lower,
                                    constraints.upper, 1.0);
    };
    std::vector<double> weights = project(start);
    double penalty_weight = 1e2;
    for (int outer = 0; outer < 10; ++outer) {
        double value = objective.value(weights) +
                       penalty_weight * penalty_value(problem, constraints,
                                                      weights);
        double step = 1.0;
        for (std::size_t iteration = 0; iteration < inner_iterations;
             ++iteration) {
            std::vector<double> gradient = objective.gradient(weights);
            const auto penalty = penalty_gradient(problem, constraints,
                                                  weights);
            for (std::size_t index = 0; index < assets; ++index) {
                gradient[index] += penalty_weight * penalty[index];
            }
            double squared_norm = 0.0;
            for (const double component : gradient) {
                squared_norm += component * component;
            }
            if (!std::isfinite(squared_norm) || squared_norm < 1e-28) {
                break;
            }
            const double gradient_norm = std::sqrt(squared_norm);
            // Dividing by max(1, |g|) makes the unit step independent of the
            // covariance scale, so daily-return sized problems and variance
            // sized problems need the same number of backtracks.
            const double scale = std::max(1.0, gradient_norm);
            const double slope =
                -squared_norm / scale;
            std::vector<double> candidate;
            double candidate_value = value;
            bool accepted = false;
            for (int backtrack = 0; backtrack < 60; ++backtrack) {
                std::vector<double> trial(assets, 0.0);
                for (std::size_t index = 0; index < assets; ++index) {
                    trial[index] =
                        weights[index] - step * gradient[index] / scale;
                }
                // The descent step is taken in the unconstrained space and the
                // bounds/sum constraint are restored by the projection, which
                // is what keeps every evaluated iterate feasible.
                candidate = project(trial);
                candidate_value =
                    objective.value(candidate) +
                    penalty_weight * penalty_value(problem, constraints,
                                                   candidate);
                // Armijo condition using the projected-direction slope.
                if (std::isfinite(candidate_value) &&
                    candidate_value <= value + 1e-4 * step * slope) {
                    accepted = true;
                    break;
                }
                step *= 0.5;
                if (step < 1e-16) {
                    break;
                }
            }
            if (!accepted) {
                break;
            }
            double delta = 0.0;
            for (std::size_t index = 0; index < assets; ++index) {
                const double difference = candidate[index] - weights[index];
                delta += difference * difference;
            }
            weights = std::move(candidate);
            value = candidate_value;
            step = std::min(step * 1.5, 1.0);
            if (std::sqrt(delta) < 1e-13) {
                break;
            }
        }
        if (penalty_value(problem, constraints, weights) <= 1e-18) {
            break;
        }
        penalty_weight *= 10.0;
    }
    return weights;
}

void validate_weights(const portfolio_problem& problem,
                      const solver_constraints& constraints,
                      const std::vector<double>& weights,
                      const std::string_view context) {
    const double sum = std::accumulate(weights.begin(), weights.end(), 0.0);
    double lower_residual = 0.0;
    double upper_residual = 0.0;
    for (const double weight : weights) {
        lower_residual =
            std::max(lower_residual, constraints.lower - weight);
        upper_residual =
            std::max(upper_residual, weight - constraints.upper);
    }
    const double sum_residual = std::abs(sum - 1.0);
    double target_residual = 0.0;
    if (constraints.has_target_return) {
        target_residual =
            std::abs(portfolio_return(problem, weights) -
                     constraints.target_return);
    }
    double sector_residual = 0.0;
    for (const auto& sector : constraints.sectors) {
        double allocation = 0.0;
        for (const std::size_t index : sector.indices) {
            allocation += weights[index];
        }
        sector_residual =
            std::max(sector_residual, sector.lower - allocation);
        sector_residual =
            std::max(sector_residual, allocation - sector.upper);
    }
    double volatility_residual = 0.0;
    if (constraints.has_target_volatility) {
        volatility_residual =
            std::abs(portfolio_volatility(problem, weights) -
                     constraints.target_volatility);
    }
    const double target_tolerance =
        1e-8 * std::max(1.0, std::abs(constraints.target_return));
    if (sum_residual > 1e-8 || lower_residual > 1e-8 ||
        upper_residual > 1e-8 || target_residual > target_tolerance ||
        sector_residual > 1e-8 || volatility_residual > 1e-6) {
        throw optimization_error{
            std::string(context) +
            " returned infeasible weights: sum=" +
            std::to_string(sum_residual) + ", lower=" +
            std::to_string(lower_residual) + ", upper=" +
            std::to_string(upper_residual) + ", target=" +
            std::to_string(target_residual) + ", sector=" +
            std::to_string(sector_residual) + ", volatility=" +
            std::to_string(volatility_residual)};
    }
}

}  // namespace fincore::detail
