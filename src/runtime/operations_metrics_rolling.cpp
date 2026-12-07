#include "operations_metrics_internal.hpp"

namespace fincore::runtime_metrics_internal {

void append_metrics_rolling_and_yearly(std::vector<operation_spec>& operations) {
    // -----------------------------------------------------------------
    operations.push_back(make_operation(
        "metrics.rolling.roll_alpha", "roll_alpha",
        [](const runtime_inputs& inputs) {
            return runtime_value(roll_alpha(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                size_or(inputs, "window", 252U),
                optional_double(inputs, "risk_free").value_or(0.0),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"window", "integer", "252"},
             {"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.rolling.roll_alpha_aligned", "roll_alpha",
        [](const runtime_inputs& inputs) {
            return runtime_value(roll_alpha(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                size_or(inputs, "window", 252U),
                optional_double(inputs, "risk_free").value_or(0.0),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"window", "integer", "252"},
             {"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.rolling.roll_alpha_beta", "roll_alpha_beta",
        [](const runtime_inputs& inputs) {
            return runtime_value(roll_alpha_beta(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                size_or(inputs, "window", 252U),
                optional_double(inputs, "risk_free").value_or(0.0),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"window", "integer", "252"},
             {"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.rolling.roll_alpha_beta_aligned", "roll_alpha_beta",
        [](const runtime_inputs& inputs) {
            return runtime_value(roll_alpha_beta(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                size_or(inputs, "window", 252U),
                optional_double(inputs, "risk_free").value_or(0.0),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"window", "integer", "252"},
             {"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.rolling.roll_beta_aligned", "roll_beta",
        [](const runtime_inputs& inputs) {
            return runtime_value(roll_beta(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                size_or(inputs, "window", 252U),
                optional_double(inputs, "risk_free").value_or(0.0),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"window", "integer", "252"},
             {"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.rolling.roll_down_capture", "roll_down_capture",
        [](const runtime_inputs& inputs) {
            return runtime_value(roll_down_capture(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                size_or(inputs, "window", 252U), period_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"window", "integer", "252"},
             {"period", "string", "\"daily\""}})));
    operations.push_back(make_operation(
        "metrics.rolling.roll_up_capture", "roll_up_capture",
        [](const runtime_inputs& inputs) {
            return runtime_value(roll_up_capture(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                size_or(inputs, "window", 252U), period_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"window", "integer", "252"},
             {"period", "string", "\"daily\""}})));
    operations.push_back(make_operation(
        "metrics.rolling.roll_up_down_capture", "roll_up_down_capture",
        [](const runtime_inputs& inputs) {
            return runtime_value(roll_up_down_capture(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                size_or(inputs, "window", 252U), period_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"window", "integer", "252"},
             {"period", "string", "\"daily\""}})));
    operations.push_back(make_operation(
        "metrics.rolling.rolling_regression", "rolling_regression",
        [](const runtime_inputs& inputs) {
            return runtime_value(rolling_regression(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                size_or(inputs, "rolling_window", 126U)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"rolling_window", "integer", "126"}})));
    operations.push_back(make_operation(
        "metrics.rolling.rolling_sharpe", "rolling_sharpe",
        [](const runtime_inputs& inputs) {
            return runtime_value(rolling_sharpe(
                require_frame(inputs, "returns"),
                require_size(inputs, "rolling_sharpe_window"),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"},
             {"rolling_sharpe_window", "integer"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.rolling.rolling_volatility", "rolling_volatility",
        [](const runtime_inputs& inputs) {
            return runtime_value(rolling_volatility(
                require_frame(inputs, "returns"),
                require_size(inputs, "rolling_vol_window"),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"rolling_vol_window", "integer"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));

    // -----------------------------------------------------------------
    // metrics.stats
    // -----------------------------------------------------------------
    operations.push_back(make_operation(
        "metrics.stats.bond_market_correlation", "safe_correlation",
        [](const runtime_inputs& inputs) {
            return runtime_value(safe_correlation(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.stats.capm_r_squared", "capm_r_squared",
        [](const runtime_inputs& inputs) {
            return runtime_value(capm_r_squared(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.stats.futures_market_correlation", "safe_correlation",
        [](const runtime_inputs& inputs) {
            return runtime_value(safe_correlation(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.stats.r_cubed", "r_cubed",
        [](const runtime_inputs& inputs) {
            return runtime_value(r_cubed(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.stats.relative_win_rate", "relative_win_rate",
        [](const runtime_inputs& inputs) {
            return runtime_value(relative_win_rate(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.stats.serial_correlation", "serial_correlation",
        [](const runtime_inputs& inputs) {
            const auto lag = integer_or(inputs, "lag", 1);
            if (lag < 0 ||
                lag > static_cast<std::int64_t>(
                          std::numeric_limits<std::ptrdiff_t>::max())) {
                reject_input("lag must be a non-negative integer");
            }
            return runtime_value(serial_correlation(
                require_frame(inputs, "returns"),
                static_cast<std::ptrdiff_t>(lag)));
        },
        make_input_schema({{"returns", "dataframe"}},
                          {{"lag", "integer", "1"}})));
    operations.push_back(make_operation(
        "metrics.stats.stock_market_correlation", "safe_correlation",
        [](const runtime_inputs& inputs) {
            return runtime_value(safe_correlation(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.stats.tracking_difference", "tracking_difference",
        [](const runtime_inputs& inputs) {
            return runtime_value(tracking_difference(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}})));

    // -----------------------------------------------------------------
    // metrics.timing
    // -----------------------------------------------------------------
    const auto add_timing_model =
        [&operations](const std::string& id, const std::string& kernel,
                      double (*function)(const dataframe&, const dataframe&,
                                         double, std::string_view,
                                         std::string_view)) {
            operations.push_back(make_operation(
                id, kernel,
                [function](const runtime_inputs& inputs) {
                    return runtime_value(function(
                        require_frame(inputs, "returns"),
                        require_frame(inputs, "benchmark"),
                        optional_double(inputs, "risk_free").value_or(0.0),
                        returns_column, benchmark_column));
                },
                make_input_schema(
                    {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
                    {{"risk_free", "double", "0.0"}})));
        };
    add_timing_model("metrics.timing.treynor_mazuy_timing",
                     "treynor_mazuy_timing", treynor_mazuy_timing);
    add_timing_model("metrics.timing.henriksson_merton_timing",
                     "henriksson_merton_timing", henriksson_merton_timing);
    add_timing_model("metrics.timing.market_timing_return",
                     "market_timing_return", market_timing_return);
    add_timing_model("metrics.timing.cornell_timing", "cornell_timing",
                     cornell_timing);
    operations.push_back(make_operation(
        "metrics.timing.extract_interesting_date_ranges",
        "extract_interesting_date_ranges",
        [](const runtime_inputs& inputs) {
            return runtime_value(named_returns_frame(
                extract_interesting_date_ranges(
                    require_frame(inputs, "returns"))));
        },
        make_input_schema({{"returns", "dataframe"}})));

    // -----------------------------------------------------------------
    // metrics.yearly
    // -----------------------------------------------------------------
    operations.push_back(make_operation(
        "metrics.yearly.annual_active_return", "annual_active_return",
        [](const runtime_inputs& inputs) {
            return runtime_value(annual_active_return(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.yearly.annual_active_return_by_year",
        "annual_active_return_by_year",
        [](const runtime_inputs& inputs) {
            return runtime_value(annual_active_return_by_year(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.yearly.annual_return_by_year", "annual_return_by_year",
        [](const runtime_inputs& inputs) {
            return runtime_value(annual_return_by_year(
                require_frame(inputs, "returns"),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.yearly.annual_volatility_by_year",
        "annual_volatility_by_year",
        [](const runtime_inputs& inputs) {
            return runtime_value(annual_volatility_by_year(
                require_frame(inputs, "returns"),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.yearly.information_ratio_by_year",
        "information_ratio_by_year",
        [](const runtime_inputs& inputs) {
            return runtime_value(information_ratio_by_year(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.yearly.max_drawdown_by_year", "max_drawdown_by_year",
        [](const runtime_inputs& inputs) {
            return runtime_value(max_drawdown_by_year(
                require_frame(inputs, "returns")));
        },
        make_input_schema({{"returns", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.yearly.sharpe_ratio_by_year", "sharpe_ratio_by_year",
        [](const runtime_inputs& inputs) {
            return runtime_value(sharpe_ratio_by_year(
                require_frame(inputs, "returns"),
                optional_double(inputs, "risk_free").value_or(0.0),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}},
            {{"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));

    // -----------------------------------------------------------------
    // performance.cashflows
    // -----------------------------------------------------------------
}

}  // namespace fincore::runtime_metrics_internal
