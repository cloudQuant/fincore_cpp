#include "operations_factor_internal.hpp"

namespace fincore::runtime_factor_internal {
namespace {

runtime_value benjamini_hochberg_op(const runtime_inputs& inputs) {
    return runtime_value(fdr_frame(benjamini_hochberg(
        parse_double_list(inputs, "p_values", {}),
        optional_number(inputs, "alpha").value_or(0.05))));
}

runtime_value factor_model_inference_op(const runtime_inputs& inputs) {
    const auto data = parse_prepared(inputs, "factor_data", {});
    const auto model = analyze_factor(data, read_analysis_config(inputs));
    return runtime_value(ic_inference_frame(factor_model_inference(
        model, optional_number(inputs, "alpha").value_or(0.05))));
}

runtime_value fama_macbeth_op(const runtime_inputs& inputs) {
    const auto covariance = optional_string(inputs, "covariance", "iid");
    fama_macbeth_covariance mode = fama_macbeth_covariance::iid;
    if (covariance == "newey_west") {
        mode = fama_macbeth_covariance::newey_west;
    } else if (covariance != "iid") {
        throw input_error{"covariance must be 'iid' or 'newey_west'"};
    }
    return runtime_value(fama_macbeth_frame(fama_macbeth(
        require_frame(inputs, "returns"), require_frame(inputs, "exposures"),
        mode, optional_size(inputs, "newey_west_lags", 1U))));
}

runtime_value ic_confidence_interval_op(const runtime_inputs& inputs) {
    return runtime_value(ic_interval_frame(ic_confidence_interval(
        parse_double_list(inputs, "ic_series", {}),
        optional_number(inputs, "z").value_or(1.96))));
}

runtime_value ic_mean_op(const runtime_inputs& inputs) {
    return runtime_value(
        ic_mean(parse_double_list(inputs, "ic_series", {})));
}

runtime_value ic_t_stat_op(const runtime_inputs& inputs) {
    return runtime_value(
        ic_t_stat(parse_double_list(inputs, "ic_series", {})));
}

runtime_value information_coefficient_inference_op(
    const runtime_inputs& inputs) {
    return runtime_value(ic_inference_frame(information_coefficient_inference(
        parse_ic_table(inputs, "information_coefficient"),
        optional_number(inputs, "alpha").value_or(0.05))));
}

// Factor performance --------------------------------------------------------

runtime_value factor_information_coefficient_op(
    const runtime_inputs& inputs) {
    return runtime_value(ic_table_frame(factor_information_coefficient(
        parse_prepared(inputs, "factor_data", {}),
        optional_bool(inputs, "group_adjust", false),
        optional_bool(inputs, "by_group", false))));
}

runtime_value mean_information_coefficient_op(
    const runtime_inputs& inputs) {
    return runtime_value(ic_summary_frame(mean_information_coefficient(
        parse_prepared(inputs, "factor_data", {}),
        optional_bool(inputs, "group_adjust", false),
        optional_bool(inputs, "by_group", false))));
}

runtime_value factor_weights_op(const runtime_inputs& inputs) {
    return runtime_value(weights_frame(factor_weights(
        parse_prepared(inputs, "factor_data", {}),
        optional_bool(inputs, "demeaned", true),
        optional_bool(inputs, "group_adjust", false),
        optional_bool(inputs, "equal_weight", false))));
}

runtime_value factor_returns_op(const runtime_inputs& inputs) {
    const auto result = factor_returns(
        parse_prepared(inputs, "factor_data", {}),
        optional_bool(inputs, "demeaned", true),
        optional_bool(inputs, "group_adjust", false),
        optional_bool(inputs, "equal_weight", false));
    auto frame = make_frame(result.dates);
    for (std::size_t label = 0U; label < result.labels.size(); ++label) {
        std::vector<double> values;
        values.reserve(result.dates.size());
        for (std::size_t date = 0U; date < result.dates.size(); ++date) {
            values.push_back(
                result.values[date * result.labels.size() + label]);
        }
        add_double_column(frame, result.labels[label], std::move(values));
    }
    return runtime_value(std::move(frame));
}

runtime_value factor_alpha_beta_op(const runtime_inputs& inputs) {
    return runtime_value(alpha_beta_frame(factor_alpha_beta(
        parse_prepared(inputs, "factor_data", {}),
        optional_bool(inputs, "demeaned", true),
        optional_bool(inputs, "group_adjust", false),
        optional_bool(inputs, "equal_weight", false))));
}

runtime_value quantile_turnover_op(const runtime_inputs& inputs) {
    return runtime_value(series_frame(quantile_turnover(
        parse_prepared(inputs, "factor_data", {}),
        require_int(inputs, "quantile"),
        optional_int(inputs, "period", 1))));
}

runtime_value factor_rank_autocorrelation_op(
    const runtime_inputs& inputs) {
    return runtime_value(series_frame(factor_rank_autocorrelation(
        parse_prepared(inputs, "factor_data", {}),
        optional_int(inputs, "period", 1))));
}

runtime_value cumulative_returns_op(const runtime_inputs& inputs) {
    const std::string returns_name = "returns";
    const auto& frame = require_frame(inputs, returns_name);
    auto result = make_frame(std::vector<timestamp>(frame.get_index().begin(),
                                                    frame.get_index().end()));
    std::size_t columns = 0U;
    for (const auto& info : frame.get_columns_info<double>()) {
        const std::string column{std::get<0>(info).c_str()};
        const auto compounded = cumulative_returns(frame, 1.0, column);
        add_double_column(result, column,
                          double_values(compounded,
                                        std::string{returns_column}));
        ++columns;
    }
    if (columns == 0U) {
        throw input_error{"cumulative_returns requires a double column"};
    }
    return runtime_value(std::move(result));
}

runtime_value mean_return_by_quantile_op(const runtime_inputs& inputs) {
    const auto data = parse_prepared(inputs, "factor_data", {});
    if (optional_bool(inputs, "by_date", false)) {
        return runtime_value(quantile_date_frame(
            mean_return_by_quantile_by_date(
                data, optional_bool(inputs, "demeaned", true),
                optional_bool(inputs, "group_adjust", false),
                optional_bool(inputs, "by_group", false))));
    }
    return runtime_value(quantile_return_frame(mean_return_by_quantile(
        data, false, optional_bool(inputs, "by_group", false),
        optional_bool(inputs, "demeaned", true),
        optional_bool(inputs, "group_adjust", false))));
}

runtime_value mean_returns_spread_op(const runtime_inputs& inputs) {
    auto table = parse_quantile_table(inputs, "mean_returns");
    apply_standard_errors(inputs, table);
    return runtime_value(quantile_spread_frame(mean_return_spread(
        table, require_int(inputs, "upper_quant"),
        require_int(inputs, "lower_quant"))));
}

runtime_value common_start_returns_op(const runtime_inputs& inputs) {
    const auto factor = parse_factor_series(inputs, "factor");
    const auto* demean_frame = optional_frame(inputs, "demean_by");
    std::optional<factor_series> demean_by;
    if (demean_frame != nullptr) {
        demean_by = factor_series{};
        demean_by->dates = frame_dates(*demean_frame);
        const std::string asset_name = "asset";
        const auto& assets = require_string_column(*demean_frame, asset_name);
        const std::string value_column =
            demean_frame->has_column("value") ? "value" : "factor";
        demean_by->values = double_values(*demean_frame, value_column);
        demean_by->assets.assign(assets.begin(), assets.end());
    }
    return runtime_value(event_window_frame(common_start_returns(
        factor, require_frame(inputs, "returns"),
        require_int(inputs, "before"), require_int(inputs, "after"),
        optional_bool(inputs, "cumulative", false),
        optional_bool(inputs, "mean_by_date", false),
        demean_by.has_value() ? &*demean_by : nullptr)));
}

runtime_value average_cumulative_return_by_quantile_op(
    const runtime_inputs& inputs) {
    return runtime_value(quantile_event_frame(
        average_cumulative_return_by_quantile(
            parse_prepared(inputs, "factor_data", {}),
            require_frame(inputs, "returns"),
            optional_int(inputs, "periods_before", 10),
            optional_int(inputs, "periods_after", 15),
            optional_bool(inputs, "demeaned", true))));
}

// Factor PIT ----------------------------------------------------------------


}  // namespace

void append_factor_research_ops(std::vector<operation_spec>& operations) {
    const auto add = [&operations](const std::string& operation_id,
                                   const std::string& capability_id,
                                   const std::string& kernel_symbol,
                                   const std::string& output_projection,
                                   const std::string& schema,
                                   std::function<runtime_value(
                                       const runtime_inputs&)>
                                       callable) {
        push_factor_op(operations, operation_id, capability_id, kernel_symbol,
                       output_projection, schema, std::move(callable));
    };
    add("factor_analysis.inference.benjamini_hochberg",
        "fincore.factor_analysis.inference.benjamini_hochberg",
        "fincore::benjamini_hochberg", "dataframe",
        input_schema({{"p_values", "dataframe[double-list]"}},
                     {{"alpha", "double"}}),
        benjamini_hochberg_op);
    add("factor_analysis.inference.factor_model_inference",
        "fincore.factor_analysis.inference.factor_model_inference",
        "fincore::factor_model_inference", "dataframe",
        input_schema({{"factor_data", "dataframe"}},
                     {{"long_short", "boolean"},
                      {"group_neutral", "boolean"},
                      {"equal_weight", "boolean"},
                      {"by_group", "boolean"},
                      {"periods", "dataframe[string-list]"},
                      {"turnover_periods", "dataframe[int-list]"},
                      {"time_aggregation", "dataframe[string-list]"},
                      {"include_portfolio_inputs", "boolean"},
                      {"portfolio_benchmark_period", "string"},
                      {"forward_labels", "dataframe[string-list]"},
                      {"alpha", "double"}}),
        factor_model_inference_op);
    add("factor_analysis.inference.fama_macbeth",
        "fincore.factor_analysis.inference.fama_macbeth",
        "fincore::fama_macbeth", "dataframe",
        input_schema({{"returns", "dataframe"},
                      {"exposures", "dataframe"}},
                     {{"covariance", "string"},
                      {"newey_west_lags", "integer"}}),
        fama_macbeth_op);
    add("factor_analysis.inference.ic_confidence_interval",
        "fincore.factor_analysis.inference.ic_confidence_interval",
        "fincore::ic_confidence_interval", "dataframe[1 x 2]",
        input_schema({{"ic_series", "dataframe[double-list]"}},
                     {{"z", "double"}}),
        ic_confidence_interval_op);
    add("factor_analysis.inference.ic_mean",
        "fincore.factor_analysis.inference.ic_mean",
        "fincore::ic_mean", "double",
        input_schema({{"ic_series", "dataframe[double-list]"}}),
        ic_mean_op);
    add("factor_analysis.inference.ic_t_stat",
        "fincore.factor_analysis.inference.ic_t_stat",
        "fincore::ic_t_stat", "double",
        input_schema({{"ic_series", "dataframe[double-list]"}}),
        ic_t_stat_op);
    add("factor_analysis.inference.information_coefficient_inference",
        "fincore.factor_analysis.inference.information_coefficient_inference",
        "fincore::information_coefficient_inference", "dataframe",
        input_schema({{"information_coefficient", "dataframe"}},
                     {{"alpha", "double"}}),
        information_coefficient_inference_op);
    add("factor_analysis.performance.average_cumulative_return_by_quantile",
        "fincore.factor_analysis.performance.average_cumulative_return_by_quantile",
        "fincore::average_cumulative_return_by_quantile", "dataframe",
        input_schema({{"factor_data", "dataframe"},
                      {"returns", "dataframe"}},
                     {{"periods_before", "integer"},
                      {"periods_after", "integer"},
                      {"demeaned", "boolean"}}),
        average_cumulative_return_by_quantile_op);
    add("factor_analysis.performance.common_start_returns",
        "fincore.factor_analysis.performance.common_start_returns",
        "fincore::common_start_returns", "dataframe",
        input_schema({{"factor", "dataframe"},
                      {"returns", "dataframe"},
                      {"before", "integer"},
                      {"after", "integer"}},
                     {{"cumulative", "boolean"},
                      {"mean_by_date", "boolean"},
                      {"demean_by", "dataframe"}}),
        common_start_returns_op);
    add("factor_analysis.performance.compute_mean_returns_spread",
        "fincore.factor_analysis.performance.compute_mean_returns_spread",
        "fincore::mean_return_spread", "dataframe",
        input_schema({{"mean_returns", "dataframe"},
                      {"upper_quant", "integer"},
                      {"lower_quant", "integer"}},
                     {{"std_err", "dataframe"}}),
        mean_returns_spread_op);
    add("factor_analysis.performance.cumulative_returns",
        "fincore.factor_analysis.performance.cumulative_returns",
        "fincore::cumulative_returns", "dataframe",
        input_schema({{"returns", "dataframe"}}),
        cumulative_returns_op);
    add("factor_analysis.performance.factor_alpha_beta",
        "fincore.factor_analysis.performance.factor_alpha_beta",
        "fincore::factor_alpha_beta", "dataframe",
        input_schema({{"factor_data", "dataframe"}},
                     {{"demeaned", "boolean"},
                      {"group_adjust", "boolean"},
                      {"equal_weight", "boolean"}}),
        factor_alpha_beta_op);
    add("factor_analysis.performance.factor_information_coefficient",
        "fincore.factor_analysis.performance.factor_information_coefficient",
        "fincore::factor_information_coefficient", "dataframe",
        input_schema({{"factor_data", "dataframe"}},
                     {{"group_adjust", "boolean"},
                      {"by_group", "boolean"}}),
        factor_information_coefficient_op);
    add("factor_analysis.performance.factor_rank_autocorrelation",
        "fincore.factor_analysis.performance.factor_rank_autocorrelation",
        "fincore::factor_rank_autocorrelation", "dataframe",
        input_schema({{"factor_data", "dataframe"}},
                     {{"period", "integer"}}),
        factor_rank_autocorrelation_op);
    add("factor_analysis.performance.factor_returns",
        "fincore.factor_analysis.performance.factor_returns",
        "fincore::factor_returns", "dataframe",
        input_schema({{"factor_data", "dataframe"}},
                     {{"demeaned", "boolean"},
                      {"group_adjust", "boolean"},
                      {"equal_weight", "boolean"}}),
        factor_returns_op);
    add("factor_analysis.performance.factor_weights",
        "fincore.factor_analysis.performance.factor_weights",
        "fincore::factor_weights", "dataframe",
        input_schema({{"factor_data", "dataframe"}},
                     {{"demeaned", "boolean"},
                      {"group_adjust", "boolean"},
                      {"equal_weight", "boolean"}}),
        factor_weights_op);
    add("factor_analysis.performance.mean_information_coefficient",
        "fincore.factor_analysis.performance.mean_information_coefficient",
        "fincore::mean_information_coefficient", "dataframe",
        input_schema({{"factor_data", "dataframe"}},
                     {{"group_adjust", "boolean"},
                      {"by_group", "boolean"}}),
        mean_information_coefficient_op);
    add("factor_analysis.performance.mean_return_by_quantile",
        "fincore.factor_analysis.performance.mean_return_by_quantile",
        "fincore::mean_return_by_quantile", "dataframe",
        input_schema({{"factor_data", "dataframe"}},
                     {{"by_date", "boolean"},
                      {"by_group", "boolean"},
                      {"demeaned", "boolean"},
                      {"group_adjust", "boolean"}}),
        mean_return_by_quantile_op);
    add("factor_analysis.performance.quantile_turnover",
        "fincore.factor_analysis.performance.quantile_turnover",
        "fincore::quantile_turnover", "dataframe",
        input_schema({{"factor_data", "dataframe"},
                      {"quantile", "integer"}},
                     {{"period", "integer"}}),
        quantile_turnover_op);
}

}  // namespace fincore::runtime_factor_internal
