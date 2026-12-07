#include "operations_factor_internal.hpp"

namespace fincore::runtime_factor_internal {
namespace {

runtime_value add_calendar_timedelta_op(const runtime_inputs& inputs) {
    const auto delta = parse_timedelta(inputs, "timedelta");
    const auto calendar = calendar_from_inputs(inputs);
    const auto* value = optional_value(inputs, "input");
    if (value == nullptr) {
        throw input_error{"missing runtime input: input"};
    }
    if (const auto* scalar = std::get_if<std::int64_t>(&value->data)) {
        return runtime_value(
            add_custom_calendar_timedelta(*scalar, delta, calendar));
    }
    const auto values = parse_timestamp_list(inputs, "input", true);
    return runtime_value(
        timestamp_list_frame(add_custom_calendar_timedelta(values, delta,
                                                           calendar),
                             "date"));
}

runtime_value diff_calendar_timedeltas_op(const runtime_inputs& inputs) {
    return runtime_value(diff_custom_calendar_timedeltas(
        require_integer(inputs, "start"), require_integer(inputs, "end"),
        calendar_from_inputs(inputs)));
}

runtime_value infer_trading_calendar_op(const runtime_inputs& inputs) {
    return runtime_value(calendar_frame(infer_trading_calendar(
        parse_timestamp_list(inputs, "factor_idx", true),
        parse_timestamp_list(inputs, "prices_idx", true))));
}

runtime_value timedelta_to_string_op(const runtime_inputs& inputs) {
    return runtime_value(timedelta_to_string(
        parse_timedelta(inputs, "timedelta")));
}

runtime_value timedelta_strings_to_integers_op(
    const runtime_inputs& inputs) {
    return runtime_value(int_list_frame(timedelta_strings_to_integers(
        parse_string_list(inputs, "sequence", true))));
}

runtime_value get_forward_returns_columns_op(
    const runtime_inputs& inputs) {
    const auto columns = get_forward_returns_columns(
        parse_string_list(inputs, "columns", true),
        optional_bool(inputs, "require_exact_day_multiple", false));
    return runtime_value(string_list_frame(columns, "column"));
}

runtime_value backshift_returns_series_op(const runtime_inputs& inputs) {
    const auto series = parse_factor_series(inputs, "series");
    auto levels = parse_timestamp_list(inputs, "date_levels", false);
    if (levels.empty()) {
        levels = series.dates;
        std::sort(levels.begin(), levels.end());
        levels.erase(std::unique(levels.begin(), levels.end()),
                     levels.end());
    }
    return runtime_value(factor_series_frame(backshift_returns_series(
        series, levels, require_int(inputs, "N"))));
}

// Factor costs --------------------------------------------------------------

runtime_value estimate_factor_capacity_op(
    const runtime_inputs& inputs) {
    const auto result = estimate_factor_capacity(
        parse_weight_rows(inputs, "weights"),
        require_frame(inputs, "dollar_volume"),
        require_number(inputs, "max_participation"));
    auto document = make_document("factor_analysis", "Factor Capacity");
    auto& summary = add_section(document, "capacity", "Capacity");
    add_number_metric(summary, "maximum_portfolio_value",
                      "Maximum portfolio value", "currency",
                      result.maximum_portfolio_value);
    add_number_metric(summary, "max_participation", "Maximum participation",
                      "ratio", result.max_participation);
    add_text_metric(summary, "binding_asset", "Binding asset",
                    result.binding_asset);
    add_text_metric(summary, "binding_date", "Binding date",
                    std::to_string(result.binding_date));
    auto by_date = make_frame(ordinal_index(result.dates.size()));
    add_int64_column(by_date, "date", result.dates);
    add_double_column(by_date, "maximum_portfolio_value",
                      result.maximum_portfolio_value_by_date);
    add_table(summary, "capacity_by_date", "Capacity by Date", by_date);
    auto trade_weights =
        make_frame(ordinal_index(result.dates.size() * result.assets.size()));
    std::vector<std::int64_t> dates;
    std::vector<std::string> assets;
    std::vector<double> weights;
    for (std::size_t date = 0U; date < result.dates.size(); ++date) {
        for (std::size_t asset = 0U; asset < result.assets.size(); ++asset) {
            dates.push_back(result.dates[date]);
            assets.push_back(result.assets[asset]);
            weights.push_back(
                result.trade_weights[date * result.assets.size() + asset]);
        }
    }
    add_int64_column(trade_weights, "date", std::move(dates));
    add_string_column(trade_weights, "asset", std::move(assets));
    add_double_column(trade_weights, "weight", std::move(weights));
    add_table(summary, "trade_weights", "Trade Weights", trade_weights);
    return runtime_value(std::move(document));
}

runtime_value apply_factor_costs_op(const runtime_inputs& inputs) {
    factor_cost_model model;
    model.half_spread_bps =
        optional_number(inputs, "half_spread_bps").value_or(0.0);
    model.impact_coefficient =
        optional_number(inputs, "impact_coefficient").value_or(0.0);
    model.max_participation =
        optional_number(inputs, "max_participation").value_or(1.0);
    model.impact_exponent =
        optional_number(inputs, "impact_exponent").value_or(0.5);
    const auto gross_returns = parse_double_list(inputs, "gross_returns");
    const auto result = apply_factor_costs(
        gross_returns, parse_weight_rows(inputs, "weights"),
        require_frame(inputs, "dollar_volume"),
        require_number(inputs, "portfolio_value"), model,
        optional_frame(inputs, "borrow_rates"),
        optional_frame(inputs, "borrow_available"));
    auto document = make_document("factor_analysis", "Factor Costs");
    auto& summary = add_section(document, "costs", "Costs");
    add_number_metric(summary, "portfolio_value", "Portfolio value",
                      "currency", result.portfolio_value);
    add_number_metric(summary, "half_spread_bps", "Half spread", "bps",
                      result.model.half_spread_bps);
    add_number_metric(summary, "impact_coefficient", "Impact coefficient",
                      "ratio", result.model.impact_coefficient);
    add_number_metric(summary, "max_participation", "Maximum participation",
                      "ratio", result.model.max_participation);
    add_number_metric(summary, "impact_exponent", "Impact exponent", "ratio",
                      result.model.impact_exponent);
    auto daily = make_frame(ordinal_index(result.dates.size()));
    add_int64_column(daily, "date", result.dates);
    add_double_column(daily, "gross_returns", result.gross_returns);
    add_double_column(daily, "net_returns", result.net_returns);
    add_double_column(daily, "turnover", result.turnover);
    add_double_column(daily, "spread_cost", result.spread_cost);
    add_double_column(daily, "impact_cost", result.impact_cost);
    add_double_column(daily, "borrow_cost", result.borrow_cost);
    add_double_column(daily, "total_cost", result.total_cost);
    add_table(summary, "daily_costs", "Daily Costs", daily);
    return runtime_value(std::move(document));
}

// Factor data ---------------------------------------------------------------

runtime_value compute_forward_returns_op(const runtime_inputs& inputs) {
    return runtime_value(forward_table_frame(compute_forward_returns(
        parse_factor_series(inputs, "factor"),
        require_frame(inputs, "prices"),
        parse_int_list(inputs, "periods", {1, 5, 10}),
        optional_number(inputs, "filter_zscore"),
        optional_bool(inputs, "cumulative_returns", true))));
}

runtime_value prepare_factor_data_op(const runtime_inputs& inputs) {
    return runtime_value(prepared_frame(prepare_factor_data(
        parse_factor_series(inputs, "factor"),
        require_frame(inputs, "prices"), read_prepare_config(inputs))));
}

runtime_value prepare_factor_data_by_horizon_op(
    const runtime_inputs& inputs) {
    const auto result = prepare_factor_data_by_horizon(
        parse_factor_series(inputs, "factor"),
        require_frame(inputs, "prices"), read_prepare_config(inputs));
    std::vector<timestamp> dates;
    std::vector<std::string> assets;
    std::vector<std::string> horizons;
    std::vector<int> quantiles;
    std::vector<std::string> groups;
    std::vector<double> factors;
    std::vector<std::vector<double>> forwards;
    bool has_groups = false;
    std::vector<std::string> labels;
    if (!result.by_horizon.empty()) {
        labels = result.by_horizon.front().second.forward_labels;
    }
    forwards.resize(labels.size());
    for (const auto& [horizon, data] : result.by_horizon) {
        for (const auto& row : data.rows) {
            dates.push_back(row.date);
            assets.push_back(row.asset);
            horizons.push_back(horizon);
            quantiles.push_back(row.quantile);
            groups.push_back(row.group);
            factors.push_back(row.factor);
            has_groups = has_groups || row.has_group;
            for (std::size_t label = 0U; label < labels.size(); ++label) {
                forwards[label].push_back(
                    label < row.forward_returns.size()
                        ? row.forward_returns[label]
                        : std::numeric_limits<double>::quiet_NaN());
            }
        }
    }
    auto frame = make_frame(ordinal_index(dates.size()));
    add_string_column(frame, "horizon", std::move(horizons));
    add_int64_column(frame, "date", std::move(dates));
    add_string_column(frame, "asset", std::move(assets));
    add_int_column(frame, "quantile", std::move(quantiles));
    if (has_groups) {
        add_string_column(frame, "group", std::move(groups));
    }
    add_double_column(frame, "factor", std::move(factors));
    for (std::size_t label = 0U; label < labels.size(); ++label) {
        add_double_column(frame, labels[label], std::move(forwards[label]));
    }
    return runtime_value(std::move(frame));
}

runtime_value prepare_factor_data_from_forward_returns_op(
    const runtime_inputs& inputs) {
    return runtime_value(prepared_frame(
        prepare_factor_data_from_forward_returns(
            parse_factor_series(inputs, "factor"),
            parse_forward_table(inputs, "forward_returns"),
            read_prepare_config(inputs))));
}

runtime_value prepare_pit_factor_data_op(const runtime_inputs& inputs) {
    return runtime_value(prepared_frame(prepare_pit_factor_data(
        parse_pit_observations(inputs, "observations"),
        require_frame(inputs, "prices"),
        parse_timestamp_list(inputs, "evaluation_dates", true),
        read_prepare_config(inputs))));
}

runtime_value quantize_factor_op(const runtime_inputs& inputs) {
    const auto series = parse_factor_series(inputs, "factor_data");
    factor_grouping grouping;
    const std::string factor_data_name = "factor_data";
    const auto& frame = require_frame(inputs, factor_data_name);
    if (frame.has_column("group")) {
        const std::string asset_name = "asset";
        const std::string group_name = "group";
        const auto& assets = require_string_column(frame, asset_name);
        const auto& groups = require_string_column(frame, group_name);
        for (std::size_t row = 0U; row < assets.size(); ++row) {
            if (!groups[row].empty()) {
                grouping.group_by_asset.emplace(assets[row], groups[row]);
            }
        }
    }
    const auto values =
        quantize_factor(series, read_quantization_config(inputs), grouping);
    auto result = make_frame(ordinal_index(values.size()));
    add_int64_column(result, "date",
                     std::vector<std::int64_t>(series.dates.begin(),
                                               series.dates.end()));
    add_string_column(result, "asset", series.assets);
    std::vector<int> quantiles;
    std::vector<bool> present;
    for (const auto& value : values) {
        quantiles.push_back(value.value_or(0));
        present.push_back(value.has_value());
    }
    add_int_column(result, "quantile", std::move(quantiles));
    add_bool_column(result, "has_quantile", std::move(present));
    return runtime_value(std::move(result));
}

// Factor inference ----------------------------------------------------------


runtime_value materialize_pit_factor_op(const runtime_inputs& inputs) {
    return runtime_value(factor_series_frame(materialize_pit_factor(
        parse_pit_observations(inputs, "observations"),
        parse_timestamp_list(inputs, "evaluation_dates", true))));
}

runtime_value validate_pit_alignment_op(const runtime_inputs& inputs) {
    validate_pit_alignment(parse_pit_points(inputs, "points"));
    return runtime_value(true);
}

// Factor portfolio ----------------------------------------------------------


runtime_value data_snapshot_from_frame_op(const runtime_inputs& inputs) {
    const auto snapshot = data_snapshot::from_frame(
        require_frame(inputs, "frame"), require_string(inputs, "provider"),
        require_string(inputs, "requested_start"),
        require_string(inputs, "requested_end"), require_string(inputs, "as_of"),
        optional_string(inputs, "timezone", "UTC"),
        optional_string(inputs, "price_adjustment", "raw"));
    return runtime_value(snapshot.to_manifest());
}

// ---------------------------------------------------------------------------
// Schema/provenance helpers.
// ---------------------------------------------------------------------------


}  // namespace

void append_factor_prep_ops(std::vector<operation_spec>& operations) {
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
    add("factor_analysis.calendar.add_custom_calendar_timedelta",
        "fincore.factor_analysis.calendar.add_custom_calendar_timedelta",
        "fincore::add_custom_calendar_timedelta", "dataframe|integer",
        input_schema({{"input", "dataframe|integer"},
                      {"timedelta", "integer|string"}},
                     {{"factor_dates", "dataframe[timestamp-list]"},
                      {"price_dates", "dataframe[timestamp-list]"}}),
        add_calendar_timedelta_op);
    add("factor_analysis.calendar.backshift_returns_series",
        "fincore.factor_analysis.calendar.backshift_returns_series",
        "fincore::backshift_returns_series", "dataframe",
        input_schema({{"series", "dataframe"}, {"N", "integer"}},
                     {{"date_levels", "dataframe[timestamp-list]"}}),
        backshift_returns_series_op);
    add("factor_analysis.calendar.diff_custom_calendar_timedeltas",
        "fincore.factor_analysis.calendar.diff_custom_calendar_timedeltas",
        "fincore::diff_custom_calendar_timedeltas", "integer",
        input_schema({{"start", "integer"}, {"end", "integer"}},
                     {{"factor_dates", "dataframe[timestamp-list]"},
                      {"price_dates", "dataframe[timestamp-list]"}}),
        diff_calendar_timedeltas_op);
    add("factor_analysis.calendar.get_forward_returns_columns",
        "fincore.factor_analysis.calendar.get_forward_returns_columns",
        "fincore::get_forward_returns_columns", "dataframe",
        input_schema({{"columns", "dataframe[string-list]"}},
                     {{"require_exact_day_multiple", "boolean"}}),
        get_forward_returns_columns_op);
    add("factor_analysis.calendar.infer_trading_calendar",
        "fincore.factor_analysis.calendar.infer_trading_calendar",
        "fincore::infer_trading_calendar", "dataframe",
        input_schema({{"factor_idx", "dataframe[timestamp-list]"},
                      {"prices_idx", "dataframe[timestamp-list]"}}),
        infer_trading_calendar_op);
    add("factor_analysis.calendar.timedelta_strings_to_integers",
        "fincore.factor_analysis.calendar.timedelta_strings_to_integers",
        "fincore::timedelta_strings_to_integers", "dataframe",
        input_schema({{"sequence", "dataframe[string-list]"}}),
        timedelta_strings_to_integers_op);
    add("factor_analysis.calendar.timedelta_to_string",
        "fincore.factor_analysis.calendar.timedelta_to_string",
        "fincore::timedelta_to_string", "string",
        input_schema({{"timedelta", "integer|string"}}),
        timedelta_to_string_op);
    add("factor_analysis.costs.apply_factor_costs",
        "fincore.factor_analysis.costs.apply_factor_costs",
        "fincore::apply_factor_costs", "report_document",
        input_schema({{"gross_returns", "dataframe[double-list]"},
                      {"weights", "dataframe"},
                      {"dollar_volume", "dataframe"},
                      {"portfolio_value", "double"}},
                     {{"half_spread_bps", "double"},
                      {"impact_coefficient", "double"},
                      {"max_participation", "double"},
                      {"impact_exponent", "double"},
                      {"borrow_rates", "dataframe"},
                      {"borrow_available", "dataframe"}}),
        apply_factor_costs_op);
    add("factor_analysis.costs.estimate_factor_capacity",
        "fincore.factor_analysis.costs.estimate_factor_capacity",
        "fincore::estimate_factor_capacity", "report_document",
        input_schema({{"weights", "dataframe"},
                      {"dollar_volume", "dataframe"},
                      {"max_participation", "double"}}),
        estimate_factor_capacity_op);
    add("factor_analysis.data.compute_forward_returns",
        "fincore.factor_analysis.data.compute_forward_returns",
        "fincore::compute_forward_returns", "dataframe",
        input_schema({{"factor", "dataframe"}, {"prices", "dataframe"}},
                     {{"periods", "dataframe[int-list]"},
                      {"filter_zscore", "double"},
                      {"cumulative_returns", "boolean"}}),
        compute_forward_returns_op);
    add("factor_analysis.data.prepare_factor_data",
        "fincore.factor_analysis.data.prepare_factor_data",
        "fincore::prepare_factor_data", "dataframe",
        input_schema({{"factor", "dataframe"}, {"prices", "dataframe"}},
                     {{"groupby", "dataframe"},
                      {"quantiles", "integer"},
                      {"bins", "dataframe[double-list]"},
                      {"periods", "dataframe[int-list]"},
                      {"max_loss", "double"},
                      {"binning_by_group", "boolean"},
                      {"filter_zscore", "double"},
                      {"groupby_labels", "dataframe"},
                      {"zero_aware", "boolean"},
                      {"cumulative_returns", "boolean"}}),
        prepare_factor_data_op);
    add("factor_analysis.data.prepare_factor_data_by_horizon",
        "fincore.factor_analysis.data.prepare_factor_data_by_horizon",
        "fincore::prepare_factor_data_by_horizon", "dataframe",
        input_schema({{"factor", "dataframe"}, {"prices", "dataframe"}},
                     {{"groupby", "dataframe"},
                      {"quantiles", "integer"},
                      {"bins", "dataframe[double-list]"},
                      {"periods", "dataframe[int-list]"},
                      {"max_loss", "double"},
                      {"binning_by_group", "boolean"},
                      {"filter_zscore", "double"},
                      {"groupby_labels", "dataframe"},
                      {"zero_aware", "boolean"},
                      {"cumulative_returns", "boolean"}}),
        prepare_factor_data_by_horizon_op);
    add("factor_analysis.data.prepare_factor_data_from_forward_returns",
        "fincore.factor_analysis.data.prepare_factor_data_from_forward_returns",
        "fincore::prepare_factor_data_from_forward_returns", "dataframe",
        input_schema({{"factor", "dataframe"},
                      {"forward_returns", "dataframe"}},
                     {{"groupby", "dataframe"},
                      {"binning_by_group", "boolean"},
                      {"quantiles", "integer"},
                      {"bins", "dataframe[double-list]"},
                      {"groupby_labels", "dataframe"},
                      {"max_loss", "double"},
                      {"zero_aware", "boolean"}}),
        prepare_factor_data_from_forward_returns_op);
    add("factor_analysis.data.prepare_pit_factor_data",
        "fincore.factor_analysis.data.prepare_pit_factor_data",
        "fincore::prepare_pit_factor_data", "dataframe",
        input_schema({{"observations", "dataframe"},
                      {"prices", "dataframe"},
                      {"evaluation_dates", "dataframe[timestamp-list]"}},
                     {{"groupby", "dataframe"},
                      {"quantiles", "integer"},
                      {"bins", "dataframe[double-list]"},
                      {"periods", "dataframe[int-list]"},
                      {"max_loss", "double"},
                      {"binning_by_group", "boolean"},
                      {"filter_zscore", "double"},
                      {"groupby_labels", "dataframe"},
                      {"zero_aware", "boolean"},
                      {"cumulative_returns", "boolean"}}),
        prepare_pit_factor_data_op);
    add("factor_analysis.data.quantize_factor",
        "fincore.factor_analysis.data.quantize_factor",
        "fincore::quantize_factor", "dataframe",
        input_schema({{"factor_data", "dataframe"}},
                     {{"quantiles", "integer"},
                      {"bins", "dataframe[double-list]"},
                      {"by_group", "boolean"},
                      {"no_raise", "boolean"},
                      {"zero_aware", "boolean"}}),
        quantize_factor_op);
}

void append_factor_pit_ops_impl(std::vector<operation_spec>& operations) {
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
    add("factor_analysis.pit.materialize_pit_factor",
        "fincore.factor_analysis.pit.materialize_pit_factor",
        "fincore::materialize_pit_factor", "dataframe",
        input_schema({{"observations", "dataframe"},
                      {"evaluation_dates", "dataframe[timestamp-list]"}}),
        materialize_pit_factor_op);
    add("factor_analysis.pit.validate_pit_alignment",
        "fincore.factor_analysis.pit.validate_pit_alignment",
        "fincore::validate_pit_alignment", "boolean",
        input_schema({{"points", "dataframe"}}),
        validate_pit_alignment_op);
}

void append_data_snapshot_ops(std::vector<operation_spec>& operations) {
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
    add("data.snapshots.DataSnapshot.from_frame",
        "fincore.data.snapshots.DataSnapshot.from_frame",
        "fincore::data_snapshot::from_frame", "string[manifest-json]",
        input_schema({{"frame", "dataframe"},
                      {"provider", "string"},
                      {"requested_start", "string"},
                      {"requested_end", "string"},
                      {"as_of", "string"}},
                     {{"timezone", "string"},
                      {"price_adjustment", "string"}}),
        data_snapshot_from_frame_op);

}

}  // namespace fincore::runtime_factor_internal
