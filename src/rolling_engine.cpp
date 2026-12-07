#include <fincore/rolling_engine.hpp>

#include <fincore/detail/rolling_scan.hpp>
#include <fincore/metrics/alpha_beta.hpp>
#include <fincore/metrics/drawdown.hpp>
#include <fincore/metrics/ratios.hpp>
#include <fincore/metrics/returns.hpp>

#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace fincore {
namespace {

constexpr double nan = std::numeric_limits<double>::quiet_NaN();
constexpr double minimum_variance = 1.0e-30;

std::string_view metric_name(rolling_metric metric) {
    switch (metric) {
        case rolling_metric::mean_return:
            return "mean_return";
        case rolling_metric::volatility:
            return "volatility";
        case rolling_metric::sharpe:
            return "sharpe";
        case rolling_metric::max_drawdown:
            return "max_drawdown";
        case rolling_metric::beta:
            return "beta";
    }
    throw input_error{"unknown rolling metric"};
}

double direct_raw_mean_window(const std::span<const double> values,
                              const double annualization) noexcept {
    double total = 0.0;
    for (const double entry : values) {
        total += entry;
    }
    return total / static_cast<double>(values.size()) * annualization;
}

}  // namespace

rolling_engine::rolling_engine(dataframe returns,
                               std::optional<dataframe> benchmark,
                               std::size_t window,
                               double annualization)
    : returns_{std::move(returns)},
      benchmark_{std::move(benchmark)},
      window_{window},
      annualization_{annualization} {
    if (window_ < 2U) {
        throw input_error{"rolling window must be at least two observations"};
    }
    require_double_column(returns_, returns_column);
    if (benchmark_) {
        require_double_column(*benchmark_, benchmark_column);
    }
}

