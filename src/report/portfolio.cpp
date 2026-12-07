#include <fincore/report/portfolio.hpp>

#include <fincore/detail/json.hpp>
#include <fincore/detail/numeric.hpp>
#include <fincore/metrics/alpha_beta.hpp>
#include <fincore/metrics/drawdown.hpp>
#include <fincore/metrics/ratios.hpp>
#include <fincore/metrics/returns.hpp>
#include <fincore/metrics/risk.hpp>
#include <fincore/metrics/rolling.hpp>
#include <fincore/portfolio/positions.hpp>
#include <fincore/portfolio/transactions.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <typeindex>
#include <utility>
#include <vector>

namespace fincore {
namespace {

constexpr double quiet_nan = std::numeric_limits<double>::quiet_NaN();

double finite_quotient(const double numerator, const double denominator) {
    if (denominator == 0.0) {
        return quiet_nan;
    }
    const double result = numerator / denominator;
    return std::isfinite(result) ? result : quiet_nan;
}

report_metric number_metric(std::string key, std::string label,
                            std::string unit, const double value) {
    report_metric metric;
    metric.key = std::move(key);
    metric.label = std::move(label);
    metric.unit = std::move(unit);
    if (std::isfinite(value)) {
        metric.number = value;
    }
    return metric;
}

report_series make_series(std::string key, std::string title,
                          std::string y_label, std::string unit) {
    report_series series;
    series.key = std::move(key);
    series.title = std::move(title);
    series.x_label = "timestamp";
    series.y_label = std::move(y_label);
    series.unit = std::move(unit);
    return series;
}

report_cell numeric_cell(const double value) {
    if (!std::isfinite(value)) {
        return report_cell::missing();
    }
    return report_cell::number_cell(value);
}

// The two curves handle a missing return differently on purpose: this one treats
// it as no growth and still emits the timestamp, so the reported path stays
// continuous, while drawdown_curve below multiplies the raw value and lets a NaN
// appear in the series for whoever renders it.
report_series cumulative_series(std::string key, std::string title,
                                const dataframe& frame,
                                const std::string_view column) {
    auto series =
        make_series(std::move(key), std::move(title), "growth_multiple",
                    "growth_multiple");
    const auto values = require_double_column(frame, column);
    const auto& idx = frame.get_index();
    series.x.resize(values.size());
    series.y.resize(values.size());
    double growth = 1.0;
    for (std::size_t index = 0; index < values.size(); ++index) {
        growth *= 1.0 + (std::isfinite(values[index]) ? values[index] : 0.0);
        series.x[index] = static_cast<double>(idx[index]);
        series.y[index] = growth;
    }
    return series;
}

// Project the first genuine double column of a value-owned frame.
report_series frame_series(const dataframe& frame, std::string key,
                           std::string title, std::string y_label,
                           std::string unit) {
    auto series =
        make_series(std::move(key), std::move(title), std::move(y_label),
                    std::move(unit));
    const auto& idx = frame.get_index();
    for (const auto& info : frame.get_columns_info<double>()) {
        if (std::get<2>(info) != typeid(double)) {
            continue;
        }
        const std::string name{std::get<0>(info).c_str()};
        const auto& values = frame.get_column<double>(name.c_str());
        series.x.reserve(values.size());
        series.y.reserve(values.size());
        for (std::size_t index = 0; index < values.size(); ++index) {
            if (!std::isfinite(values[index])) {
                continue;
            }
            series.x.push_back(static_cast<double>(idx[index]));
            series.y.push_back(values[index]);
        }
        break;
    }
    return series;
}

dataframe align_positions(const dataframe& returns,
                          const dataframe& positions) {
    const auto& pos_index = positions.get_index();
    if (pos_index.empty()) {
        throw input_error{"positions must contain at least one row"};
    }
    if (std::adjacent_find(pos_index.begin(), pos_index.end()) !=
        pos_index.end()) {
        throw input_error{"positions index must be unique"};
    }
    const std::string cash_name{cash_column};
    if (positions.has_column(cash_name.c_str())) {
        static_cast<void>(require_double_column(positions, cash_column));
    }
    std::vector<std::string> names;
    std::vector<const double*> columns;
    for (const auto& info : positions.get_columns_info<double>()) {
        if (std::get<2>(info) != typeid(double)) {
            continue;
        }
        const std::string name{std::get<0>(info).c_str()};
        const auto& values = positions.get_column<double>(name.c_str());
        if (values.size() != pos_index.size()) {
            throw input_error{
                "numeric position columns must match the frame index length"};
        }
        for (const double value : values) {
            if (!std::isfinite(value)) {
                throw input_error{
                    "positions must contain only finite values"};
            }
        }
        names.push_back(name);
        columns.push_back(values.data());
    }
    if (names.empty()) {
        throw input_error{"positions must contain at least one double column"};
    }

    const auto& ret_index = returns.get_index();
    dataframe aligned;
    aligned.load_index(std::vector<timestamp>(ret_index));

    if (pos_index.size() == ret_index.size() &&
        std::equal(pos_index.begin(), pos_index.end(), ret_index.begin())) {
        for (std::size_t column = 0; column < names.size(); ++column) {
            std::vector<double> values(columns[column],
                                       columns[column] + ret_index.size());
            aligned.load_column<double>(names[column].c_str(),
                                        std::move(values),
                                        hmdf::nan_policy::dont_pad_with_nans);
        }
        return aligned;
    }

    std::vector<std::pair<timestamp, std::size_t>> sorted_pos;
    sorted_pos.reserve(pos_index.size());
    for (std::size_t index = 0; index < pos_index.size(); ++index) {
        sorted_pos.emplace_back(pos_index[index], index);
    }
    std::sort(sorted_pos.begin(), sorted_pos.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (std::size_t i = 1U; i < sorted_pos.size(); ++i) {
        if (sorted_pos[i - 1U].first == sorted_pos[i].first) {
            throw input_error{"positions index must be unique"};
        }
    }

    std::vector<std::size_t> row_map(ret_index.size());
    for (std::size_t r = 0; r < ret_index.size(); ++r) {
        const timestamp date = ret_index[r];
        const auto it = std::lower_bound(
            sorted_pos.begin(), sorted_pos.end(), date,
            [](const auto& entry, const timestamp target) {
                return entry.first < target;
            });
        if (it == sorted_pos.end() || it->first != date) {
            throw input_error{"positions must cover every return timestamp"};
        }
        row_map[r] = it->second;
    }
    for (std::size_t column = 0; column < names.size(); ++column) {
        std::vector<double> values(ret_index.size());
        const double* src = columns[column];
        for (std::size_t r = 0; r < ret_index.size(); ++r) {
            values[r] = src[row_map[r]];
        }
        aligned.load_column<double>(names[column].c_str(), std::move(values),
                                    hmdf::nan_policy::dont_pad_with_nans);
    }
    return aligned;
}

constexpr std::int64_t day_ns = 86'400'000'000'000LL;

report_section transactions_section(
    std::span<const portfolio_transaction> transactions) {
    report_section section;
    section.key = "transactions";
    section.title = "Transactions";
    std::vector<std::pair<timestamp, std::pair<std::size_t, double>>> by_day;
    by_day.reserve(transactions.size());
    std::vector<std::string_view> symbols;
    symbols.reserve(transactions.size());
    for (const auto& transaction : transactions) {
        if (!std::isfinite(transaction.amount) ||
            !std::isfinite(transaction.price)) {
            throw input_error{
                "transactions must contain finite amount and price values"};
        }
        timestamp day = transaction.date / day_ns;
        if (transaction.date % day_ns < 0) {
            --day;
        }
        day *= day_ns;
        const double notional = std::abs(transaction.amount) * transaction.price;
        if (!by_day.empty() && by_day.back().first == day) {
            ++by_day.back().second.first;
            by_day.back().second.second += notional;
        } else if (by_day.empty() || by_day.back().first < day) {
            by_day.emplace_back(day, std::make_pair(std::size_t{1U}, notional));
        } else {
            auto it = std::lower_bound(
                by_day.begin(), by_day.end(), day,
                [](const auto& entry, const timestamp target) {
                    return entry.first < target;
                });
            if (it != by_day.end() && it->first == day) {
                ++it->second.first;
                it->second.second += notional;
            } else {
                by_day.emplace(it, day,
                               std::make_pair(std::size_t{1U}, notional));
            }
        }
        symbols.emplace_back(transaction.symbol);
    }
    std::sort(symbols.begin(), symbols.end());
    const std::size_t unique_symbols = static_cast<std::size_t>(
        std::unique(symbols.begin(), symbols.end()) - symbols.begin());

    double total_count = 0.0;
    double total_notional = 0.0;
    for (const auto& [day, entry] : by_day) {
        total_count += static_cast<double>(entry.first);
        total_notional += entry.second;
    }
    const auto day_count = static_cast<double>(by_day.size());
    section.metrics = {
        number_metric("transaction_count", "Transaction count", "count",
                      static_cast<double>(transactions.size())),
        number_metric("trading_days", "Trading days", "count", day_count),
        number_metric("average_daily_transactions",
                      "Average daily transactions", "count",
                      day_count > 0.0 ? total_count / day_count : quiet_nan),
        number_metric("average_daily_notional", "Average daily notional",
                      "notional",
                      day_count > 0.0 ? total_notional / day_count : quiet_nan),
        number_metric("symbol_count", "Symbol count", "count",
                      static_cast<double>(unique_symbols))};

    auto daily_count = make_series("daily_transaction_count", "Trades",
                                   "count", "count");
    auto daily_notional = make_series("daily_transaction_notional",
                                      "Notional", "notional", "notional");
    daily_count.x.reserve(by_day.size());
    daily_count.y.reserve(by_day.size());
    daily_notional.x.reserve(by_day.size());
    daily_notional.y.reserve(by_day.size());
    for (const auto& [day, entry] : by_day) {
        daily_count.x.push_back(static_cast<double>(day));
        daily_count.y.push_back(static_cast<double>(entry.first));
        daily_notional.x.push_back(static_cast<double>(day));
        daily_notional.y.push_back(entry.second);
    }
    section.series.push_back(std::move(daily_count));
    section.series.push_back(std::move(daily_notional));
    return section;
}

report_section portfolio_section(
    const dataframe& positions,
    const std::optional<dataframe>& turnover_frame) {
    report_section section;
    section.key = "portfolio";
    section.title = "Portfolio exposure";
    std::size_t asset_count = 0U;
    for (const auto& info : positions.get_columns_info<double>()) {
        if (std::get<2>(info) == typeid(double) &&
            std::string{std::get<0>(info).c_str()} != cash_column) {
            ++asset_count;
        }
    }
    const auto leverage_frame = gross_lev(positions);
    const auto leverage = require_double_column(leverage_frame, "gross_lev");
    double total = 0.0;
    double maximum = 0.0;
    std::size_t finite = 0U;
    for (const double value : leverage) {
        if (std::isfinite(value)) {
            total += value;
            maximum = std::max(maximum, value);
            ++finite;
        }
    }
    section.metrics = {
        number_metric("asset_count", "Asset count", "count",
                      static_cast<double>(asset_count)),
        number_metric("average_gross_leverage", "Average gross leverage",
                      "ratio",
                      finite > 0U ? total / static_cast<double>(finite)
                                  : quiet_nan),
        number_metric("maximum_gross_leverage", "Maximum gross leverage",
                      "ratio", maximum)};
    section.series.push_back(frame_series(leverage_frame, "gross_leverage",
                                          "Gross leverage", "leverage",
                                          "ratio"));
    if (turnover_frame.has_value()) {
        const auto& turnover_values =
            require_double_column(*turnover_frame, "turnover");
        double total_turnover = 0.0;
        std::size_t turnover_count = 0U;
        for (const double value : turnover_values) {
            if (std::isfinite(value)) {
                total_turnover += value;
                ++turnover_count;
            }
        }
        section.metrics.push_back(number_metric(
            "average_turnover", "Average turnover", "ratio",
            turnover_count > 0U
                ? total_turnover / static_cast<double>(turnover_count)
                : quiet_nan));
        section.series.push_back(frame_series(*turnover_frame, "turnover",
                                              "Turnover", "turnover",
                                              "ratio"));
    }
    return section;
}

}  // namespace

report_document build_portfolio_report(const dataframe& returns,
                                       const dataframe* benchmark,
                                       std::string title,
                                       const dataframe* positions,
                                       const std::size_t rolling_window,
                                       const std::span<const portfolio_transaction>
                                           transactions) {
    if (rolling_window == 0U) {
        throw input_error{"rolling_window must be positive"};
    }
    const auto values = require_double_column(returns, returns_column);
    const auto& ret_index = returns.get_index();
    const std::size_t n = values.size();

    report_document document;
    document.domain = "portfolio";
    document.title = std::move(title);
    document.metadata = {{"observations", std::to_string(n)},
                         {"period", "daily"},
                         {"rolling_window", std::to_string(rolling_window)}};

    auto returns_series =
        make_series("returns", "Strategy return", "return", "decimal_return");
    auto cum_series = make_series("cumulative_returns", "Cumulative returns",
                                  "growth_multiple", "growth_multiple");
    auto dd_series =
        make_series("drawdown", "Drawdown", "drawdown", "decimal_return");
    returns_series.x.resize(n);
    returns_series.y.resize(n);
    cum_series.x.resize(n);
    cum_series.y.resize(n);
    dd_series.x.resize(n);
    dd_series.y.resize(n);

    bool all_finite = true;
    for (std::size_t i = 0; i < n; ++i) {
        if (!std::isfinite(values[i])) {
            all_finite = false;
            break;
        }
    }

    report_section performance;
    performance.key = "performance";
    performance.title = "Performance";

    if (all_finite && n >= 2U) {
        double wealth = 1.0;
        double peak = 1.0;
        double min_dd = 0.0;
        double sum = 0.0;
        double gains = 0.0;
        double losses = 0.0;
        double squared_downside = 0.0;
        double cum_log = 0.0;
        bool valid_logs = true;
        std::vector<double> cum_logs(n);

        for (std::size_t i = 0; i < n; ++i) {
            const double v = values[i];
            const auto x_ts = static_cast<double>(ret_index[i]);
            returns_series.x[i] = x_ts;
            returns_series.y[i] = v;

            wealth *= 1.0 + v;
            cum_series.x[i] = x_ts;
            cum_series.y[i] = wealth;

            peak = std::max(peak, wealth);
            const double dd = peak > 0.0 ? wealth / peak - 1.0 : 0.0;
            dd_series.x[i] = x_ts;
            dd_series.y[i] = dd;
            min_dd = std::min(min_dd, dd);

            sum += v;
            if (v > 0.0) {
                gains += v;
            } else if (v < 0.0) {
                losses -= v;
                squared_downside += v * v;
            }

            if (valid_logs) {
                const double lr = std::log1p(v);
                if (!std::isfinite(lr)) {
                    valid_logs = false;
                } else {
                    cum_log += lr;
                    if (!std::isfinite(cum_log)) {
                        valid_logs = false;
                    } else {
                        cum_logs[i] = cum_log;
                    }
                }
            }
        }

        const double count_d = static_cast<double>(n);
        const double cum_ret = wealth - 1.0;
        const double ann_ret =
            wealth <= 0.0
                ? -1.0
                : std::pow(wealth, daily_annualization / count_d) - 1.0;
        const double mean_val = sum / count_d;
        double sq_dev = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double dev = values[i] - mean_val;
            sq_dev += dev * dev;
        }
        const double sqrt_ann = std::sqrt(daily_annualization);
        const double sample_std = std::sqrt(sq_dev / (count_d - 1.0));
        const double ann_vol = sample_std * sqrt_ann;
        const double sharpe_val = mean_val * sqrt_ann / sample_std;
        const double max_dd_val = max_drawdown(returns);
        const double calmar_val =
            !(max_dd_val < 0.0)
                ? quiet_nan
                : finite_quotient(ann_ret, std::fabs(max_dd_val));

        double stability_val = quiet_nan;
        if (valid_logs) {
            double log_sum = 0.0;
            for (const double cl : cum_logs) {
                log_sum += cl;
            }
            const double mean_time = (count_d - 1.0) / 2.0;
            const double mean_resp = log_sum / count_d;
            double time_ss = 0.0;
            double resp_ss = 0.0;
            double cross = 0.0;
            for (std::size_t i = 0; i < n; ++i) {
                const double dt = static_cast<double>(i) - mean_time;
                const double dr = cum_logs[i] - mean_resp;
                time_ss += dt * dt;
                resp_ss += dr * dr;
                cross += dt * dr;
            }
            if (time_ss > 0.0 && resp_ss > 0.0 && std::isfinite(cross)) {
                const double r2 = cross * cross / (time_ss * resp_ss);
                if (std::isfinite(r2)) {
                    stability_val = r2;
                }
            }
        }

        const double omega_val =
            (losses > 0.0 && std::isfinite(gains) && std::isfinite(losses))
                ? finite_quotient(gains, losses)
                : quiet_nan;
        const double sortino_val =
            (mean_val * daily_annualization) /
            (std::sqrt(squared_downside / count_d) * sqrt_ann);

        std::vector<double> scratch(values.begin(), values.end());
        const double var_val = detail::linear_percentile_inplace(scratch, 0.05);
        const double lower_abs = std::abs(var_val);
        const double tail_val =
            lower_abs == 0.0
                ? quiet_nan
                : std::abs(detail::linear_percentile_inplace(scratch, 0.95)) /
                      lower_abs;

        performance.metrics = {
            number_metric("annual_return", "Annual return", "ratio", ann_ret),
            number_metric("cumulative_return", "Cumulative return", "ratio",
                          cum_ret),
            number_metric("annual_volatility", "Annual volatility", "ratio",
                          ann_vol),
            number_metric("sharpe_ratio", "Sharpe ratio", "ratio", sharpe_val),
            number_metric("calmar_ratio", "Calmar ratio", "ratio", calmar_val),
            number_metric("stability", "Stability", "r_squared", stability_val),
            number_metric("max_drawdown", "Max drawdown", "ratio", max_dd_val),
            number_metric("omega_ratio", "Omega ratio", "ratio", omega_val),
            number_metric("sortino_ratio", "Sortino ratio", "ratio",
                          sortino_val),
            number_metric("tail_ratio", "Tail ratio", "ratio", tail_val),
            number_metric("value_at_risk", "Historical VaR", "return",
                          var_val)};
    } else {
        double cum_growth = 1.0;
        double dd_growth = 1.0;
        double dd_peak = 1.0;
        for (std::size_t i = 0; i < n; ++i) {
            const auto x_ts = static_cast<double>(ret_index[i]);
            returns_series.x[i] = x_ts;
            returns_series.y[i] = values[i];
            cum_growth *= 1.0 + (std::isfinite(values[i]) ? values[i] : 0.0);
            cum_series.x[i] = x_ts;
            cum_series.y[i] = cum_growth;
            dd_growth *= 1.0 + values[i];
            dd_peak = std::max(dd_peak, dd_growth);
            dd_series.x[i] = x_ts;
            dd_series.y[i] = dd_peak > 0.0 ? dd_growth / dd_peak - 1.0 : 0.0;
        }
        performance.metrics = {
            number_metric("annual_return", "Annual return", "ratio",
                          annual_return(returns)),
            number_metric("cumulative_return", "Cumulative return", "ratio",
                          cumulative_return(returns)),
            number_metric("annual_volatility", "Annual volatility", "ratio",
                          annual_volatility(returns)),
            number_metric("sharpe_ratio", "Sharpe ratio", "ratio",
                          sharpe_ratio(returns)),
            number_metric("calmar_ratio", "Calmar ratio", "ratio",
                          calmar_ratio(returns)),
            number_metric("stability", "Stability", "r_squared",
                          stability_of_timeseries(returns)),
            number_metric("max_drawdown", "Max drawdown", "ratio",
                          max_drawdown(returns)),
            number_metric("omega_ratio", "Omega ratio", "ratio",
                          omega_ratio(returns)),
            number_metric("sortino_ratio", "Sortino ratio", "ratio",
                          sortino_ratio(returns)),
            number_metric("tail_ratio", "Tail ratio", "ratio",
                          tail_ratio(returns)),
            number_metric("value_at_risk", "Historical VaR", "return",
                          historical_value_at_risk(returns))};
    }

