#include "operations_metrics_internal.hpp"

namespace fincore::runtime_metrics_internal {

void append_metrics_scalar_part1(std::vector<operation_spec>& operations) {
    // -----------------------------------------------------------------
    // metrics.alpha_beta
    // -----------------------------------------------------------------
    operations.push_back(make_operation(
        "metrics.alpha_beta.alpha_aligned", "alpha",
        [](const runtime_inputs& inputs) {
            return runtime_value(alpha(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                optional_double(inputs, "risk_free").value_or(0.0),
                annualization_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.alpha_beta.alpha_beta", "alpha_beta",
        [](const runtime_inputs& inputs) {
            const auto [alpha_value, beta_value] = alpha_beta(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                optional_double(inputs, "risk_free").value_or(0.0),
                annualization_input(inputs));
            return runtime_value(
                two_value_frame("alpha", alpha_value, "beta", beta_value));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.alpha_beta.alpha_beta_aligned", "alpha_beta",
        [](const runtime_inputs& inputs) {
            const auto [alpha_value, beta_value] = alpha_beta(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                optional_double(inputs, "risk_free").value_or(0.0),
                annualization_input(inputs));
            return runtime_value(
                two_value_frame("alpha", alpha_value, "beta", beta_value));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.alpha_beta.alpha_percentile_rank", "alpha_percentile_rank",
        [](const runtime_inputs& inputs) {
            const std::string peers_name = "peer_returns";
            const auto& peers = require_frame(inputs, peers_name);
            std::vector<dataframe> peer_frames;
            for (const auto& info : peers.get_columns_info<double>()) {
                const std::string name(std::get<0>(info).c_str());
                peer_frames.push_back(peer_frame(peers, name));
            }
            return runtime_value(alpha_percentile_rank(
                require_frame(inputs, "returns"),
                std::span<const dataframe>(peer_frames.data(),
                                           peer_frames.size()),
                require_frame(inputs, "benchmark"),
                optional_double(inputs, "risk_free").value_or(0.0),
                annualization_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"},
             {"peer_returns", "dataframe"},
             {"benchmark", "dataframe"}},
            {{"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.alpha_beta.annual_alpha", "annual_alpha",
        [](const runtime_inputs& inputs) {
            return runtime_value(annual_alpha(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                optional_double(inputs, "risk_free").value_or(0.0),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.alpha_beta.annual_beta", "annual_beta",
        [](const runtime_inputs& inputs) {
            return runtime_value(annual_beta(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                optional_double(inputs, "risk_free").value_or(0.0),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.alpha_beta.beta_aligned", "beta",
        [](const runtime_inputs& inputs) {
            return runtime_value(beta(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                optional_double(inputs, "risk_free").value_or(0.0)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"risk_free", "double", "0.0"}})));
    operations.push_back(make_operation(
        "metrics.alpha_beta.down_alpha_beta", "down_alpha_beta",
        [](const runtime_inputs& inputs) {
            const auto [alpha_value, beta_value] = down_alpha_beta(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                optional_double(inputs, "risk_free").value_or(0.0),
                annualization_input(inputs));
            return runtime_value(
                two_value_frame("alpha", alpha_value, "beta", beta_value));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.alpha_beta.up_alpha_beta", "up_alpha_beta",
        [](const runtime_inputs& inputs) {
            const auto [alpha_value, beta_value] = up_alpha_beta(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                optional_double(inputs, "risk_free").value_or(0.0),
                annualization_input(inputs));
            return runtime_value(
                two_value_frame("alpha", alpha_value, "beta", beta_value));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));

    // -----------------------------------------------------------------
    // metrics.consecutive
    // -----------------------------------------------------------------
    operations.push_back(make_operation(
        "metrics.consecutive.consecutive_stats", "consecutive_stats",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                statistics_frame(consecutive_stats(
                    require_frame(inputs, "returns"))));
        },
        make_input_schema({{"returns", "dataframe"}})));
    const auto add_consecutive_scalar =
        [&operations](const std::string& id, const std::string& kernel,
                      double (*function)(const dataframe&, std::string_view)) {
            operations.push_back(make_operation(
                id, kernel,
                [function](const runtime_inputs& inputs) {
                    return runtime_value(
                        function(require_frame(inputs, "returns"),
                                 returns_column));
                },
                make_input_schema({{"returns", "dataframe"}})));
        };
    add_consecutive_scalar("metrics.consecutive.max_consecutive_down_days",
                           "max_consecutive_down_days",
                           max_consecutive_down_days);
    add_consecutive_scalar("metrics.consecutive.max_consecutive_down_months",
                           "max_consecutive_down_months",
                           max_consecutive_down_months);
    add_consecutive_scalar("metrics.consecutive.max_consecutive_down_weeks",
                           "max_consecutive_down_weeks",
                           max_consecutive_down_weeks);
    add_consecutive_scalar("metrics.consecutive.max_consecutive_gain",
                           "max_consecutive_gain", max_consecutive_gain);
    add_consecutive_scalar("metrics.consecutive.max_consecutive_loss",
                           "max_consecutive_loss", max_consecutive_loss);
    add_consecutive_scalar("metrics.consecutive.max_consecutive_up_days",
                           "max_consecutive_up_days",
                           max_consecutive_up_days);
    add_consecutive_scalar("metrics.consecutive.max_consecutive_up_months",
                           "max_consecutive_up_months",
                           max_consecutive_up_months);
    add_consecutive_scalar("metrics.consecutive.max_consecutive_up_weeks",
                           "max_consecutive_up_weeks",
                           max_consecutive_up_weeks);
    add_consecutive_scalar("metrics.consecutive.max_single_day_gain",
                           "max_single_day_gain", max_single_day_gain);
    add_consecutive_scalar("metrics.consecutive.max_single_day_loss",
                           "max_single_day_loss", max_single_day_loss);

    const auto add_consecutive_date =
        [&operations](const std::string& id, const std::string& kernel,
                      std::optional<timestamp> (*function)(
                          const dataframe&, std::string_view)) {
            operations.push_back(make_operation(
                id, kernel,
                [function](const runtime_inputs& inputs) {
                    return runtime_value(optional_timestamp_frame(
                        "date",
                        function(require_frame(inputs, "returns"),
                                 returns_column)));
                },
                make_input_schema({{"returns", "dataframe"}})));
        };
    add_consecutive_date(
        "metrics.consecutive.max_consecutive_down_end_date",
        "max_consecutive_down_end_date", max_consecutive_down_end_date);
    add_consecutive_date(
        "metrics.consecutive.max_consecutive_down_start_date",
        "max_consecutive_down_start_date", max_consecutive_down_start_date);
    add_consecutive_date(
        "metrics.consecutive.max_consecutive_up_end_date",
        "max_consecutive_up_end_date", max_consecutive_up_end_date);
    add_consecutive_date(
        "metrics.consecutive.max_consecutive_up_start_date",
        "max_consecutive_up_start_date", max_consecutive_up_start_date);
    add_consecutive_date("metrics.consecutive.max_single_day_gain_date",
                         "max_single_day_gain_date",
                         max_single_day_gain_date);
    add_consecutive_date("metrics.consecutive.max_single_day_loss_date",
                         "max_single_day_loss_date", max_single_day_loss_date);

    // -----------------------------------------------------------------
    // metrics.drawdown
    // -----------------------------------------------------------------
    operations.push_back(make_operation(
        "metrics.drawdown.gen_drawdown_table", "gen_drawdown_table",
        [](const runtime_inputs& inputs) {
            return runtime_value(drawdown_table_frame(gen_drawdown_table(
                require_frame(inputs, "returns"),
                size_or(inputs, "top", 10U))));
        },
        make_input_schema({{"returns", "dataframe"}},
                          {{"top", "integer", "10"}})));
    operations.push_back(make_operation(
        "metrics.drawdown.get_all_drawdowns", "get_all_drawdowns",
        [](const runtime_inputs& inputs) {
            return runtime_value(double_series_frame(
                "drawdown", get_all_drawdowns(
                                require_frame(inputs, "returns"))));
        },
        make_input_schema({{"returns", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.drawdown.get_all_drawdowns_detailed",
        "get_all_drawdowns_detailed",
        [](const runtime_inputs& inputs) {
            return runtime_value(drawdown_periods_frame(
                get_all_drawdowns_detailed(
                    require_frame(inputs, "returns"))));
        },
        make_input_schema({{"returns", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.drawdown.get_max_drawdown", "max_drawdown_window",
        [](const runtime_inputs& inputs) {
            return runtime_value(drawdown_windows_frame(max_drawdown_window(
                require_frame(inputs, "returns"))));
        },
        make_input_schema({{"returns", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.drawdown.get_max_drawdown_period", "max_drawdown_period",
        [](const runtime_inputs& inputs) {
            const auto [start, end] = max_drawdown_period(
                require_frame(inputs, "returns"));
            return runtime_value(timestamp_pair_frame(start, end));
        },
        make_input_schema({{"returns", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.drawdown.get_top_drawdowns", "get_top_drawdowns",
        [](const runtime_inputs& inputs) {
            return runtime_value(drawdown_windows_frame(get_top_drawdowns(
                require_frame(inputs, "returns"),
                size_or(inputs, "top", 10U))));
        },
        make_input_schema({{"returns", "dataframe"}},
                          {{"top", "integer", "10"}})));

    const auto add_drawdown_scalar =
        [&operations](const std::string& id, const std::string& kernel,
                      double (*function)(const dataframe&, std::string_view)) {
            operations.push_back(make_operation(
                id, kernel,
                [function](const runtime_inputs& inputs) {
                    return runtime_value(
                        function(require_frame(inputs, "returns"),
                                 returns_column));
                },
                make_input_schema({{"returns", "dataframe"}})));
        };
    add_drawdown_scalar(
        "metrics.drawdown.max_drawdown_recovery_days",
        "max_drawdown_recovery_days", max_drawdown_recovery_days);
    add_drawdown_scalar(
        "metrics.drawdown.max_drawdown_recovery_months",
        "max_drawdown_recovery_months", max_drawdown_recovery_months);
    add_drawdown_scalar(
        "metrics.drawdown.max_drawdown_recovery_weeks",
        "max_drawdown_recovery_weeks", max_drawdown_recovery_weeks);
    add_drawdown_scalar("metrics.drawdown.second_max_drawdown",
                        "second_max_drawdown", second_max_drawdown);
    add_drawdown_scalar("metrics.drawdown.second_max_drawdown_days",
                        "second_max_drawdown_days",
                        second_max_drawdown_days);
    add_drawdown_scalar(
        "metrics.drawdown.second_max_drawdown_recovery_days",
        "second_max_drawdown_recovery_days",
        second_max_drawdown_recovery_days);
    add_drawdown_scalar("metrics.drawdown.third_max_drawdown",
                        "third_max_drawdown", third_max_drawdown);
    add_drawdown_scalar("metrics.drawdown.third_max_drawdown_days",
                        "third_max_drawdown_days", third_max_drawdown_days);
    add_drawdown_scalar(
        "metrics.drawdown.third_max_drawdown_recovery_days",
        "third_max_drawdown_recovery_days",
        third_max_drawdown_recovery_days);

    // -----------------------------------------------------------------
    // metrics.ratios
    // -----------------------------------------------------------------
    operations.push_back(make_operation(
        "metrics.ratios.cal_treynor_ratio", "cal_treynor_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(cal_treynor_ratio(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                optional_double(inputs, "risk_free").value_or(0.0),
                annualization_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.ratios.capture", "capture",
        [](const runtime_inputs& inputs) {
            return runtime_value(capture(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                annualization_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.ratios.common_sense_ratio", "common_sense_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(common_sense_ratio(
                require_frame(inputs, "returns")));
        },
        make_input_schema({{"returns", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.ratios.down_capture", "down_capture",
        [](const runtime_inputs& inputs) {
            return runtime_value(down_capture(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                annualization_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.ratios.down_capture_return", "down_capture_return",
        [](const runtime_inputs& inputs) {
            return runtime_value(down_capture_return(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                annualization_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.ratios.excess_sharpe", "excess_sharpe",
        [](const runtime_inputs& inputs) {
            return runtime_value(excess_sharpe(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.ratios.kappa_three_ratio", "kappa_three_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(kappa_three_ratio(
                require_frame(inputs, "returns"),
                optional_double(inputs, "mar").value_or(0.0)));
        },
        make_input_schema({{"returns", "dataframe"}},
                          {{"mar", "double", "0.0"}})));
    operations.push_back(make_operation(
        "metrics.ratios.stability_of_timeseries",
        "stability_of_timeseries",
        [](const runtime_inputs& inputs) {
            return runtime_value(stability_of_timeseries(
                require_frame(inputs, "returns")));
        },
        make_input_schema({{"returns", "dataframe"}})));
    operations.push_back(make_operation(
        "metrics.ratios.treynor_ratio", "cal_treynor_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(cal_treynor_ratio(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                optional_double(inputs, "risk_free").value_or(0.0),
                annualization_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.ratios.up_capture", "up_capture",
        [](const runtime_inputs& inputs) {
            return runtime_value(up_capture(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                annualization_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.ratios.up_capture_return", "up_capture_return",
        [](const runtime_inputs& inputs) {
            return runtime_value(up_capture_return(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                annualization_input(inputs)));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}},
            {{"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));

    // -----------------------------------------------------------------
    // metrics.returns
    // -----------------------------------------------------------------
    operations.push_back(make_operation(
        "metrics.returns.aggregate_returns", "aggregate_returns",
        [](const runtime_inputs& inputs) {
            return runtime_value(aggregate_returns(
                require_frame(inputs, "returns"),
                aggregation_period_input(inputs)));
        },
        make_input_schema({{"returns", "dataframe"}},
                          {{"convert_to", "string", "\"monthly\""}})));
    operations.push_back(make_operation(
        "metrics.returns.normalize", "normalize",
        [](const runtime_inputs& inputs) {
            return runtime_value(normalize(
                require_frame(inputs, "returns"),
                optional_double(inputs, "starting_value").value_or(1.0)));
        },
        make_input_schema({{"returns", "dataframe"}},
                          {{"starting_value", "double", "1.0"}})));
    operations.push_back(make_operation(
        "metrics.returns.simple_returns", "simple_returns",
        [](const runtime_inputs& inputs) {
            return runtime_value(simple_returns(
                require_frame(inputs, "prices"),
                string_or(inputs, "price_column", "price")));
        },
        make_input_schema({{"prices", "dataframe"}},
                          {{"price_column", "string", "\"price\""}})));

    // -----------------------------------------------------------------
    // metrics.risk
    // -----------------------------------------------------------------
    operations.push_back(make_operation(
        "metrics.risk.value_at_risk", "historical_value_at_risk",
        [](const runtime_inputs& inputs) {
            return runtime_value(historical_value_at_risk(
                require_frame(inputs, "returns"),
                optional_double(inputs, "cutoff").value_or(0.05)));
        },
        make_input_schema({{"returns", "dataframe"}},
                          {{"cutoff", "double", "0.05"}})));
    operations.push_back(make_operation(
        "metrics.risk.var_excess_return", "var_excess_return",
        [](const runtime_inputs& inputs) {
            return runtime_value(var_excess_return(
                require_frame(inputs, "returns"),
                optional_double(inputs, "cutoff").value_or(0.05),
                optional_double(inputs, "risk_free").value_or(0.0),
                period_input(inputs),
                optional_double(inputs, "annualization")));
        },
        make_input_schema(
            {{"returns", "dataframe"}},
            {{"cutoff", "double", "0.05"},
             {"risk_free", "double", "0.0"},
             {"period", "string", "\"daily\""},
             {"annualization", "double", "null"}})));
    operations.push_back(make_operation(
        "metrics.risk.beta_fragility_heuristic_aligned",
        "beta_fragility_heuristic",
        [](const runtime_inputs& inputs) {
            return runtime_value(beta_fragility_heuristic(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark")));
        },
        make_input_schema(
            {{"returns", "dataframe"}, {"benchmark", "dataframe"}})));

    // -----------------------------------------------------------------
    // metrics.rolling
}

void append_metrics_trailing_operations(std::vector<operation_spec>& operations) {
    operations.push_back(make_operation(
        "metrics.drawdown.get_max_drawdown_underwater",
        "max_drawdown_underwater",
        [](const runtime_inputs& inputs) -> runtime_value {
            const auto window = max_drawdown_underwater(
                require_frame(inputs, "underwater"));
            if (!window.has_value()) {
                return runtime_value{};
            }
            dataframe frame;
            frame.load_index(std::vector<timestamp>{window->peak});
            frame.load_column<std::int64_t>(
                "peak", std::vector<std::int64_t>{window->peak},
                hmdf::nan_policy::dont_pad_with_nans);
            frame.load_column<std::int64_t>(
                "valley", std::vector<std::int64_t>{window->valley},
                hmdf::nan_policy::dont_pad_with_nans);
            frame.load_column<std::int64_t>(
                "recovery",
                std::vector<std::int64_t>{window->recovery.value_or(0)},
                hmdf::nan_policy::dont_pad_with_nans);
            frame.load_column<bool>(
                "recovered",
                std::vector<bool>{window->recovery.has_value()},
                hmdf::nan_policy::dont_pad_with_nans);
            return runtime_value(std::move(frame));
        },
        make_input_schema({{"underwater", "dataframe"}})));

}

}  // namespace fincore::runtime_metrics_internal

namespace fincore {

std::vector<operation_spec> metrics_performance_operations() {
    std::vector<operation_spec> operations;
    operations.reserve(98U);
    runtime_metrics_internal::append_metrics_scalar_part1(operations);
    runtime_metrics_internal::append_metrics_rolling_and_yearly(operations);
    runtime_metrics_internal::append_performance_operations(operations);
    runtime_metrics_internal::append_metrics_trailing_operations(operations);
    return operations;
}

}  // namespace fincore