std::map<std::string, dataframe> rolling_engine::compute(
    std::span<const rolling_metric> metrics) const {
    bool want_mean = false;
    bool want_vol = false;
    bool want_sharpe = false;
    bool want_dd = false;
    bool want_beta = false;

    for (const auto metric : metrics) {
        static_cast<void>(metric_name(metric));
        if (metric == rolling_metric::beta && !benchmark_) {
            throw input_error{"benchmark is required to compute rolling beta"};
        }
        switch (metric) {
            case rolling_metric::mean_return:
                want_mean = true;
                break;
            case rolling_metric::volatility:
                want_vol = true;
                break;
            case rolling_metric::sharpe:
                want_sharpe = true;
                break;
            case rolling_metric::max_drawdown:
                want_dd = true;
                break;
            case rolling_metric::beta:
                want_beta = true;
                break;
        }
    }

    std::map<std::string, dataframe> result;
    if (metrics.empty()) {
        return result;
    }

    const auto returns_values = require_double_column(returns_, returns_column);
    const auto& returns_index = returns_.get_index();
    const std::size_t complete_windows =
        returns_values.size() < window_
            ? 0U
            : returns_values.size() - window_ + 1U;
    std::vector<timestamp> base_end_index;
    if ((want_mean || want_vol || want_sharpe || want_dd) &&
        complete_windows > 0U) {
        base_end_index.assign(
            returns_index.begin() + static_cast<std::ptrdiff_t>(window_ - 1U),
            returns_index.end());
    }

    if (want_mean || want_vol || want_sharpe) {
        std::vector<double> mean_out(want_mean ? complete_windows : 0U, nan);
        std::vector<double> vol_out(want_vol ? complete_windows : 0U, nan);
        std::vector<double> sharpe_out(want_sharpe ? complete_windows : 0U, nan);
        const double sqrt_ann = std::sqrt(annualization_);
        if (complete_windows > 0U) {
            detail::two_way_window_scan<detail::moment1d_state>(
                returns_values.size(), window_,
                [returns_values](const std::size_t i) {
                    return detail::make_moment1d_elem(returns_values[i], 0.0);
                },
                detail::combine_moment1d,
                [&, returns_values, sqrt_ann](
                    const std::size_t start,
                    const detail::moment1d_state& state) {
                    if (want_mean) {
                        if (state.nan_count > 0U) {
                            mean_out[start] = nan;
                        } else if (state.inf_count > 0U) {
                            mean_out[start] = direct_raw_mean_window(
                                returns_values.subspan(start, window_),
                                annualization_);
                        } else {
                            mean_out[start] = state.mean * annualization_;
                        }
                    }
                    if (want_vol || want_sharpe) {
                        if (state.inf_count > 0U) {
                            const auto win =
                                returns_values.subspan(start, window_);
                            if (want_vol) {
                                vol_out[start] =
                                    detail::direct_annual_volatility_span(
                                        win, annualization_);
                            }
                            if (want_sharpe) {
                                sharpe_out[start] = detail::direct_sharpe_span(
                                    win, 0.0, annualization_);
                            }
                        } else if (state.n >= 2U) {
                            const double sd = std::sqrt(
                                state.m2 / static_cast<double>(state.n - 1U));
                            if (want_vol) {
                                vol_out[start] = sd * sqrt_ann;
                            }
                            if (want_sharpe) {
                                sharpe_out[start] =
                                    (state.mean * sqrt_ann) / sd;
                            }
                        }
                    }
                });
        }
        if (want_mean) {
            result.emplace("mean_return",
                           make_series(base_end_index, returns_column,
                                       std::move(mean_out)));
        }
        if (want_vol) {
            result.emplace("volatility",
                           make_series(base_end_index, returns_column,
                                       std::move(vol_out)));
        }
        if (want_sharpe) {
            result.emplace("sharpe",
                           make_series(base_end_index, returns_column,
                                       std::move(sharpe_out)));
        }
    }

    if (want_dd) {
        std::vector<double> dd_out(complete_windows, nan);
        if (complete_windows > 0U) {
            detail::two_way_window_scan<detail::drawdown_state>(
                returns_values.size(), window_,
                [returns_values](const std::size_t i) {
                    return detail::make_drawdown_elem(returns_values[i], false);
                },
                detail::combine_drawdown,
                [&, returns_values](const std::size_t start,
                                    const detail::drawdown_state& state) {
                    dd_out[start] =
                        state.special_count > 0U
                            ? detail::direct_max_drawdown_span(
                                  returns_values.subspan(start, window_), false)
                            : state.max_dd;
                });
        }
        result.emplace("max_drawdown",
                       make_series(base_end_index, returns_column,
                                   std::move(dd_out)));
    }

    if (want_beta) {
        const auto [aligned_returns, aligned_benchmark] = align_on_common_index(
            returns_, returns_column, *benchmark_, benchmark_column);
        const auto aligned_r =
            require_double_column(aligned_returns, returns_column);
        const auto aligned_b =
            require_double_column(aligned_benchmark, benchmark_column);
        const auto& aligned_idx = aligned_returns.get_index();
        const std::size_t beta_windows =
            aligned_r.size() < window_ ? 0U : aligned_r.size() - window_ + 1U;
        std::vector<timestamp> beta_index;
        std::vector<double> beta_out(beta_windows, nan);
        if (beta_windows > 0U) {
            beta_index.assign(
                aligned_idx.begin() + static_cast<std::ptrdiff_t>(window_ - 1U),
                aligned_idx.end());
            detail::two_way_window_scan<detail::paired_cov_state>(
                aligned_r.size(), window_,
                [aligned_r, aligned_b](const std::size_t i) {
                    return detail::make_paired_cov_elem(
                        aligned_b[i], aligned_r[i], 0.0, false);
                },
                detail::combine_paired_cov,
                [&, aligned_r, aligned_b](
                    const std::size_t start,
                    const detail::paired_cov_state& state) {
                    if (state.inf_count > 0U) {
                        beta_out[start] =
                            detail::direct_alpha_beta_span(
                                aligned_r.subspan(start, window_),
                                aligned_b.subspan(start, window_), 0.0, 1.0,
                                false)
                                .second;
                        return;
                    }
                    if (state.n < 2U) {
                        return;
                    }
                    const double b_var =
                        state.m2_x / static_cast<double>(state.n);
                    if (!(b_var >= minimum_variance)) {
                        return;
                    }
                    const double beta_val = state.c_xy / state.m2_x;
                    beta_out[start] =
                        std::isfinite(beta_val) ? beta_val : nan;
                });
        }
        result.emplace("beta", make_series(std::move(beta_index), returns_column,
                                           std::move(beta_out)));
    }

    return result;
}

}  // namespace fincore