    performance.series.push_back(std::move(returns_series));
    performance.series.push_back(std::move(cum_series));
    performance.series.push_back(std::move(dd_series));
    performance.series.push_back(frame_series(
        roll_sharpe_ratio(returns, rolling_window), "rolling_sharpe",
        "Rolling Sharpe", "sharpe", "ratio"));
    performance.series.push_back(frame_series(
        roll_annual_volatility(returns, rolling_window),
        "rolling_volatility", "Rolling volatility", "volatility",
        "annualized_decimal_return"));
    performance.series.push_back(frame_series(
        aggregate_returns(returns, return_aggregation_period::monthly),
        "monthly_returns", "Monthly return", "return", "decimal_return"));

    report_table drawdowns;
    drawdowns.key = "drawdowns";
    drawdowns.title = "Top drawdowns";
    drawdowns.columns = {"rank", "net_drawdown", "peak", "valley",
                         "recovery", "duration_business_days"};
    const auto windows = gen_drawdown_table(returns, 5U);
    drawdowns.rows.reserve(windows.size());
    for (std::size_t index = 0; index < windows.size(); ++index) {
        const auto& window = windows[index];
        std::vector<report_cell> row;
        row.reserve(6U);
        row.push_back(report_cell::number_cell(
            static_cast<double>(index + 1U)));
        row.push_back(numeric_cell(window.net_drawdown_percent));
        row.push_back(window.peak.has_value()
                          ? report_cell::text_cell(detail::format_timestamp(
                                *window.peak))
                          : report_cell::missing());
        row.push_back(window.valley.has_value()
                          ? report_cell::text_cell(detail::format_timestamp(
                                *window.valley))
                          : report_cell::missing());
        row.push_back(window.recovery.has_value()
                          ? report_cell::text_cell(detail::format_timestamp(
                                *window.recovery))
                          : report_cell::missing());
        row.push_back(window.duration_business_days.has_value()
                          ? numeric_cell(static_cast<double>(
                                *window.duration_business_days))
                          : report_cell::missing());
        drawdowns.rows.push_back(std::move(row));
    }
    performance.tables.push_back(std::move(drawdowns));
    performance.notes.push_back(
        "Metrics are computed once from the supplied daily returns; the "
        "report does not recalculate them.");
    document.sections.push_back(std::move(performance));

