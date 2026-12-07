#include "garch_bfgs_internal.hpp"

namespace fincore {
using namespace risk::garch_detail;

namespace {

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


namespace risk::internal {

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
