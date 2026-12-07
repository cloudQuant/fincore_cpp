#include "garch_bfgs_internal.hpp"

namespace fincore::risk::garch_detail {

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


}  // namespace fincore::risk::garch_detail

namespace fincore {
using namespace risk::garch_detail;

namespace {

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

garch11_parameters from_unconstrained(const std::vector<double>& theta,
                                      const bool constant_mean) {
    garch11_parameters params{};
    std::size_t index = 0;
    if (constant_mean) {
        params.mu = theta[index++];
    }
    // The optimizer works on unconstrained theta; mapping omega through exp
    // and alpha/beta through a sigmoid keeps every evaluated recursion with a
    // positive intercept and persistence coefficients inside the bounds, so an
    // intermediate step cannot produce a non-positive variance.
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


}  // namespace risk::internal
}  // namespace fincore
