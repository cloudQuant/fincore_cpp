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

namespace fincore {
namespace {

constexpr double nan = std::numeric_limits<double>::quiet_NaN();
constexpr double omega_floor = 1e-6;
constexpr double unit_scale = 1.0 - 2.0 * omega_floor;
constexpr double invalid_likelihood_penalty = 1e100;
constexpr double two_pi = 2.0 * 3.14159265358979323846;
constexpr double log_two_pi = 1.83787706640934548356;

double sigmoid(const double value) {
    return 1.0 / (1.0 + std::exp(-value));
}

double stable_sigmoid(const double value) noexcept {
    if (value >= 0.0) {
        const double e = std::exp(-value);
        return 1.0 / (1.0 + e);
    }
    const double e = std::exp(value);
    return e / (1.0 + e);
}

double logit(const double value) {
    return std::log(value / (1.0 - value));
}

// IEEE-754 binary64 natural logarithm accurate to <= 0.6 ULP on normal x > 0.
inline double fast_log_pos_normal(const double x) noexcept {
    constexpr std::uint64_t mant_mask = 0x000FFFFFFFFFFFFFULL;
    constexpr std::uint64_t sqrt2_frac = 0x0006A09E667F3BCDULL;
    constexpr std::uint64_t exp_half = 0x3FE0000000000000ULL;
    constexpr std::uint64_t exp_one = 0x3FF0000000000000ULL;
    constexpr double ln2_hi = 0.693147180369123816490;
    constexpr double ln2_lo = 1.90821492927058770002e-10;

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
    return kd * ln2_hi + ((r * (s * p) + kd * ln2_lo) + 2.0 * r);
}

inline double safe_log_two_pi_v(const double v) noexcept {
    constexpr double min_normal = std::numeric_limits<double>::min();
    constexpr double max_safe = 1e290;
    if (v > min_normal && v < max_safe) {
        return fast_log_pos_normal(two_pi * v);
    }
    return std::log(two_pi * v);
}

double sum_gaussian_nll_terms(const double* __restrict v_ptr,
                              const double* __restrict sq_ptr,
                              const std::size_t count) noexcept {
    double total = 0.0;
    for (std::size_t i = 0U; i < count; ++i) {
        const double v = v_ptr[i];
        total += fast_log_pos_normal(two_pi * v) + sq_ptr[i] / v;
    }
    return 0.5 * total;
}

double garch11_nll_buffered(const std::span<const double> eps_sq,
                            double* __restrict var_buf, const double var0,
                            const double omega, const double alpha,
                            const double beta) noexcept {
    if (!(var0 > 0.0) || !std::isfinite(var0)) {
        return std::numeric_limits<double>::infinity();
    }
    const std::size_t n = eps_sq.size();
    const double* __restrict sq = eps_sq.data();
    double v = var0;
    constexpr double min_normal = std::numeric_limits<double>::min();
    constexpr double max_safe = 1e290;
    for (std::size_t pos = 1U; pos < n; ++pos) {
        v = omega + alpha * sq[pos - 1U] + beta * v;
        if (!(v > min_normal && v < max_safe)) {
            if (!(v > 0.0) || !std::isfinite(v)) {
                return std::numeric_limits<double>::infinity();
            }
            double total = 0.0;
            double vr = var0;
            for (std::size_t k = 1U; k < n; ++k) {
                vr = omega + alpha * sq[k - 1U] + beta * vr;
                if (!(vr > 0.0) || !std::isfinite(vr)) {
                    return std::numeric_limits<double>::infinity();
                }
                total += std::log(two_pi * vr) + sq[k] / vr;
            }
            return 0.5 * total;
        }
        var_buf[pos] = v;
    }
    return sum_gaussian_nll_terms(var_buf + 1U, sq + 1U, n - 1U);
}

// Stack-resident BFGS optimizer for small unconstrained parameter vectors (d <= 4).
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

double population_variance(const std::vector<double>& values) {
    double mean = 0.0;
    for (const double value : values) {
        mean += value;
    }
    mean /= static_cast<double>(values.size());
    double total = 0.0;
    for (const double value : values) {
        const double deviation = value - mean;
        total += deviation * deviation;
    }
    return total / static_cast<double>(values.size());
}

void require_finite_positive_variance(const std::vector<double>& values,
                                      const char* message) {
    for (const double value : values) {
        if (!std::isfinite(value)) {
            throw input_error{message};
        }
    }
    if (std::all_of(values.begin() + 1, values.end(),
                    [first = values.front()](const double value) {
                        return value == first;
                    })) {
        throw input_error{message};
    }
    const double variance = population_variance(values);
    if (!(variance > 0.0) || !std::isfinite(variance)) {
        throw input_error{message};
    }
}

bool all_finite(const std::vector<double>& values) {
    return std::all_of(values.begin(), values.end(),
                       [](const double value) { return std::isfinite(value); });
}

bool all_positive_finite(const std::vector<double>& values) {
    return std::all_of(values.begin(), values.end(), [](const double value) {
        return value > 0.0 && std::isfinite(value);
    });
}

garch11_parameters from_unconstrained(const std::vector<double>& theta,
                                      const bool constant_mean) {
    garch11_parameters params{};
    std::size_t index = 0;
    if (constant_mean) {
        params.mu = theta[index++];
    }
    params.omega = omega_floor + std::exp(theta[index++]);
    params.alpha = omega_floor + unit_scale * sigmoid(theta[index++]);
    params.beta = omega_floor + unit_scale * sigmoid(theta[index++]);
    return params;
}

std::vector<double> to_unconstrained(const garch11_parameters& params,
                                     const bool constant_mean) {
    std::vector<double> theta;
    if (constant_mean) {
        theta.push_back(params.mu);
    }
    theta.push_back(std::log(std::max(params.omega - omega_floor, 1e-12)));
    const double alpha_unit = (params.alpha - omega_floor) / unit_scale;
    const double beta_unit = (params.beta - omega_floor) / unit_scale;
    theta.push_back(logit(std::min(std::max(alpha_unit, 1e-9), 1.0 - 1e-9)));
    theta.push_back(logit(std::min(std::max(beta_unit, 1e-9), 1.0 - 1e-9)));
    return theta;
}

std::vector<double> conditional_variances(const std::vector<double>& eps,
                                          const double omega,
                                          const double alpha,
                                          const double beta) {
    std::vector<double> variances(eps.size(), 0.0);
    double mean = 0.0;
    for (const double value : eps) {
        mean += value;
    }
    mean /= static_cast<double>(eps.size());
    double variance = 0.0;
    for (const double value : eps) {
        const double deviation = value - mean;
        variance += deviation * deviation;
    }
    variance /= static_cast<double>(eps.size());
    variances[0] = variance;
    for (std::size_t position = 1; position < eps.size(); ++position) {
        variances[position] =
            omega + alpha * eps[position - 1] * eps[position - 1] +
            beta * variances[position - 1];
    }
    return variances;
}

double garch11_nll_eps(const std::span<const double> eps,
                       const double omega, const double alpha,
                       const double beta) {
    double mean = 0.0;
    for (const double value : eps) {
        mean += value;
    }
    mean /= static_cast<double>(eps.size());
    double v = 0.0;
    for (const double value : eps) {
        const double deviation = value - mean;
        v += deviation * deviation;
    }
    v /= static_cast<double>(eps.size());
    double total = 0.0;
    for (std::size_t position = 1U; position < eps.size(); ++position) {
        const double prev = eps[position - 1U];
        v = omega + alpha * prev * prev + beta * v;
        if (!(v > 0.0) || !std::isfinite(v)) {
            return std::numeric_limits<double>::infinity();
        }
        const double cur = eps[position];
        total += std::log(two_pi * v) + cur * cur / v;
    }
    return 0.5 * total;
}

}  // namespace

double garch11_log_likelihood(const std::span<const double> eps,
                              const double omega, const double alpha,
                              const double beta) {
    if (eps.size() < 2U) {
        return nan;
    }
    return -garch11_nll_eps(eps, omega, alpha, beta);
}

garch11_result risk::internal::fit_garch11_with_max_iterations(
    const dataframe& returns, const bool constant_mean,
    const std::string_view column, const std::size_t max_iterations) {
    if (column.find('\0') != std::string_view::npos) {
        throw input_error{"column name must not contain an embedded NUL"};
    }
    const auto values = require_double_column(returns, column);
    std::vector<double> clean;
    clean.reserve(values.size());
    for (const double value : values) {
        if (!std::isnan(value)) {
            clean.push_back(value);
        }
    }
    if (clean.size() < 11U) {
        throw input_error{"Insufficient data for GARCH estimation"};
    }
    require_finite_positive_variance(
        clean, "GARCH estimation requires finite returns with positive variance");

    double mean = 0.0;
    for (const double value : clean) {
        mean += value;
    }
    mean /= static_cast<double>(clean.size());
    double variance = 0.0;
    for (const double value : clean) {
        const double deviation = value - mean;
        variance += deviation * deviation;
    }
    variance /= static_cast<double>(clean.size());

    garch11_parameters initial{};
    initial.mu = constant_mean ? mean : 0.0;
    initial.omega = variance * 0.1;
    initial.alpha = 0.1;
    initial.beta = 0.85;
    if (initial.omega <= omega_floor) {
        initial.omega = omega_floor * 10.0;
    }
    const auto initial_theta = to_unconstrained(initial, constant_mean);
    std::vector<double> eps_buf(clean.size());
    std::vector<double> sq_buf(clean.size());
    std::vector<double> var_buf(clean.size());
    if (!constant_mean) {
        for (std::size_t i = 0U; i < clean.size(); ++i) {
            sq_buf[i] = clean[i] * clean[i];
        }
    }

    const auto raw_objective =
        [&clean, &sq_buf, &var_buf, variance, constant_mean](
            const std::vector<double>& theta) {
            const auto params = from_unconstrained(theta, constant_mean);
            if (!constant_mean) {
                return garch11_nll_buffered(sq_buf, var_buf.data(), variance,
                                            params.omega, params.alpha,
                                            params.beta);
            }
            double m = 0.0;
            for (std::size_t i = 0U; i < clean.size(); ++i) {
                const double e = clean[i] - params.mu;
                sq_buf[i] = e;
                m += e;
            }
            m /= static_cast<double>(clean.size());
            double v0 = 0.0;
            for (std::size_t i = 0U; i < clean.size(); ++i) {
                const double e = sq_buf[i];
                const double dev = e - m;
                v0 += dev * dev;
                sq_buf[i] = e * e;
            }
            v0 /= static_cast<double>(clean.size());
            return garch11_nll_buffered(sq_buf, var_buf.data(), v0,
                                        params.omega, params.alpha,
                                        params.beta);
        };
    const double init_nll = raw_objective(initial_theta);
    detail::nelder_mead_options options;
    options.function_tolerance = std::isfinite(init_nll)
        ? std::max(1e-13,
                   8.0 * std::numeric_limits<double>::epsilon() *
                       std::fabs(init_nll))
        : 1e-13;
    options.simplex_tolerance = 1e-11;
    options.max_iterations = max_iterations;
    const auto optimized =
        detail::minimize_nelder_mead(raw_objective, initial_theta, options);

    garch11_result result{};
    result.params = from_unconstrained(optimized.parameters, constant_mean);
    for (std::size_t position = 0; position < clean.size(); ++position) {
        eps_buf[position] = clean[position] - result.params.mu;
    }
    result.conditional_variances = conditional_variances(
        eps_buf, result.params.omega, result.params.alpha, result.params.beta);
    result.residuals.resize(clean.size());
    for (std::size_t position = 0; position < clean.size(); ++position) {
        result.residuals[position] =
            eps_buf[position] / std::sqrt(result.conditional_variances[position]);
    }
    result.log_likelihood =
        -garch11_nll_eps(eps_buf, result.params.omega, result.params.alpha,
                         result.params.beta);
    result.converged =
        optimized.converged && std::isfinite(result.params.omega) &&
        std::isfinite(result.params.alpha) &&
        std::isfinite(result.params.beta) && std::isfinite(result.params.mu) &&
        std::isfinite(optimized.value) &&
        all_positive_finite(result.conditional_variances) &&
        all_finite(result.residuals) && std::isfinite(result.log_likelihood) &&
        result.params.omega > 0.0 &&
        result.params.alpha >= 0.0 && result.params.beta >= 0.0 &&
        result.params.alpha + result.params.beta < 1.0;
    return result;
}

garch11_result fit_garch11(const dataframe& returns, const bool constant_mean,
                           const std::string_view column) {
    return risk::internal::fit_garch11_with_max_iterations(
        returns, constant_mean, column, 8000U);
}

std::vector<double> forecast_garch11(const garch11_result& result,
                                     const std::size_t horizon) {
    if (horizon < 1U) {
        throw input_error{"horizon must be >= 1"};
    }
    std::vector<double> forecasts(horizon, nan);
    if (result.conditional_variances.empty()) {
        return forecasts;
    }
    const double last_variance = result.conditional_variances.back();
    const double last_residual = result.residuals.back();
    const double last_eps = last_residual * std::sqrt(last_variance);
    const double persistence = result.params.alpha + result.params.beta;
    forecasts[0] = result.params.omega +
                   result.params.alpha * last_eps * last_eps +
                   result.params.beta * last_variance;
    for (std::size_t step = 1; step < horizon; ++step) {
        forecasts[step] =
            result.params.omega + persistence * forecasts[step - 1];
    }
    return forecasts;
}

namespace {

double normal_ppf(const double probability) {
    constexpr double low = 0.02425;
    const double high = 1.0 - low;
    double result = 0.0;
    if (probability < low) {
        const double q = std::sqrt(-2.0 * std::log(probability));
        result = (((((-7.784894002430293e-03 * q - 3.223964580411365e-01) * q -
                      2.400758277161838e+00) * q - 2.549732539343734e+00) * q +
                    4.374664141464968e+00) * q + 2.938163982698783e+00) /
                 ((((7.784695709041462e-03 * q + 3.224671290700398e-01) * q +
                    2.445134137142996e+00) * q + 3.754408661907416e+00) * q + 1.0);
    } else if (probability <= high) {
        const double q = probability - 0.5;
        const double r = q * q;
        result = (((((-3.969683028665376e+01 * r + 2.209460984245205e+02) * r -
                      2.759285104469687e+02) * r + 1.383577518672690e+02) * r -
                    3.066479806614716e+01) * r + 2.506628277459239e+00) * q /
                 (((((-5.447609879822406e+01 * r + 1.615858368580409e+02) * r -
                      1.556989798598866e+02) * r + 6.680131188771972e+01) * r -
                    1.328068155288572e+01) * r + 1.0);
    } else {
        const double q = std::sqrt(-2.0 * std::log(1.0 - probability));
        result = -(((((-7.784894002430293e-03 * q - 3.223964580411365e-01) * q -
                       2.400758277161838e+00) * q - 2.549732539343734e+00) * q +
                     4.374664141464968e+00) * q + 2.938163982698783e+00) /
                  ((((7.784695709041462e-03 * q + 3.224671290700398e-01) * q +
                     2.445134137142996e+00) * q + 3.754408661907416e+00) * q + 1.0);
    }
    const double error =
        0.5 * std::erfc(-result / std::sqrt(2.0)) - probability;
    const double correction =
        error * std::sqrt(2.0 * 3.14159265358979323846) *
        std::exp(result * result / 2.0);
    return result - correction / (1.0 + result * correction / 2.0);
}

double normal_pdf(const double value) {
    return std::exp(-0.5 * value * value) / std::sqrt(2.0 * 3.14159265358979323846);
}

egarch_parameters egarch_from_theta(const std::vector<double>& theta) {
    egarch_parameters params{};
    params.omega = theta[0];
    params.alpha = omega_floor + std::exp(theta[1]);
    params.gamma = std::tanh(theta[2]);
    params.beta = omega_floor + unit_scale * sigmoid(theta[3]);
    return params;
}

std::vector<double> egarch_to_theta(const egarch_parameters& params) {
    return {params.omega,
            std::log(std::max(params.alpha - omega_floor, 1e-12)),
            std::atanh(std::min(std::max(params.gamma, -0.999), 0.999)),
            logit(std::min(std::max(
                      (params.beta - omega_floor) / unit_scale,
                      1e-9),
                  1.0 - 1e-9))};
}

std::vector<double> egarch_variances(const std::vector<double>& values,
                                     const egarch_parameters& params) {
    std::vector<double> variances(values.size(), nan);
    const double initial = population_variance(values);
    if (!(initial > 0.0) || !std::isfinite(initial)) {
        return variances;
    }
    variances[0] = initial;
    double log_variance = std::log(initial);
    for (std::size_t index = 1; index < values.size(); ++index) {
        const double z = values[index - 1] / std::sqrt(variances[index - 1]);
        log_variance = params.omega + params.alpha * std::fabs(z) +
                       params.gamma * z + params.beta * log_variance;
        variances[index] = std::exp(log_variance);
        if (!std::isfinite(variances[index])) {
            return std::vector<double>(values.size(), nan);
        }
    }
    return variances;
}

double egarch_nll_fast(const std::span<const double> values,
                       const double initial_var, const double initial_log_var,
                       const egarch_parameters& params) {
    if (!(initial_var > 0.0) || !std::isfinite(initial_var)) {
        return invalid_likelihood_penalty;
    }
    double v = initial_var;
    double log_v = initial_log_var;
    double total = 0.0;
    for (std::size_t index = 1U; index < values.size(); ++index) {
        const double z = values[index - 1U] / std::sqrt(v);
        log_v = params.omega + params.alpha * std::fabs(z) +
                params.gamma * z + params.beta * log_v;
        v = std::exp(log_v);
        if (!std::isfinite(v) || v <= 0.0) {
            return invalid_likelihood_penalty;
        }
        const double cur = values[index];
        total += log_two_pi + log_v + (cur * cur) / v;
    }
    const double loglik = -0.5 * total;
    return std::isfinite(loglik) ? -loglik : invalid_likelihood_penalty;
}

double egarch_nll_and_grad(const std::span<const double> values,
                           const double initial_var,
                           const double initial_log_var,
                           const std::vector<double>& theta,
                           double* grad) noexcept {
    const double omega = theta[0];
    if (theta[1] > 50.0) {
        return invalid_likelihood_penalty;
    }
    const double exp_a = std::exp(theta[1]);
    const double alpha = omega_floor + exp_a;
    const double gamma = std::tanh(theta[2]);
    const double sech2_g = 1.0 - gamma * gamma;
    const double s_b = stable_sigmoid(theta[3]);
    const double beta = omega_floor + unit_scale * s_b;

    double v = initial_var;
    double log_v = initial_log_var;
    double dl_om = 0.0;
    double dl_al = 0.0;
    double dl_ga = 0.0;
    double dl_be = 0.0;
    double g_om = 0.0;
    double g_al = 0.0;
    double g_ga = 0.0;
    double g_be = 0.0;
    double total = 0.0;

    for (std::size_t t = 1U; t < values.size(); ++t) {
        const double inv_sd = 1.0 / std::sqrt(v);
        const double z = values[t - 1U] * inv_sd;
        const double abs_z = std::fabs(z);
        const double sgn_z = z > 0.0 ? 1.0 : (z < 0.0 ? -1.0 : 0.0);
        const double coef_prev = beta - 0.5 * z * (alpha * sgn_z + gamma);

        const double prev_log_v = log_v;
        log_v = omega + alpha * abs_z + gamma * z + beta * prev_log_v;
        if (log_v > 650.0 || log_v < -650.0 || !std::isfinite(log_v)) {
            return invalid_likelihood_penalty;
        }
        v = std::exp(log_v);
        if (!(v > 0.0) || !std::isfinite(v)) {
            return invalid_likelihood_penalty;
        }

        dl_om = 1.0 + coef_prev * dl_om;
        dl_al = abs_z + coef_prev * dl_al;
        dl_ga = z + coef_prev * dl_ga;
        dl_be = prev_log_v + coef_prev * dl_be;

        const double cur = values[t];
        const double q = (cur * cur) / v;
        total += log_two_pi + log_v + q;
        const double w = 0.5 * (1.0 - q);
        g_om += w * dl_om;
        g_al += w * dl_al;
        g_ga += w * dl_ga;
        g_be += w * dl_be;
    }

    const double nll = 0.5 * total;
    if (!std::isfinite(nll)) {
        return invalid_likelihood_penalty;
    }
    grad[0] = g_om;
    grad[1] = g_al * exp_a;
    grad[2] = g_ga * sech2_g;
    grad[3] = g_be * (unit_scale * s_b * (1.0 - s_b));
    return nll;
}

double egarch_negative_log_likelihood(const std::vector<double>& values,
                                      const egarch_parameters& params) {
    if (values.empty()) {
        return invalid_likelihood_penalty;
    }
    const double var0 = population_variance(values);
    if (!(var0 > 0.0) || !std::isfinite(var0)) {
        return invalid_likelihood_penalty;
    }
    return egarch_nll_fast(values, var0, std::log(var0), params);
}

gjr_garch_parameters gjr_from_theta(const std::vector<double>& theta) {
    gjr_garch_parameters params{};
    params.omega = omega_floor + std::exp(theta[0]);
    params.alpha = omega_floor + unit_scale * sigmoid(theta[1]);
    params.gamma = omega_floor + unit_scale * sigmoid(theta[2]);
    params.beta = omega_floor + unit_scale * sigmoid(theta[3]);
    return params;
}

std::vector<double> gjr_to_theta(const gjr_garch_parameters& params) {
    const auto unit = [](const double value) {
        return std::min(std::max((value - omega_floor) / unit_scale, 1e-9),
                        1.0 - 1e-9);
    };
    return {std::log(std::max(params.omega - omega_floor, 1e-12)),
            logit(unit(params.alpha)), logit(unit(params.gamma)),
            logit(unit(params.beta))};
}

std::vector<double> gjr_variances(const std::vector<double>& values,
                                  const gjr_garch_parameters& params) {
    std::vector<double> variances(values.size(), 0.0);
    variances[0] = population_variance(values);
    for (std::size_t index = 1; index < values.size(); ++index) {
        const double indicator = values[index - 1] < 0.0 ? 1.0 : 0.0;
        variances[index] =
            params.omega + params.alpha * values[index - 1] * values[index - 1] +
            params.gamma * indicator * values[index - 1] * values[index - 1] +
            params.beta * variances[index - 1];
    }
    return variances;
}

double gjr_negative_log_likelihood(const std::vector<double>& values,
                                   const gjr_garch_parameters& params) {
    if (values.empty()) {
        return invalid_likelihood_penalty;
    }
    const double var0 = population_variance(values);
    double v = var0;
    double total = 0.0;
    for (std::size_t index = 1U; index < values.size(); ++index) {
        const double prev = values[index - 1U];
        const double indicator = prev < 0.0 ? 1.0 : 0.0;
        v = params.omega + params.alpha * prev * prev +
            params.gamma * indicator * prev * prev + params.beta * v;
        if (!(v > 0.0) || !std::isfinite(v)) {
            return invalid_likelihood_penalty;
        }
        const double cur = values[index];
        total += std::log(two_pi * v) + cur * cur / v;
    }
    const double loglik = -0.5 * total;
    return std::isfinite(loglik) ? -loglik : invalid_likelihood_penalty;
}

double gjr_nll_and_grad(const std::span<const double> sq,
                        const std::span<const double> neg_sq,
                        const double var0, const std::vector<double>& theta,
                        double* grad) noexcept {
    if (theta[0] > 60.0) {
        return invalid_likelihood_penalty;
    }
    const double exp_om = std::exp(theta[0]);
    const double omega = omega_floor + exp_om;
    const double s_al = stable_sigmoid(theta[1]);
    const double s_ga = stable_sigmoid(theta[2]);
    const double s_be = stable_sigmoid(theta[3]);
    const double alpha = omega_floor + unit_scale * s_al;
    const double gamma = omega_floor + unit_scale * s_ga;
    const double beta = omega_floor + unit_scale * s_be;

    double v = var0;
    double dv_om = 0.0;
    double dv_al = 0.0;
    double dv_ga = 0.0;
    double dv_be = 0.0;
    double g_om = 0.0;
    double g_al = 0.0;
    double g_ga = 0.0;
    double g_be = 0.0;
    double total = 0.0;

    const std::size_t n = sq.size();
    for (std::size_t t = 1U; t < n; ++t) {
        const double psq = sq[t - 1U];
        const double pnsq = neg_sq[t - 1U];
        const double v_next = omega + alpha * psq + gamma * pnsq + beta * v;
        if (!(v_next > 0.0) || !std::isfinite(v_next)) {
            return invalid_likelihood_penalty;
        }
        dv_om = 1.0 + beta * dv_om;
        dv_al = psq + beta * dv_al;
        dv_ga = pnsq + beta * dv_ga;
        dv_be = v + beta * dv_be;
        v = v_next;

        const double inv_v = 1.0 / v;
        const double q = sq[t] * inv_v;
        total += safe_log_two_pi_v(v) + q;
        const double w = 0.5 * inv_v * (1.0 - q);
        g_om += w * dv_om;
        g_al += w * dv_al;
        g_ga += w * dv_ga;
        g_be += w * dv_be;
    }

    const double nll = 0.5 * total;
    if (!std::isfinite(nll)) {
        return invalid_likelihood_penalty;
    }
    grad[0] = g_om * exp_om;
    grad[1] = g_al * (unit_scale * s_al * (1.0 - s_al));
    grad[2] = g_ga * (unit_scale * s_ga * (1.0 - s_ga));
    grad[3] = g_be * (unit_scale * s_be * (1.0 - s_be));
    return nll;
}

std::vector<double> clean_series(const dataframe& returns,
                                 const std::string_view column) {
    if (column.find('\0') != std::string_view::npos) {
        throw input_error{"column name must not contain an embedded NUL"};
    }
    const auto values = require_double_column(returns, column);
    std::vector<double> clean;
    clean.reserve(values.size());
    for (const double value : values) {
        if (!std::isnan(value)) {
            clean.push_back(value);
        }
    }
    return clean;
}

}  // namespace

egarch_result risk::internal::fit_egarch_with_max_iterations(
    const dataframe& returns, const std::string_view column,
    const std::size_t max_iterations) {
    const auto clean = clean_series(returns, column);
    if (clean.size() < 10U) {
        throw input_error{"Insufficient data for EGARCH estimation"};
    }
    require_finite_positive_variance(
        clean,
        "EGARCH estimation requires finite returns with positive variance");

    const double var0 = population_variance(clean);
    const double log_var0 = std::log(var0);
    const std::span<const double> clean_span{clean};
    const std::vector<egarch_parameters> starts{
        {0.01, 0.1, -0.1, 0.95}, {0.01, 0.3, 0.2, 0.95},
        {0.01, 0.3, -0.2, 0.9},  {-0.2, 0.2, 0.1, 0.8}};
    double objective_scale = 1.0;
    for (const auto& start : starts) {
        const double initial_value =
            egarch_nll_fast(clean_span, var0, log_var0, start);
        if (std::isfinite(initial_value) &&
            initial_value < invalid_likelihood_penalty) {
            objective_scale =
                std::max(objective_scale, std::fabs(initial_value));
        }
    }
    const auto objective =
        [clean_span, var0, log_var0, objective_scale](
            const std::vector<double>& theta) {
            const double value =
                egarch_nll_fast(clean_span, var0, log_var0,
                                egarch_from_theta(theta));
            return std::isfinite(value) && value < invalid_likelihood_penalty
                       ? value / objective_scale
                       : value;
        };

    detail::nelder_mead_result optimized{};
    if (max_iterations >= 50U) {
        std::vector<double> best_theta = egarch_to_theta(starts[0]);
        double best_raw = invalid_likelihood_penalty;
        for (const auto& start : starts) {
            std::vector<double> th = egarch_to_theta(start);
            double f_val = invalid_likelihood_penalty;
            static_cast<void>(bfgs_minimize_small(
                [clean_span, var0, log_var0](const std::vector<double>& x,
                                             double* g) {
                    return egarch_nll_and_grad(clean_span, var0, log_var0, x, g);
                },
                th, f_val, 55U, 1e-10));
            if (f_val < best_raw) {
                best_raw = f_val;
                best_theta = std::move(th);
            }
        }
        optimized = local_simplex_polish(
            objective, best_theta, 1e-6, 1e-13, 1e-11,
            std::min<std::size_t>(max_iterations, 800U));
        if (!optimized.converged) {
            detail::nelder_mead_options options;
            options.function_tolerance = 1e-13;
            options.simplex_tolerance = 1e-11;
            options.max_iterations = max_iterations;
            optimized =
                detail::minimize_nelder_mead(objective, best_theta, options);
        }
    } else {
        detail::nelder_mead_options options;
        options.function_tolerance = 1e-13;
        options.simplex_tolerance = 1e-11;
        options.max_iterations = max_iterations;
        optimized = detail::minimize_nelder_mead(
            objective, egarch_to_theta(starts[0]), options);
        for (std::size_t start = 1; start < starts.size(); ++start) {
            const auto candidate = detail::minimize_nelder_mead(
                objective, egarch_to_theta(starts[start]), options);
            if (candidate.value < optimized.value) {
                optimized = candidate;
            }
        }
    }

    egarch_result result{};
    result.params = egarch_from_theta(optimized.parameters);
    result.conditional_variances = egarch_variances(clean, result.params);
    result.residuals.resize(clean.size());
    for (std::size_t index = 0; index < clean.size(); ++index) {
        result.residuals[index] =
            clean[index] / std::sqrt(result.conditional_variances[index]);
    }
    result.log_likelihood =
        -egarch_negative_log_likelihood(clean, result.params);
    result.converged =
        optimized.converged && std::isfinite(result.params.omega) &&
        std::isfinite(result.params.alpha) &&
        std::isfinite(result.params.gamma) &&
        std::isfinite(result.params.beta) && std::isfinite(optimized.value) &&
        optimized.value < invalid_likelihood_penalty &&
        all_positive_finite(result.conditional_variances) &&
        all_finite(result.residuals) && std::isfinite(result.log_likelihood) &&
        result.params.alpha >= 0.0 && std::fabs(result.params.beta) < 1.0;
    return result;
}

egarch_result fit_egarch(const dataframe& returns,
                         const std::string_view column) {
    return risk::internal::fit_egarch_with_max_iterations(returns, column,
                                                          10000U);
}

std::vector<double> forecast_egarch(const egarch_result& result,
                                    const std::size_t horizon) {
    if (horizon < 1U) {
        throw input_error{"horizon must be >= 1"};
    }
    std::vector<double> forecasts(horizon, nan);
    if (result.conditional_variances.empty()) {
        return forecasts;
    }
    const double last_variance = result.conditional_variances.back();
    const double last_z = result.residuals.back();
    const double last_log = last_variance > 0.0 ? std::log(last_variance) : 0.0;
    const double drift =
        result.params.alpha * std::sqrt(2.0 / 3.14159265358979323846);
    double log_forecast = result.params.omega +
                          result.params.alpha * std::fabs(last_z) +
                          result.params.gamma * last_z +
                          result.params.beta * last_log;
    forecasts[0] = std::exp(log_forecast);
    for (std::size_t step = 1; step < horizon; ++step) {
        log_forecast = result.params.omega + drift +
                       result.params.beta * log_forecast;
        forecasts[step] = std::exp(log_forecast);
    }
    return forecasts;
}

gjr_garch_result risk::internal::fit_gjr_garch_with_max_iterations(
    const dataframe& returns, const std::string_view column,
    const std::size_t max_iterations) {
    const auto clean = clean_series(returns, column);
    if (clean.size() < 10U) {
        throw input_error{"Insufficient data for GJR-GARCH estimation"};
    }
    require_finite_positive_variance(
        clean,
        "GJR-GARCH estimation requires finite returns with positive variance");
    const double var0 = population_variance(clean);
    std::vector<double> eps_sq(clean.size());
    std::vector<double> neg_eps_sq(clean.size());
    std::vector<double> var_buf(clean.size());
    for (std::size_t i = 0U; i < clean.size(); ++i) {
        const double sq = clean[i] * clean[i];
        eps_sq[i] = sq;
        neg_eps_sq[i] = clean[i] < 0.0 ? sq : 0.0;
    }
    const std::span<const double> sq_span{eps_sq};
    const std::span<const double> neg_sq_span{neg_eps_sq};

    const std::vector<gjr_garch_parameters> starts{
        {std::max(var0 * 0.05, omega_floor * 10.0), 0.08, 0.04, 0.85},
        {0.01, 0.05, 0.05, 0.9},
        {0.0001, 0.1, 0.2, 0.7}};
    const auto raw_objective =
        [sq_span, neg_sq_span, &var_buf, var0](
            const std::vector<double>& theta) {
            const auto params = gjr_from_theta(theta);
            const std::size_t n = sq_span.size();
            const double* __restrict sq = sq_span.data();
            const double* __restrict nsq = neg_sq_span.data();
            double v = var0;
            constexpr double min_normal = std::numeric_limits<double>::min();
            constexpr double max_safe = 1e290;
            for (std::size_t index = 1U; index < n; ++index) {
                v = params.omega + params.alpha * sq[index - 1U] +
                    params.gamma * nsq[index - 1U] + params.beta * v;
                if (!(v > min_normal && v < max_safe)) {
                    if (!(v > 0.0) || !std::isfinite(v)) {
                        return invalid_likelihood_penalty;
                    }
                    double total = 0.0;
                    double vr = var0;
                    for (std::size_t k = 1U; k < n; ++k) {
                        vr = params.omega + params.alpha * sq[k - 1U] +
                             params.gamma * nsq[k - 1U] + params.beta * vr;
                        if (!(vr > 0.0) || !std::isfinite(vr)) {
                            return invalid_likelihood_penalty;
                        }
                        total += std::log(two_pi * vr) + sq[k] / vr;
                    }
                    const double ll = -0.5 * total;
                    return std::isfinite(ll) ? -ll : invalid_likelihood_penalty;
                }
                var_buf[index] = v;
            }
            const double nll =
                sum_gaussian_nll_terms(var_buf.data() + 1U, sq + 1U, n - 1U);
            return std::isfinite(-nll) ? nll : invalid_likelihood_penalty;
        };

    detail::nelder_mead_result optimized{};
    if (max_iterations >= 50U) {
        std::vector<double> best_theta = gjr_to_theta(starts[0]);
        double best_val = invalid_likelihood_penalty;
        for (const auto& start : starts) {
            std::vector<double> th = gjr_to_theta(start);
            double f_val = invalid_likelihood_penalty;
            static_cast<void>(bfgs_minimize_small(
                [sq_span, neg_sq_span, var0](const std::vector<double>& x,
                                             double* g) {
                    return gjr_nll_and_grad(sq_span, neg_sq_span, var0, x, g);
                },
                th, f_val, 55U, 1e-10));
            if (f_val < best_val) {
                best_val = f_val;
                best_theta = std::move(th);
            }
        }
        const double f_scale =
            std::isfinite(best_val) ? std::fabs(best_val) : 1.0;
        const double f_tol = std::max(
            1e-13, 8.0 * std::numeric_limits<double>::epsilon() * f_scale);
        optimized = local_simplex_polish(
            raw_objective, best_theta, 1e-6, f_tol, 1e-11,
            std::min<std::size_t>(max_iterations, 800U));
        if (!optimized.converged) {
            detail::nelder_mead_options options;
            options.function_tolerance = f_tol;
            options.simplex_tolerance = 1e-11;
            options.max_iterations = max_iterations;
            optimized =
                detail::minimize_nelder_mead(raw_objective, best_theta, options);
        }
    } else {
        detail::nelder_mead_options options;
        options.function_tolerance = 1e-13;
        options.simplex_tolerance = 1e-11;
        options.max_iterations = max_iterations;
        optimized = detail::minimize_nelder_mead(
            raw_objective, gjr_to_theta({0.01, 0.05, 0.05, 0.9}), options);
    }

    gjr_garch_result result{};
    result.params = gjr_from_theta(optimized.parameters);
    result.conditional_variances = gjr_variances(clean, result.params);
    result.residuals.resize(clean.size());
    for (std::size_t index = 0; index < clean.size(); ++index) {
        result.residuals[index] =
            clean[index] / std::sqrt(result.conditional_variances[index]);
    }
    result.log_likelihood =
        -gjr_negative_log_likelihood(clean, result.params);
    result.converged =
        optimized.converged && std::isfinite(result.params.omega) &&
        std::isfinite(result.params.alpha) &&
        std::isfinite(result.params.gamma) &&
        std::isfinite(result.params.beta) && result.params.omega > 0.0 &&
        std::isfinite(optimized.value) &&
        optimized.value < invalid_likelihood_penalty &&
        all_positive_finite(result.conditional_variances) &&
        all_finite(result.residuals) && std::isfinite(result.log_likelihood) &&
        result.params.alpha >= 0.0 && result.params.gamma >= 0.0 &&
        result.params.beta >= 0.0 && result.params.alpha +
                                             0.5 * result.params.gamma +
                                             result.params.beta <
                                         1.0;
    return result;
}

gjr_garch_result fit_gjr_garch(const dataframe& returns,
                               const std::string_view column) {
    return risk::internal::fit_gjr_garch_with_max_iterations(
        returns, column, 10000U);
}

std::vector<double> forecast_gjr_garch(const gjr_garch_result& result,
                                       const std::size_t horizon) {
    if (horizon < 1U) {
        throw input_error{"horizon must be >= 1"};
    }
    std::vector<double> forecasts(horizon, nan);
    if (result.conditional_variances.empty()) {
        return forecasts;
    }
    const double last_variance = result.conditional_variances.back();
    const double last_eps = result.residuals.back() * std::sqrt(last_variance);
    const double indicator = last_eps < 0.0 ? 1.0 : 0.0;
    const double persistence = result.params.alpha +
                               0.5 * result.params.gamma + result.params.beta;
    forecasts[0] = result.params.omega +
                   (result.params.alpha + result.params.gamma * indicator) *
                       last_eps * last_eps +
                   result.params.beta * last_variance;
    for (std::size_t step = 1; step < horizon; ++step) {
        forecasts[step] = result.params.omega + persistence * forecasts[step - 1];
    }
    return forecasts;
}

garch_forecast_result forecast_volatility(const dataframe& returns,
                                          const garch_model model,
                                          const std::size_t horizon,
                                          const std::string_view column) {
    if (horizon < 1U) {
        throw input_error{"horizon must be >= 1"};
    }
    garch_forecast_result result{};
    if (model == garch_model::garch) {
        const auto fit = fit_garch11(returns, false, column);
        result.forecasts = forecast_garch11(fit, horizon);
        result.log_likelihood = fit.log_likelihood;
        result.converged = fit.converged;
    } else if (model == garch_model::egarch) {
        const auto fit = fit_egarch(returns, column);
        result.forecasts = forecast_egarch(fit, horizon);
        result.log_likelihood = fit.log_likelihood;
        result.converged = fit.converged;
    } else {
        const auto fit = fit_gjr_garch(returns, column);
        result.forecasts = forecast_gjr_garch(fit, horizon);
        result.log_likelihood = fit.log_likelihood;
        result.converged = fit.converged;
    }
    return result;
}

garch_conditional_estimate conditional_var(const dataframe& returns,
                                           const garch_model model,
                                           const double alpha,
                                           const std::size_t horizon,
                                           const std::string_view column) {
    if (!std::isfinite(alpha) || !(alpha > 0.0 && alpha < 1.0)) {
        throw input_error{"alpha must be finite and in (0, 1)"};
    }
    const auto forecast =
        forecast_volatility(returns, model, horizon, column);
    double total = 0.0;
    for (const double value : forecast.forecasts) {
        total += value;
    }
    const double quantile = normal_ppf(alpha);
    garch_conditional_estimate result{};
    result.value = quantile * std::sqrt(total);
    result.conditional_variances = forecast.forecasts;
    result.converged = forecast.converged;
    return result;
}

garch_conditional_estimate conditional_es(const dataframe& returns,
                                          const garch_model model,
                                          const double alpha,
                                          const std::size_t horizon,
                                          const std::string_view column) {
    if (!std::isfinite(alpha) || !(alpha > 0.0 && alpha < 1.0)) {
        throw input_error{"alpha must be finite and in (0, 1)"};
    }
    const auto forecast =
        forecast_volatility(returns, model, horizon, column);
    double total = 0.0;
    for (const double value : forecast.forecasts) {
        total += value;
    }
    const double quantile = normal_ppf(alpha);
    garch_conditional_estimate result{};
    result.value = -std::sqrt(total) * normal_pdf(quantile) / alpha;
    result.conditional_variances = forecast.forecasts;
    result.converged = forecast.converged;
    return result;
}

namespace risk::internal {

std::vector<double> garch11_conditional_variances(
    const std::span<const double> eps, const double omega, const double alpha,
    const double beta) {
    const std::vector<double> values(eps.begin(), eps.end());
    return conditional_variances(values, omega, alpha, beta);
}

double garch11_log_likelihood(const std::span<const double> eps,
                              const double omega, const double alpha,
                              const double beta) {
    return fincore::garch11_log_likelihood(eps, omega, alpha, beta);
}

std::vector<double> egarch_conditional_variances(
    const std::span<const double> values, const egarch_parameters& params) {
    const std::vector<double> observations(values.begin(), values.end());
    return egarch_variances(observations, params);
}

double egarch_log_likelihood(const std::span<const double> values,
                             const egarch_parameters& params) {
    const std::vector<double> observations(values.begin(), values.end());
    return -egarch_negative_log_likelihood(observations, params);
}

std::vector<double> gjr_garch_conditional_variances(
    const std::span<const double> values, const gjr_garch_parameters& params) {
    const std::vector<double> observations(values.begin(), values.end());
    return gjr_variances(observations, params);
}

double gjr_garch_log_likelihood(
    const std::span<const double> values, const gjr_garch_parameters& params) {
    const std::vector<double> observations(values.begin(), values.end());
    return -gjr_negative_log_likelihood(observations, params);
}

}  // namespace risk::internal

}  // namespace fincore
