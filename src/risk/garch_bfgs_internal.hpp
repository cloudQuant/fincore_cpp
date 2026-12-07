#pragma once

#include <fincore/risk/garch.hpp>

#include <fincore/detail/optimization.hpp>
#include "garch_internal.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "garch_internal.hpp"

namespace fincore::risk::garch_detail {

inline constexpr double nan = std::numeric_limits<double>::quiet_NaN();
inline constexpr double pi = 3.14159265358979323846;
inline constexpr double omega_floor = 1e-6;
inline constexpr double unit_scale = 1.0 - 2.0 * omega_floor;
inline constexpr double invalid_likelihood_penalty = 1e100;
inline constexpr double two_pi = 2.0 * 3.14159265358979323846;
inline constexpr double log_two_pi = 1.83787706640934548356;

double sigmoid(double value);
double stable_sigmoid(double value) noexcept;
double logit(double value);

inline double fast_log_pos_normal(const double x) noexcept {
    constexpr std::uint64_t mant_mask = 0x000FFFFFFFFFFFFFULL;
    constexpr std::uint64_t sqrt2_frac = 0x0006A09E667F3BCDULL;
    constexpr std::uint64_t exp_half = 0x3FE0000000000000ULL;
    constexpr std::uint64_t exp_one = 0x3FF0000000000000ULL;
    constexpr double ln2_hi = 0.693147180369123816490;
    constexpr double ln2_lo = 1.9082149292927058770002e-10;
    static_cast<void>(ln2_lo);
    constexpr double ln2_lo_exact = 1.90821492927058770002e-10;

    const std::uint64_t u = std::bit_cast<std::uint64_t>(x);
    const std::uint64_t mant = u & mant_mask;
    const bool ge = mant >= sqrt2_frac;
    const std::int64_t k =
        static_cast<std::int64_t>(u >> 52U) - 1023 + (ge ? 1 : 0);
    const double m =
        std::bit_cast<double>(mant | (ge ? exp_half : exp_one));
    const double r = (m - 1.0) / (m + 1.0);
    const double s = r * r;
    double p = 2.0 / 19.0;
    p = p * s + 2.0 / 17.0;
    p = p * s + 2.0 / 15.0;
    p = p * s + 2.0 / 13.0;
    p = p * s + 2.0 / 11.0;
    p = p * s + 2.0 / 9.0;
    p = p * s + 2.0 / 7.0;
    p = p * s + 2.0 / 5.0;
    p = p * s + 2.0 / 3.0;
    const double kd = static_cast<double>(k);
    return kd * ln2_hi + ((r * (s * p) + kd * ln2_lo_exact) + 2.0 * r);
}

inline double safe_log_two_pi_v(const double v) noexcept {
    constexpr double min_normal = std::numeric_limits<double>::min();
    constexpr double max_safe = 1e290;
    if (v > min_normal && v < max_safe) {
        return fast_log_pos_normal(two_pi * v);
    }
    return std::log(two_pi * v);
}

double sum_gaussian_nll_terms(const double* v_ptr, const double* sq_ptr,
                              std::size_t count) noexcept;
double population_variance(const std::vector<double>& values);
void require_finite_positive_variance(const std::vector<double>& values,
                                      const char* message);
bool all_finite(const std::vector<double>& values);
bool all_positive_finite(const std::vector<double>& values);
std::vector<double> clean_series(const dataframe& returns,
                                 std::string_view column);

template <typename EvalGradFn>
bool bfgs_minimize_small(EvalGradFn&& eval_fg, std::vector<double>& x,
                         double& best_f, const std::size_t max_iters = 60U,
                         const double grad_tol = 1e-10) {
    const std::size_t d = x.size();
    std::array<double, 4> g{};
    std::array<double, 4> x_new{};
    std::array<double, 4> g_new{};
    std::array<double, 4> dir{};
    std::array<double, 4> s{};
    std::array<double, 4> y{};
    std::array<double, 4> hy{};
    std::array<double, 16> h_inv{};
    for (std::size_t i = 0U; i < d; ++i) {
        h_inv[i * d + i] = 1.0;
    }

    double f = eval_fg(x, g.data());
    if (!std::isfinite(f) || f >= invalid_likelihood_penalty * 0.5) {
        best_f = f;
        return false;
    }
    best_f = f;

    bool converged = false;
    std::vector<double> trial(d);
    for (std::size_t iter = 0U; iter < max_iters; ++iter) {
        double g_inf = 0.0;
        for (std::size_t i = 0U; i < d; ++i) {
            if (!std::isfinite(g[i])) {
                return false;
            }
            g_inf = std::max(g_inf, std::fabs(g[i]));
        }
        if (g_inf <= grad_tol) {
            converged = true;
            break;
        }

        double dir_dot_g = 0.0;
        for (std::size_t i = 0U; i < d; ++i) {
            double sum = 0.0;
            for (std::size_t j = 0U; j < d; ++j) {
                sum -= h_inv[i * d + j] * g[j];
            }
            dir[i] = sum;
            dir_dot_g += sum * g[i];
        }
        if (!(dir_dot_g < 0.0) || !std::isfinite(dir_dot_g)) {
            for (std::size_t i = 0U; i < d * d; ++i) {
                h_inv[i] = 0.0;
            }
            for (std::size_t i = 0U; i < d; ++i) {
                h_inv[i * d + i] = 1.0;
                dir[i] = -g[i];
            }
            dir_dot_g = 0.0;
            for (std::size_t i = 0U; i < d; ++i) {
                dir_dot_g -= g[i] * g[i];
            }
        }

        double dir_norm = 0.0;
        for (std::size_t i = 0U; i < d; ++i) {
            dir_norm = std::max(dir_norm, std::fabs(dir[i]));
        }
        double step = dir_norm > 5.0 ? (5.0 / dir_norm) : 1.0;

        double f_new = invalid_likelihood_penalty;
        bool accepted = false;
        for (int ls = 0; ls < 32; ++ls) {
            for (std::size_t i = 0U; i < d; ++i) {
                x_new[i] = std::clamp(x[i] + step * dir[i], -35.0, 35.0);
                trial[i] = x_new[i];
            }
            f_new = eval_fg(trial, g_new.data());
            if (std::isfinite(f_new) &&
                f_new <= f + 1e-4 * step * dir_dot_g) {
                accepted = true;
                break;
            }
            step *= 0.5;
        }
        if (!accepted) {
            break;
        }

        double max_step = 0.0;
        double sy = 0.0;
        for (std::size_t i = 0U; i < d; ++i) {
            s[i] = x_new[i] - x[i];
            y[i] = g_new[i] - g[i];
            max_step = std::max(max_step, std::fabs(s[i]));
            sy += s[i] * y[i];
            x[i] = x_new[i];
            g[i] = g_new[i];
        }
        f = f_new;
        best_f = f;
        if (max_step <= 1e-12) {
            converged = true;
            break;
        }

        if (sy > 1e-18 && std::isfinite(sy)) {
            double yhy = 0.0;
            for (std::size_t i = 0U; i < d; ++i) {
                double sum = 0.0;
                for (std::size_t j = 0U; j < d; ++j) {
                    sum += h_inv[i * d + j] * y[j];
                }
                hy[i] = sum;
                yhy += y[i] * sum;
            }
            const double rho = 1.0 / sy;
            const double scale = (sy + yhy) * (rho * rho);
            for (std::size_t i = 0U; i < d; ++i) {
                for (std::size_t j = 0U; j < d; ++j) {
                    h_inv[i * d + j] +=
                        scale * s[i] * s[j] -
                        rho * (hy[i] * s[j] + s[i] * hy[j]);
                }
            }
        }
    }
    return converged;
}

template <typename ObjectiveFn>
detail::nelder_mead_result local_simplex_polish(
    ObjectiveFn&& objective, const std::vector<double>& start,
    const double delta, const double f_tol, const double x_tol,
    const std::size_t max_iters) {
    detail::nelder_mead_result res{};
    const std::size_t d = start.size();
    std::vector<std::vector<double>> simplex(d + 1U, start);
    for (std::size_t i = 0U; i < d; ++i) {
        simplex[i + 1U][i] += delta;
    }
    std::vector<double> values(d + 1U);
    for (std::size_t i = 0U; i <= d; ++i) {
        values[i] = objective(simplex[i]);
    }

    std::vector<std::size_t> order(d + 1U);
    std::vector<std::vector<double>> sorted(d + 1U, std::vector<double>(d));
    std::vector<double> sorted_vals(d + 1U);
    std::vector<double> centroid(d);
    std::vector<double> reflected(d);
    std::vector<double> trial(d);

    for (std::size_t iter = 0U; iter < max_iters; ++iter) {
        for (std::size_t i = 0U; i <= d; ++i) {
            order[i] = i;
        }
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return values[a] < values[b];
        });
        for (std::size_t i = 0U; i <= d; ++i) {
            std::copy(simplex[order[i]].begin(), simplex[order[i]].end(),
                      sorted[i].begin());
            sorted_vals[i] = values[order[i]];
        }
        std::swap(simplex, sorted);
        std::swap(values, sorted_vals);

