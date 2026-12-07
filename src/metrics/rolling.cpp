#include <fincore/metrics/rolling.hpp>

#include <fincore/detail/rolling_scan.hpp>
#include <fincore/error.hpp>
#include <fincore/metrics/ratios.hpp>

#include <cmath>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace fincore {
namespace {

constexpr double nan = std::numeric_limits<double>::quiet_NaN();
constexpr double minimum_variance = 1.0e-30;

void validate_window(const std::size_t window) {
    if (window == 0U) {
        throw input_error{"rolling window must be positive"};
    }
}

std::vector<timestamp> endpoint_index(const std::vector<timestamp>& index,
                                      const std::size_t window) {
    return {index.begin() + static_cast<std::ptrdiff_t>(window - 1U),
            index.end()};
}

dataframe two_column_output(std::vector<timestamp> index,
                            std::vector<double> alpha_values,
                            std::vector<double> beta_values) {
    dataframe result;
    result.load_index(std::move(index));
    result.load_column<double>("alpha", std::move(alpha_values),
                               hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<double>("beta", std::move(beta_values),
                               hmdf::nan_policy::dont_pad_with_nans);
    return result;
}

void validate_factor_columns(
    const dataframe& factor_returns,
    const std::span<const std::string_view> factor_column_names) {
    if (factor_column_names.empty()) {
        throw input_error{"factor column names must not be empty"};
    }
    for (std::size_t position = 0U; position < factor_column_names.size();
         ++position) {
        const auto name = factor_column_names[position];
        if (name.empty()) {
            throw input_error{"factor column names must not be empty"};
        }
        for (std::size_t prior = 0U; prior < position; ++prior) {
            if (name == factor_column_names[prior]) {
                throw input_error{"factor column names must be unique"};
            }
        }
        static_cast<void>(require_double_column(factor_returns, name));
    }
}

std::pair<double, double> eval_alpha_beta_state(
    const detail::paired_cov_state& state,
    const std::span<const double> returns,
    const std::span<const double> benchmark,
    const std::size_t start,
    const std::size_t window,
    const double risk_free,
    const double annualization,
    const bool drop_inf) noexcept {
    if (state.inf_count > 0U || !std::isfinite(risk_free)) {
        return detail::direct_alpha_beta_span(
            returns.subspan(start, window), benchmark.subspan(start, window),
            risk_free, annualization, drop_inf);
    }
    if (state.n < 2U) {
        return {nan, nan};
    }
    const double count = static_cast<double>(state.n);
    const double b_var = state.m2_x / count;
    if (!(b_var >= minimum_variance)) {
        return {nan, nan};
    }
    const double beta_val = state.c_xy / state.m2_x;
    if (!std::isfinite(beta_val)) {
        return {nan, nan};
    }
    const double mean_alpha = state.mean_y - beta_val * state.mean_x;
    const double alpha_val = std::pow(1.0 + mean_alpha, annualization) - 1.0;
    return {std::isfinite(alpha_val) ? alpha_val : nan, beta_val};
}

std::vector<double> full_index_beta_values(
    const std::span<const double> returns,
    const std::span<const double> factors,
    const std::size_t rolling_window) {
    std::vector<double> result(returns.size(), nan);
    if (rolling_window < 2U || returns.size() < rolling_window) {
        return result;
    }
    detail::two_way_window_scan<detail::paired_cov_state>(
        returns.size(), rolling_window,
        [returns, factors](const std::size_t i) {
            return detail::make_paired_cov_elem(factors[i], returns[i], 0.0,
                                                false);
        },
        detail::combine_paired_cov,
        [&result, rolling_window](const std::size_t start,
                                  const detail::paired_cov_state& state) {
            if (state.inf_count > 0U || state.n != rolling_window ||
                state.m2_x == 0.0) {
                return;
            }
            const double beta_value = state.c_xy / state.m2_x;
            const double alpha_value =
                state.mean_y - beta_value * state.mean_x;
            if (std::isfinite(beta_value) && std::isfinite(alpha_value)) {
                result[start + rolling_window - 1U] = beta_value;
            }
        });
    return result;
}

}  // namespace

dataframe roll_sharpe_ratio(const dataframe& returns,
                            const std::size_t window,
                            const double risk_free,
                            const frequency period,
                            const std::optional<double> annualization,
                            const std::string_view column) {
    const double factor = annualization_factor(period, annualization);
    validate_window(window);
    const auto values = require_double_column(returns, column);
    if (values.size() < window) {
        return make_series({}, column, {});
    }

    const std::size_t out_len = values.size() - window + 1U;
    std::vector<double> output_values(out_len, nan);
    const double sqrt_factor = std::sqrt(factor);
    if (!std::isfinite(risk_free)) {
        for (std::size_t start = 0U; start < out_len; ++start) {
            output_values[start] = detail::direct_sharpe_span(
                values.subspan(start, window), risk_free, factor);
        }
    } else {
        detail::two_way_window_scan<detail::moment1d_state>(
            values.size(), window,
            [values, risk_free](const std::size_t i) {
                return detail::make_moment1d_elem(values[i], risk_free);
            },
            detail::combine_moment1d,
            [&output_values, values, window, risk_free, factor, sqrt_factor](
                const std::size_t start, const detail::moment1d_state& state) {
                if (state.inf_count > 0U) {
                    output_values[start] = detail::direct_sharpe_span(
                        values.subspan(start, window), risk_free, factor);
                    return;
                }
                if (state.n < 2U) {
                    output_values[start] = nan;
                    return;
                }
                const double sd =
                    std::sqrt(state.m2 / static_cast<double>(state.n - 1U));
                output_values[start] = (state.mean * sqrt_factor) / sd;
            });
    }
    return make_series(endpoint_index(returns.get_index(), window), column,
                       std::move(output_values));
}

dataframe roll_max_drawdown(const dataframe& returns,
                            const std::size_t window,
                            const std::string_view column) {
    validate_window(window);
    const auto values = require_double_column(returns, column);
    if (values.size() < window) {
        return make_series({}, column, {});
    }

    const std::size_t out_len = values.size() - window + 1U;
    std::vector<double> output_values(out_len, 0.0);
    detail::two_way_window_scan<detail::drawdown_state>(
        values.size(), window,
        [values](const std::size_t i) {
            return detail::make_drawdown_elem(values[i], true);
        },
        detail::combine_drawdown,
        [&output_values, values, window](const std::size_t start,
                                         const detail::drawdown_state& state) {
            output_values[start] =
                state.special_count > 0U
                    ? detail::direct_max_drawdown_span(
                          values.subspan(start, window), true)
                    : state.max_dd;
        });
    return make_series(endpoint_index(returns.get_index(), window), column,
                       std::move(output_values));
}

dataframe rolling_volatility(const dataframe& returns,
                             const std::size_t window,
                             const frequency period,
                             const std::optional<double> annualization,
                             const std::string_view column) {
    const double factor = annualization_factor(period, annualization);
    validate_window(window);
    const auto values = require_double_column(returns, column);
    std::vector<double> output_values(values.size(), nan);
    if (values.size() < window) {
        return make_series(returns.get_index(), column,
                           std::move(output_values));
    }

    const double sqrt_factor = std::sqrt(factor);
    detail::two_way_window_scan<detail::moment1d_state>(
        values.size(), window,
        [values](const std::size_t i) {
            return detail::make_moment1d_elem(values[i], 0.0);
        },
        detail::combine_moment1d,
        [&output_values, values, window, factor, sqrt_factor](
            const std::size_t start, const detail::moment1d_state& state) {
            if (state.nan_count > 0U) {
                return;
            }
            if (state.inf_count > 0U) {
                output_values[start + window - 1U] =
                    detail::direct_annual_volatility_span(
                        values.subspan(start, window), factor);
                return;
            }
            if (state.n < 2U) {
                return;
            }
            output_values[start + window - 1U] =
                std::sqrt(state.m2 / static_cast<double>(state.n - 1U)) *
                sqrt_factor;
        });
    return make_series(returns.get_index(), column, std::move(output_values));
}

dataframe rolling_sharpe(const dataframe& returns,
                         const std::size_t window,
                         const frequency period,
                         const std::optional<double> annualization,
                         const std::string_view column) {
    const double factor = annualization_factor(period, annualization);
    validate_window(window);
    const auto values = require_double_column(returns, column);
    std::vector<double> output_values(values.size(), nan);
    if (values.size() < window) {
        return make_series(returns.get_index(), column,
                           std::move(output_values));
    }

    const double sqrt_factor = std::sqrt(factor);
    detail::two_way_window_scan<detail::moment1d_state>(
        values.size(), window,
        [values](const std::size_t i) {
            return detail::make_moment1d_elem(values[i], 0.0);
        },
        detail::combine_moment1d,
        [&output_values, values, window, factor, sqrt_factor](
            const std::size_t start, const detail::moment1d_state& state) {
            if (state.nan_count > 0U) {
                return;
            }
            if (state.inf_count > 0U) {
                output_values[start + window - 1U] =
                    detail::direct_sharpe_span(values.subspan(start, window),
                                               0.0, factor);
                return;
            }
            if (state.n < 2U) {
                return;
            }
            const double sd =
                std::sqrt(state.m2 / static_cast<double>(state.n - 1U));
            output_values[start + window - 1U] =
                (state.mean * sqrt_factor) / sd;
        });
    return make_series(returns.get_index(), column, std::move(output_values));
}

dataframe roll_alpha(const dataframe& returns,
                     const dataframe& benchmark,
                     const std::size_t window,
                     const double risk_free,
                     const frequency period,
                     const std::optional<double> annualization,
                     const std::string_view returns_column_name,
                     const std::string_view benchmark_column_name) {
    validate_window(window);
    auto [aligned_returns, aligned_benchmark] = align_on_common_index(
        returns, returns_column_name, benchmark, benchmark_column_name);
    const auto returns_values =
        require_double_column(aligned_returns, returns_column_name);
    const auto benchmark_values =
        require_double_column(aligned_benchmark, benchmark_column_name);
    const double factor = annualization_factor(period, annualization);
    if (returns_values.size() < window) {
        return make_series({}, returns_column_name, {});
    }

    const std::size_t out_len = returns_values.size() - window + 1U;
    std::vector<double> output_values(out_len, nan);
    detail::two_way_window_scan<detail::paired_cov_state>(
        returns_values.size(), window,
        [returns_values, benchmark_values, risk_free](const std::size_t i) {
            return detail::make_paired_cov_elem(
                benchmark_values[i], returns_values[i], risk_free, false);
        },
        detail::combine_paired_cov,
        [&output_values, returns_values, benchmark_values, window, risk_free,
         factor](const std::size_t start,
                 const detail::paired_cov_state& state) {
            output_values[start] =
                eval_alpha_beta_state(state, returns_values, benchmark_values,
                                      start, window, risk_free, factor, false)
                    .first;
        });
    return make_series(endpoint_index(aligned_returns.get_index(), window),
                       returns_column_name, std::move(output_values));
}

dataframe roll_beta(const dataframe& returns,
                    const dataframe& benchmark,
                    const std::size_t window,
                    const double risk_free,
                    const frequency period,
                    const std::optional<double> annualization,
                    const std::string_view returns_column_name,
                    const std::string_view benchmark_column_name) {
    static_cast<void>(period);
    static_cast<void>(annualization);
    validate_window(window);
    auto [aligned_returns, aligned_benchmark] = align_on_common_index(
        returns, returns_column_name, benchmark, benchmark_column_name);
    const auto returns_values =
        require_double_column(aligned_returns, returns_column_name);
    const auto benchmark_values =
        require_double_column(aligned_benchmark, benchmark_column_name);
    if (returns_values.size() < window) {
        return make_series({}, returns_column_name, {});
    }

    const std::size_t out_len = returns_values.size() - window + 1U;
    std::vector<double> output_values(out_len, nan);
    detail::two_way_window_scan<detail::paired_cov_state>(
        returns_values.size(), window,
        [returns_values, benchmark_values, risk_free](const std::size_t i) {
            return detail::make_paired_cov_elem(
                benchmark_values[i], returns_values[i], risk_free, false);
        },
        detail::combine_paired_cov,
        [&output_values, returns_values, benchmark_values, window, risk_free](
            const std::size_t start, const detail::paired_cov_state& state) {
            if (state.inf_count > 0U || !std::isfinite(risk_free)) {
                output_values[start] =
                    detail::direct_alpha_beta_span(
                        returns_values.subspan(start, window),
                        benchmark_values.subspan(start, window), risk_free, 1.0,
                        false)
                        .second;
                return;
            }
            if (state.n < 2U) {
                return;
            }
            const double b_var = state.m2_x / static_cast<double>(state.n);
            if (!(b_var >= minimum_variance)) {
                return;
            }
            const double beta_val = state.c_xy / state.m2_x;
            output_values[start] = std::isfinite(beta_val) ? beta_val : nan;
        });
    return make_series(endpoint_index(aligned_returns.get_index(), window),
                       returns_column_name, std::move(output_values));
}

dataframe roll_alpha_beta(const dataframe& returns,
                          const dataframe& benchmark,
                          const std::size_t window,
                          const double risk_free,
                          const frequency period,
                          const std::optional<double> annualization,
                          const std::string_view returns_column_name,
                          const std::string_view benchmark_column_name) {
    validate_window(window);
    auto [aligned_returns, aligned_benchmark] = align_on_common_index(
        returns, returns_column_name, benchmark, benchmark_column_name);
    const double factor = annualization_factor(period, annualization);
    const auto returns_values =
        require_double_column(aligned_returns, returns_column_name);
    const auto benchmark_values =
        require_double_column(aligned_benchmark, benchmark_column_name);
    if (returns_values.size() < window) {
        return two_column_output({}, {}, {});
    }

    const std::size_t out_len = returns_values.size() - window + 1U;
    std::vector<double> alpha_values(out_len, nan);
    std::vector<double> beta_values(out_len, nan);
    if (std::isfinite(risk_free) && std::isfinite(factor) && factor > 0.0) {
        detail::two_way_window_scan<detail::paired_cov_state>(
            returns_values.size(), window,
            [returns_values, benchmark_values, risk_free](const std::size_t i) {
                return detail::make_paired_cov_elem(
                    benchmark_values[i], returns_values[i], risk_free, true);
            },
            detail::combine_paired_cov,
            [&alpha_values, &beta_values, returns_values, benchmark_values,
             window, risk_free,
             factor](const std::size_t start,
                     const detail::paired_cov_state& state) {
                const auto [a, b] = eval_alpha_beta_state(
                    state, returns_values, benchmark_values, start, window,
                    risk_free, factor, true);
                if (std::isfinite(a) && std::isfinite(b)) {
                    alpha_values[start] = a;
                    beta_values[start] = b;
                }
            });
    }
    return two_column_output(
        endpoint_index(aligned_returns.get_index(), window),
        std::move(alpha_values), std::move(beta_values));
}

dataframe rolling_beta(const dataframe& returns,
                       const dataframe& factor_returns,
                       const std::size_t rolling_window,
                       const std::string_view returns_column_name,
                       const std::string_view factor_column_name) {
    validate_window(rolling_window);
    auto [aligned_returns, aligned_factors] = align_on_common_index(
        returns, returns_column_name, factor_returns, factor_column_name);
    const auto returns_values =
        require_double_column(aligned_returns, returns_column_name);
    const auto factor_values =
        require_double_column(aligned_factors, factor_column_name);
    return make_series(
        aligned_returns.get_index(), returns_column_name,
        full_index_beta_values(returns_values, factor_values, rolling_window));
}

dataframe rolling_beta(
    const dataframe& returns,
    const dataframe& factor_returns,
    const std::span<const std::string_view> factor_column_names,
    const std::size_t rolling_window,
    const std::string_view returns_column_name) {
    validate_window(rolling_window);
    static_cast<void>(require_double_column(returns, returns_column_name));
    validate_factor_columns(factor_returns, factor_column_names);

    dataframe result;
    bool has_index = false;
    for (const auto factor_column_name : factor_column_names) {
        auto [aligned_returns, aligned_factors] = align_on_common_index(
            returns, returns_column_name, factor_returns, factor_column_name);
        const auto returns_values =
            require_double_column(aligned_returns, returns_column_name);
        const auto factor_values =
            require_double_column(aligned_factors, factor_column_name);
        if (!has_index) {
            result.load_index(
                std::vector<timestamp>{aligned_returns.get_index()});
            has_index = true;
        }
        result.load_column<double>(
            std::string{factor_column_name}.c_str(),
            full_index_beta_values(returns_values, factor_values,
                                   rolling_window),
            hmdf::nan_policy::dont_pad_with_nans);
    }
    return result;
}

dataframe rolling_regression(const dataframe& returns,
                             const dataframe& benchmark,
                             const std::size_t rolling_window,
                             const std::string_view returns_column_name,
                             const std::string_view benchmark_column_name) {
    validate_window(rolling_window);
    auto [aligned_returns, aligned_benchmark] = align_on_common_index(
        returns, returns_column_name, benchmark, benchmark_column_name);
    const auto returns_values =
        require_double_column(aligned_returns, returns_column_name);
    const auto benchmark_values =
        require_double_column(aligned_benchmark, benchmark_column_name);

    std::vector<timestamp> output_index;
    std::vector<double> alpha_values;
    std::vector<double> beta_values;
    if (rolling_window >= 2U && returns_values.size() >= rolling_window) {
        const std::size_t max_out = returns_values.size() - rolling_window + 1U;
        output_index.reserve(max_out);
        alpha_values.reserve(max_out);
        beta_values.reserve(max_out);
        const auto& index = aligned_returns.get_index();
        detail::two_way_window_scan<detail::paired_cov_state>(
            returns_values.size(), rolling_window,
            [returns_values, benchmark_values](const std::size_t i) {
                return detail::make_paired_cov_elem(
                    benchmark_values[i], returns_values[i], 0.0, false);
            },
            detail::combine_paired_cov,
            [&output_index, &alpha_values, &beta_values, &index,
             rolling_window](const std::size_t start,
                             const detail::paired_cov_state& state) {
                if (state.inf_count > 0U || state.n != rolling_window ||
                    state.m2_x == 0.0) {
                    return;
                }
                const double beta_val = state.c_xy / state.m2_x;
                const double alpha_val =
                    state.mean_y - beta_val * state.mean_x;
                if (std::isfinite(beta_val) && std::isfinite(alpha_val)) {
                    output_index.push_back(index[start + rolling_window - 1U]);
                    alpha_values.push_back(alpha_val);
                    beta_values.push_back(beta_val);
                }
            });
    }
    return two_column_output(std::move(output_index), std::move(alpha_values),
                             std::move(beta_values));
}

dataframe roll_up_capture(const dataframe& returns,
                          const dataframe& benchmark,
                          const std::size_t window,
                          const frequency period,
                          const std::string_view returns_column_name,
                          const std::string_view benchmark_column_name) {
    validate_window(window);
    auto [aligned_returns, aligned_benchmark] = align_on_common_index(
        returns, returns_column_name, benchmark, benchmark_column_name);
    const auto returns_values =
        require_double_column(aligned_returns, returns_column_name);
    const auto benchmark_values =
        require_double_column(aligned_benchmark, benchmark_column_name);
    const double factor = annualization_factor(period, std::nullopt);
    if (returns_values.size() < window) {
        return make_series({}, returns_column_name, {});
    }

    const std::size_t out_len = returns_values.size() - window + 1U;
    std::vector<double> output_values(out_len, nan);
    detail::two_way_window_scan<detail::capture_side_state>(
        returns_values.size(), window,
        [returns_values, benchmark_values](const std::size_t i) {
            const double r = returns_values[i];
            const double b = benchmark_values[i];
            return (std::isfinite(r) && std::isfinite(b) && b > 0.0)
                       ? detail::make_capture_side(r, b)
                       : detail::capture_side_state{};
        },
        detail::combine_capture_side,
        [&output_values, returns_values, benchmark_values, window, factor](
            const std::size_t start, const detail::capture_side_state& state) {
            output_values[start] =
                state.special_count > 0U
                    ? detail::direct_capture_side_span(
                          returns_values.subspan(start, window),
                          benchmark_values.subspan(start, window), factor, true)
                    : detail::eval_capture_side_fast(state, factor);
        });
    return make_series(endpoint_index(aligned_returns.get_index(), window),
                       returns_column_name, std::move(output_values));
}

dataframe roll_down_capture(const dataframe& returns,
                            const dataframe& benchmark,
                            const std::size_t window,
                            const frequency period,
                            const std::string_view returns_column_name,
                            const std::string_view benchmark_column_name) {
    validate_window(window);
    auto [aligned_returns, aligned_benchmark] = align_on_common_index(
        returns, returns_column_name, benchmark, benchmark_column_name);
    const auto returns_values =
        require_double_column(aligned_returns, returns_column_name);
    const auto benchmark_values =
        require_double_column(aligned_benchmark, benchmark_column_name);
    const double factor = annualization_factor(period, std::nullopt);
    if (returns_values.size() < window) {
        return make_series({}, returns_column_name, {});
    }

    const std::size_t out_len = returns_values.size() - window + 1U;
    std::vector<double> output_values(out_len, nan);
    detail::two_way_window_scan<detail::capture_side_state>(
        returns_values.size(), window,
        [returns_values, benchmark_values](const std::size_t i) {
            const double r = returns_values[i];
            const double b = benchmark_values[i];
            return (std::isfinite(r) && std::isfinite(b) && b < 0.0)
                       ? detail::make_capture_side(r, b)
                       : detail::capture_side_state{};
        },
        detail::combine_capture_side,
        [&output_values, returns_values, benchmark_values, window, factor](
            const std::size_t start, const detail::capture_side_state& state) {
            output_values[start] =
                state.special_count > 0U
                    ? detail::direct_capture_side_span(
                          returns_values.subspan(start, window),
                          benchmark_values.subspan(start, window), factor,
                          false)
                    : detail::eval_capture_side_fast(state, factor);
        });
    return make_series(endpoint_index(aligned_returns.get_index(), window),
                       returns_column_name, std::move(output_values));
}

dataframe roll_up_down_capture(const dataframe& returns,
                               const dataframe& benchmark,
                               const std::size_t window,
                               const frequency period,
                               const std::string_view returns_column_name,
                               const std::string_view benchmark_column_name) {
    validate_window(window);
    auto [aligned_returns, aligned_benchmark] = align_on_common_index(
        returns, returns_column_name, benchmark, benchmark_column_name);
    const auto returns_values =
        require_double_column(aligned_returns, returns_column_name);
    const auto benchmark_values =
        require_double_column(aligned_benchmark, benchmark_column_name);
    const double factor = annualization_factor(period, std::nullopt);
    if (returns_values.size() < window) {
        return make_series({}, returns_column_name, {});
    }

    const std::size_t out_len = returns_values.size() - window + 1U;
    std::vector<double> output_values(out_len, nan);
    detail::two_way_window_scan<detail::capture_both_state>(
        returns_values.size(), window,
        [returns_values, benchmark_values](const std::size_t i) {
            return detail::make_capture_both_elem(returns_values[i],
                                                  benchmark_values[i]);
        },
        detail::combine_capture_both,
        [&output_values, returns_values, benchmark_values, window, factor](
            const std::size_t start, const detail::capture_both_state& state) {
            const double up =
                state.up.special_count > 0U
                    ? detail::direct_capture_side_span(
                          returns_values.subspan(start, window),
                          benchmark_values.subspan(start, window), factor, true)
                    : detail::eval_capture_side_fast(state.up, factor);
            const double down =
                state.down.special_count > 0U
                    ? detail::direct_capture_side_span(
                          returns_values.subspan(start, window),
                          benchmark_values.subspan(start, window), factor,
                          false)
                    : detail::eval_capture_side_fast(state.down, factor);
            if (std::isfinite(up) && std::isfinite(down) && down != 0.0) {
                const double ratio = up / down;
                output_values[start] = std::isfinite(ratio) ? ratio : nan;
            }
        });
    return make_series(endpoint_index(aligned_returns.get_index(), window),
                       returns_column_name, std::move(output_values));
}

dataframe roll_annual_volatility(const dataframe& returns,
                                 const std::size_t window,
                                 const frequency period,
                                 const std::optional<double> annualization,
                                 const std::string_view column) {
    const double factor = annualization_factor(period, annualization);
    validate_window(window);
    const auto values = require_double_column(returns, column);
    if (values.size() < window) {
        return make_series({}, column, {});
    }

    const std::size_t out_len = values.size() - window + 1U;
    std::vector<double> output_values(out_len, nan);
    const double sqrt_factor = std::sqrt(factor);
    detail::two_way_window_scan<detail::moment1d_state>(
        values.size(), window,
        [values](const std::size_t i) {
            return detail::make_moment1d_elem(values[i], 0.0);
        },
        detail::combine_moment1d,
        [&output_values, values, window, factor, sqrt_factor](
            const std::size_t start, const detail::moment1d_state& state) {
            if (state.inf_count > 0U) {
                output_values[start] = detail::direct_annual_volatility_span(
                    values.subspan(start, window), factor);
                return;
            }
            if (state.n < 2U) {
                output_values[start] = nan;
                return;
            }
            output_values[start] =
                std::sqrt(state.m2 / static_cast<double>(state.n - 1U)) *
                sqrt_factor;
        });
    return make_series(endpoint_index(returns.get_index(), window), column,
                       std::move(output_values));
}

dataframe roll_sortino_ratio(const dataframe& returns,
                             const std::size_t window,
                             const double required_return,
                             const frequency period,
                             const std::optional<double> annualization,
                             const std::string_view column) {
    const double factor = annualization_factor(period, annualization);
    validate_window(window);
    const auto values = require_double_column(returns, column);
    if (values.size() < window) {
        return make_series({}, column, {});
    }

    const std::size_t out_len = values.size() - window + 1U;
    std::vector<double> output_values(out_len, nan);
    if (window >= 2U) {
        if (!std::isfinite(required_return)) {
            for (std::size_t start = 0U; start < out_len; ++start) {
                output_values[start] = detail::direct_sortino_span(
                    values.subspan(start, window), required_return, factor);
            }
        } else {
            const double sqrt_factor = std::sqrt(factor);
            detail::two_way_window_scan<detail::sortino_state>(
                values.size(), window,
                [values, required_return](const std::size_t i) {
                    return detail::make_sortino_elem(values[i],
                                                     required_return);
                },
                detail::combine_sortino,
                [&output_values, values, window, required_return, factor,
                 sqrt_factor](const std::size_t start,
                              const detail::sortino_state& state) {
                    if (state.inf_count > 0U) {
                        output_values[start] = detail::direct_sortino_span(
                            values.subspan(start, window), required_return,
                            factor);
                        return;
                    }
                    if (state.n == 0U) {
                        output_values[start] = nan;
                        return;
                    }
                    const double count = static_cast<double>(state.n);
                    const double ann_mean = (state.sum_excess / count) * factor;
                    const double ann_down =
                        std::sqrt(state.sum_downside_sq / count) * sqrt_factor;
                    output_values[start] = ann_mean / ann_down;
                });
        }
    }
    return make_series(endpoint_index(returns.get_index(), window), column,
                       std::move(output_values));
}

}  // namespace fincore