    if (benchmark != nullptr) {
        report_section section;
        section.key = "benchmark";
        section.title = "Benchmark comparison";
        const auto aligned = align_on_common_index(
            returns, returns_column, *benchmark, benchmark_column);
        const auto strategy_values =
            require_double_column(aligned.first, returns_column);
        const auto benchmark_values =
            require_double_column(aligned.second, benchmark_column);
        const std::size_t m = strategy_values.size();
        bool bench_all_finite = (m >= 2U);
        for (std::size_t i = 0; i < m; ++i) {
            if (!std::isfinite(strategy_values[i]) ||
                !std::isfinite(benchmark_values[i])) {
                bench_all_finite = false;
                break;
            }
        }

        double ir_val = quiet_nan;
        double te_val = quiet_nan;
        double up = quiet_nan;
        double down = quiet_nan;
        double alpha_val = quiet_nan;
        double beta_val = quiet_nan;

        if (bench_all_finite) {
            std::vector<double> active(m);
            double active_sum = 0.0;
            double b_sum = 0.0;
            double up_r_wealth = 1.0;
            double up_b_wealth = 1.0;
            std::size_t up_cnt = 0U;
            double down_r_wealth = 1.0;
            double down_b_wealth = 1.0;
            std::size_t down_cnt = 0U;

            for (std::size_t i = 0; i < m; ++i) {
                const double rv = strategy_values[i];
                const double bv = benchmark_values[i];
                const double act = rv - bv;
                active[i] = act;
                active_sum += act;
                b_sum += bv;
                if (bv > 0.0) {
                    up_r_wealth *= 1.0 + rv;
                    up_b_wealth *= 1.0 + bv;
                    ++up_cnt;
                } else if (bv < 0.0) {
                    down_r_wealth *= 1.0 + rv;
                    down_b_wealth *= 1.0 + bv;
                    ++down_cnt;
                }
            }
            const double md = static_cast<double>(m);
            const double active_mean = active_sum / md;
            double active_sq = 0.0;
            const double b_mean = b_sum / md;
            double cov = 0.0;
            double b_var = 0.0;
            for (std::size_t i = 0; i < m; ++i) {
                const double da = active[i] - active_mean;
                active_sq += da * da;
                const double db = benchmark_values[i] - b_mean;
                cov += db * strategy_values[i];
                b_var += db * db;
            }
            const double sqrt_ann = std::sqrt(daily_annualization);
            te_val = std::sqrt(active_sq / (md - 1.0)) * sqrt_ann;
            if (te_val > 0.0 && std::isfinite(te_val)) {
                ir_val = finite_quotient(active_mean * daily_annualization,
                                         te_val);
            }
            if (up_cnt > 0U) {
                const double ann_up_r =
                    up_r_wealth <= 0.0
                        ? -1.0
                        : std::pow(up_r_wealth,
                                   daily_annualization /
                                       static_cast<double>(up_cnt)) -
                              1.0;
                const double ann_up_b =
                    up_b_wealth <= 0.0
                        ? -1.0
                        : std::pow(up_b_wealth,
                                   daily_annualization /
                                       static_cast<double>(up_cnt)) -
                              1.0;
                if (std::isfinite(ann_up_r) && std::isfinite(ann_up_b) &&
                    ann_up_b != 0.0) {
                    up = finite_quotient(ann_up_r, ann_up_b);
                }
            }
            if (down_cnt > 0U) {
                const double ann_dn_r =
                    down_r_wealth <= 0.0
                        ? -1.0
                        : std::pow(down_r_wealth,
                                   daily_annualization /
                                       static_cast<double>(down_cnt)) -
                              1.0;
                const double ann_dn_b =
                    down_b_wealth <= 0.0
                        ? -1.0
                        : std::pow(down_b_wealth,
                                   daily_annualization /
                                       static_cast<double>(down_cnt)) -
                              1.0;
                if (std::isfinite(ann_dn_r) && std::isfinite(ann_dn_b) &&
                    ann_dn_b != 0.0) {
                    down = finite_quotient(ann_dn_r, ann_dn_b);
                }
            }
            cov /= md;
            b_var /= md;
            if (b_var >= 1.0e-30) {
                const double b_cand = cov / b_var;
                if (std::isfinite(b_cand)) {
                    beta_val = b_cand;
                    double total_alpha = 0.0;
                    for (std::size_t i = 0; i < m; ++i) {
                        total_alpha +=
                            strategy_values[i] - beta_val * benchmark_values[i];
                    }
                    const double a_cand =
                        std::pow(1.0 + total_alpha / md, daily_annualization) -
                        1.0;
                    if (std::isfinite(a_cand)) {
                        alpha_val = a_cand;
                    }
                }
            }
        } else {
            up = up_capture(aligned.first, aligned.second);
            down = down_capture(aligned.first, aligned.second);
            std::vector<double> active;
            active.reserve(m);
            for (std::size_t index = 0; index < m; ++index) {
                active.push_back(strategy_values[index] -
                                 benchmark_values[index]);
            }
            te_val = std::sqrt(detail::sample_variance(active)) *
                     std::sqrt(daily_annualization);
            ir_val = information_ratio(aligned.first, aligned.second);
            alpha_val = alpha(aligned.first, aligned.second);
            beta_val = beta(aligned.first, aligned.second);
        }

        section.metrics = {
            number_metric("information_ratio", "Information ratio", "ratio",
                          ir_val),
            number_metric("tracking_error", "Tracking error", "ratio", te_val),
            number_metric("up_capture", "Up capture", "ratio", up),
            number_metric("down_capture", "Down capture", "ratio", down),
            number_metric("capture_ratio", "Capture ratio", "ratio",
                          std::isfinite(down) && down != 0.0 ? up / down
                                                             : quiet_nan),
            number_metric("alpha", "Alpha", "ratio", alpha_val),
            number_metric("beta", "Beta", "ratio", beta_val)};
        section.series.push_back(cumulative_series(
            "benchmark_cumulative_returns", "Benchmark cumulative returns",
            *benchmark, benchmark_column));
        section.series.push_back(frame_series(
            rolling_beta(aligned.first, aligned.second, rolling_window),
            "rolling_beta", "Strategy beta", "beta", "beta"));
        document.sections.push_back(std::move(section));
    }
    if (positions != nullptr) {
        const auto aligned = align_positions(returns, *positions);
        std::optional<dataframe> turnover_frame;
        if (!transactions.empty()) {
            std::map<timestamp, double> daily_volume;
            for (const auto& transaction : transactions) {
                timestamp day = transaction.date / day_ns;
                if (transaction.date % day_ns < 0) {
                    --day;
                }
                daily_volume[day * day_ns] +=
                    std::abs(transaction.amount) * transaction.price;
            }
            dataframe ledger;
            std::vector<timestamp> days;
            std::vector<double> amounts;
            days.reserve(daily_volume.size());
            amounts.reserve(daily_volume.size());
            for (const auto& [day, volume] : daily_volume) {
                days.push_back(day);
                amounts.push_back(volume);
            }
            ledger.load_index(std::move(days));
            ledger.load_column<double>("amount", std::move(amounts),
                                       hmdf::nan_policy::dont_pad_with_nans);
            ledger.load_column<double>(
                "price", std::vector<double>(daily_volume.size(), 1.0),
                hmdf::nan_policy::dont_pad_with_nans);
            turnover_frame = get_turnover(aligned, ledger);
        }
        document.sections.push_back(
            portfolio_section(aligned, turnover_frame));
    }
    if (!transactions.empty()) {
        document.sections.push_back(transactions_section(transactions));
    }
    return document;
}

}  // namespace fincore