        const double spread = values.back() - values.front();
        double max_span = 0.0;
        for (std::size_t j = 0U; j < d; ++j) {
            double lo = simplex[0][j];
            double hi = simplex[0][j];
            for (std::size_t v = 1U; v <= d; ++v) {
                lo = std::min(lo, simplex[v][j]);
                hi = std::max(hi, simplex[v][j]);
            }
            max_span = std::max(max_span, hi - lo);
        }
        res.iterations = iter + 1U;
        if (std::isfinite(spread) && spread <= f_tol && max_span <= x_tol) {
            res.converged = true;
            break;
        }

        std::fill(centroid.begin(), centroid.end(), 0.0);
        for (std::size_t v = 0U; v < d; ++v) {
            for (std::size_t j = 0U; j < d; ++j) {
                centroid[j] += simplex[v][j];
            }
        }
        for (double& c : centroid) {
            c /= static_cast<double>(d);
        }
        for (std::size_t j = 0U; j < d; ++j) {
            reflected[j] = centroid[j] + (centroid[j] - simplex.back()[j]);
        }
        const double f_ref = objective(reflected);
        if (f_ref < values.front()) {
            for (std::size_t j = 0U; j < d; ++j) {
                trial[j] = centroid[j] + 2.0 * (reflected[j] - centroid[j]);
            }
            const double f_exp = objective(trial);
            if (f_exp < f_ref) {
                std::swap(simplex.back(), trial);
                values.back() = f_exp;
            } else {
                std::swap(simplex.back(), reflected);
                values.back() = f_ref;
            }
        } else if (f_ref < values[d - 1U]) {
            std::swap(simplex.back(), reflected);
            values.back() = f_ref;
        } else {
            for (std::size_t j = 0U; j < d; ++j) {
                trial[j] = centroid[j] + 0.5 * (simplex.back()[j] - centroid[j]);
            }
            const double f_con = objective(trial);
            if (f_con < values.back()) {
                std::swap(simplex.back(), trial);
                values.back() = f_con;
            } else {
                for (std::size_t v = 1U; v <= d; ++v) {
                    for (std::size_t j = 0U; j < d; ++j) {
                        simplex[v][j] =
                            simplex[0][j] + 0.5 * (simplex[v][j] - simplex[0][j]);
                    }
                    values[v] = objective(simplex[v]);
                }
            }
        }
    }
    const auto best = std::min_element(values.begin(), values.end());
    const auto idx = static_cast<std::size_t>(std::distance(values.begin(), best));
    res.parameters = simplex[idx];
    res.value = values[idx];
    return res;
}


}  // namespace fincore::risk::garch_detail
