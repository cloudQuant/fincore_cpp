#include "operations_factor_internal.hpp"

namespace fincore::runtime_factor_internal {
namespace {

runtime_value factor_positions_op(const runtime_inputs& inputs) {
    const auto period = require_string(inputs, "period");
    const auto* weights = optional_frame(inputs, "weights");
    std::optional<std::vector<factor_weight_row>> provided;
    if (weights != nullptr) {
        provided = parse_weight_rows(inputs, "weights");
    }
    return runtime_value(weights_frame(factor_positions(
        parse_prepared(inputs, "factor_data", period), period,
        optional_bool(inputs, "long_short", true),
        optional_bool(inputs, "group_neutral", false),
        optional_bool(inputs, "equal_weight", false),
        parse_int_list(inputs, "quantiles", {}),
        parse_string_list(inputs, "groups", false), std::move(provided))));
}

runtime_value factor_cumulative_returns_op(const runtime_inputs& inputs) {
    const auto period = require_string(inputs, "period");
    return runtime_value(series_frame(factor_cumulative_returns(
        parse_prepared(inputs, "factor_data", period), period,
        optional_bool(inputs, "long_short", true),
        optional_bool(inputs, "group_neutral", false),
        optional_bool(inputs, "equal_weight", false),
        parse_int_list(inputs, "quantiles", {}),
        parse_string_list(inputs, "groups", false))));
}

runtime_value build_factor_portfolio_inputs_op(
    const runtime_inputs& inputs) {
    const auto period = require_string(inputs, "period");
    const auto result = build_factor_portfolio_inputs(
        parse_prepared(inputs, "factor_data", period), period,
        optional_bool(inputs, "long_short", true),
        optional_bool(inputs, "group_neutral", false),
        optional_bool(inputs, "equal_weight", false),
        parse_int_list(inputs, "quantiles", {}),
        parse_string_list(inputs, "groups", false));
    auto document = make_document("factor_analysis",
                                  "Factor Portfolio Inputs");
    auto& section =
        add_section(document, "portfolio_inputs", "Portfolio Inputs");
    auto returns = make_frame(result.returns.dates);
    add_double_column(returns, "value", result.returns.values);
    add_table(section, "returns", "Daily Returns", returns);
    add_table(section, "positions", "Positions",
              weights_frame(result.positions));
    if (result.benchmark_returns.has_value()) {
        auto benchmark = make_frame(result.benchmark_returns->dates);
        add_double_column(benchmark, "value",
                          result.benchmark_returns->values);
        add_table(section, "benchmark_returns", "Benchmark Returns",
                  benchmark);
    }
    return runtime_value(std::move(document));
}

runtime_value positions_op(const runtime_inputs& inputs) {
    const auto period = require_string(inputs, "period");
    auto weights = parse_weight_rows(inputs, "weights");
    prepared_factor_data data;
    data.forward_labels = {period};
    for (const auto& row : weights) {
        factor_row value;
        value.date = row.date;
        value.asset = row.asset;
        value.factor = row.weight;
        value.quantile = 0;
        value.forward_returns = {0.0};
        data.rows.push_back(std::move(value));
    }
    return runtime_value(weights_frame(factor_positions(
        data, period, true, false, false, {}, {}, weights)));
}

// Optimization --------------------------------------------------------------

runtime_value efficient_frontier_op(const runtime_inputs& inputs) {
    frontier_config config;
    config.n_points = optional_size(inputs, "n_points", 50U);
    config.risk_free_rate =
        optional_number(inputs, "risk_free_rate").value_or(0.0);
    config.short_allowed = optional_bool(inputs, "short_allowed", false);
    config.max_weight = optional_number(inputs, "max_weight").value_or(1.0);
    config.periods_per_year =
        optional_number(inputs, "periods_per_year").value_or(252.0);
    const auto result =
        efficient_frontier(require_frame(inputs, "returns"), config);
    auto document = make_document("optimization", "Efficient Frontier");
    auto& section = add_section(document, "frontier", "Frontier");
    auto points = make_frame(ordinal_index(result.frontier_returns.size()));
    add_int_column(points, "point",
                   [&result] {
                       std::vector<int> values;
                       values.reserve(result.frontier_returns.size());
                       for (std::size_t point = 0U;
                            point < result.frontier_returns.size(); ++point) {
                           values.push_back(static_cast<int>(point));
                       }
                       return values;
                   }());
    add_double_column(points, "expected_return", result.frontier_returns);
    add_double_column(points, "volatility", result.frontier_volatilities);
    add_double_column(points, "sharpe", result.frontier_sharpe);
    for (std::size_t asset = 0U; asset < result.asset_names.size(); ++asset) {
        std::vector<double> weights;
        weights.reserve(result.frontier_weights.size());
        for (const auto& point : result.frontier_weights) {
            weights.push_back(asset < point.size() ? point[asset]
                                                   : std::numeric_limits<
                                                         double>::quiet_NaN());
        }
        add_double_column(points, result.asset_names[asset],
                          std::move(weights));
    }
    add_table(section, "frontier_points", "Frontier Points", points);
    add_number_metric(section, "min_variance_return",
                      "Minimum variance return", "return",
                      result.min_variance.expected_return);
    add_number_metric(section, "min_variance_volatility",
                      "Minimum variance volatility", "volatility",
                      result.min_variance.volatility);
    add_number_metric(section, "max_sharpe_return", "Maximum Sharpe return",
                      "return", result.max_sharpe.expected_return);
    add_number_metric(section, "max_sharpe_volatility",
                      "Maximum Sharpe volatility", "volatility",
                      result.max_sharpe.volatility);
    add_number_metric(section, "max_sharpe_ratio", "Maximum Sharpe ratio",
                      "ratio", result.max_sharpe_ratio);
    add_number_metric(section, "periods_per_year", "Periods per year",
                      "count", result.periods_per_year);
    return runtime_value(std::move(document));
}

runtime_value optimize_op(const runtime_inputs& inputs) {
    portfolio_optimization_config config;
    const auto objective =
        optional_string(inputs, "objective", "max_sharpe");
    if (objective == "max_sharpe") {
        config.objective = portfolio_objective::max_sharpe;
    } else if (objective == "min_variance") {
        config.objective = portfolio_objective::min_variance;
    } else if (objective == "target_return") {
        config.objective = portfolio_objective::target_return;
    } else if (objective == "target_risk") {
        config.objective = portfolio_objective::target_risk;
    } else {
        throw input_error{"unsupported portfolio objective: " + objective};
    }
    config.risk_free_rate =
        optional_number(inputs, "risk_free_rate").value_or(0.0);
    config.target_return = optional_number(inputs, "target_return");
    config.target_volatility = optional_number(inputs, "target_volatility");
    config.short_allowed = optional_bool(inputs, "short_allowed", false);
    config.max_weight = optional_number(inputs, "max_weight").value_or(1.0);
    config.min_weight = optional_number(inputs, "min_weight");
    const auto* constraints = optional_frame(inputs, "sector_constraints");
    if (constraints != nullptr) {
        const auto& sectors = require_string_column(*constraints, "sector");
        const auto lower = double_values(*constraints, "lower");
        const auto upper = double_values(*constraints, "upper");
        for (std::size_t row = 0U; row < sectors.size(); ++row) {
            config.sector_constraints.push_back(
                {sectors[row], lower[row], upper[row]});
        }
    }
    const auto* sector_map = optional_frame(inputs, "sector_map");
    if (sector_map != nullptr) {
        const auto& assets = require_string_column(*sector_map, "asset");
        const auto& sectors = require_string_column(*sector_map, "sector");
        for (std::size_t row = 0U; row < assets.size(); ++row) {
            config.sector_map.emplace(assets[row], sectors[row]);
        }
    }
    const auto result =
        optimize_portfolio(require_frame(inputs, "returns"), config);
    auto document = make_document("optimization", "Portfolio Optimization");
    auto& section = add_section(document, "optimization", "Optimization");
    add_text_metric(section, "objective", "Objective", objective);
    add_number_metric(section, "expected_return", "Expected return",
                      "return", result.expected_return);
    add_number_metric(section, "volatility", "Volatility", "volatility",
                      result.volatility);
    add_number_metric(section, "sharpe", "Sharpe ratio", "ratio",
                      result.sharpe);
    auto weights = make_frame(ordinal_index(result.weights.size()));
    add_string_column(weights, "asset", result.asset_names);
    add_double_column(weights, "weight", result.weights);
    add_table(section, "weights", "Weights", weights);
    return runtime_value(std::move(document));
}

runtime_value risk_parity_op(const runtime_inputs& inputs) {
    std::optional<std::vector<double>> budget;
    if (inputs.find("risk_budget") != inputs.end()) {
        budget = parse_double_list(inputs, "risk_budget");
    }
    const auto result = risk_parity(
        require_frame(inputs, "returns"), budget,
        optional_size(inputs, "max_iter", 1000U));
    auto document = make_document("optimization", "Risk Parity");
    auto& section = add_section(document, "risk_parity", "Risk Parity");
    add_number_metric(section, "volatility", "Volatility", "volatility",
                      result.volatility);
    auto weights = make_frame(ordinal_index(result.weights.size()));
    add_string_column(weights, "asset", result.asset_names);
    add_double_column(weights, "weight", result.weights);
    add_double_column(weights, "risk_contribution",
                      result.risk_contributions);
    add_table(section, "weights", "Weights", weights);
    return runtime_value(std::move(document));
}

// Report and data -----------------------------------------------------------

report_document analysis_report(const runtime_inputs& inputs,
                                const std::string& title) {
    const auto data = parse_prepared(inputs, "factor_data", {});
    const auto config = read_analysis_config(inputs);
    const auto* events = optional_frame(inputs, "event_returns");
    if (events == nullptr) {
        return build_factor_report(analyze_factor(data, config), title);
    }
    return build_factor_report(
        analyze_factor(data, config, *events, require_int(inputs, "event_before"),
                       require_int(inputs, "event_after")),
        title);
}

runtime_value analyze_factor_op(const runtime_inputs& inputs) {
    return runtime_value(analysis_report(inputs, "Factor Analysis Report"));
}

runtime_value build_factor_report_op(const runtime_inputs& inputs) {
    return runtime_value(analysis_report(
        inputs, optional_string(inputs, "title", "Factor Analysis Report")));
}


}  // namespace

void append_factor_analysis_lead_op(std::vector<operation_spec>& operations) {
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
    add("factor_analysis.analysis.analyze_factor",
        "fincore.factor_analysis.analysis.analyze_factor",
        "fincore::analyze_factor", "report_document",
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
                      {"event_returns", "dataframe"},
                      {"event_before", "integer"},
                      {"event_after", "integer"},
                      {"forward_labels", "dataframe[string-list]"}}),
        analyze_factor_op);
}

void append_factor_perf_and_opt_ops(std::vector<operation_spec>& operations) {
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
    add("factor_analysis.portfolio.build_factor_portfolio_inputs",
        "fincore.factor_analysis.portfolio.build_factor_portfolio_inputs",
        "fincore::build_factor_portfolio_inputs", "report_document",
        input_schema({{"factor_data", "dataframe"},
                      {"period", "string"}},
                     {{"long_short", "boolean"},
                      {"group_neutral", "boolean"},
                      {"equal_weight", "boolean"},
                      {"quantiles", "dataframe[int-list]"},
                      {"groups", "dataframe[string-list]"}}),
        build_factor_portfolio_inputs_op);
    add("factor_analysis.portfolio.factor_cumulative_returns",
        "fincore.factor_analysis.portfolio.factor_cumulative_returns",
        "fincore::factor_cumulative_returns", "dataframe",
        input_schema({{"factor_data", "dataframe"},
                      {"period", "string"}},
                     {{"long_short", "boolean"},
                      {"group_neutral", "boolean"},
                      {"equal_weight", "boolean"},
                      {"quantiles", "dataframe[int-list]"},
                      {"groups", "dataframe[string-list]"}}),
        factor_cumulative_returns_op);
    add("factor_analysis.portfolio.factor_positions",
        "fincore.factor_analysis.portfolio.factor_positions",
        "fincore::factor_positions", "dataframe",
        input_schema({{"factor_data", "dataframe"},
                      {"period", "string"}},
                     {{"long_short", "boolean"},
                      {"group_neutral", "boolean"},
                      {"equal_weight", "boolean"},
                      {"quantiles", "dataframe[int-list]"},
                      {"groups", "dataframe[string-list]"},
                      {"weights", "dataframe"}}),
        factor_positions_op);
    add("factor_analysis.portfolio.positions",
        "fincore.factor_analysis.portfolio.positions",
        "fincore::factor_positions", "dataframe",
        input_schema({{"weights", "dataframe"},
                      {"period", "string"}}),
        positions_op);

    // optimization (3) ----------------------------------------------------
    add("optimization.frontier.efficient_frontier",
        "fincore.optimization.frontier.efficient_frontier",
        "fincore::efficient_frontier", "report_document",
        input_schema({{"returns", "dataframe"}},
                     {{"n_points", "integer"},
                      {"risk_free_rate", "double"},
                      {"short_allowed", "boolean"},
                      {"max_weight", "double"},
                      {"periods_per_year", "double"}}),
        efficient_frontier_op);
    add("optimization.objectives.optimize",
        "fincore.optimization.objectives.optimize",
        "fincore::optimize_portfolio", "report_document",
        input_schema({{"returns", "dataframe"}},
                     {{"objective", "string"},
                      {"risk_free_rate", "double"},
                      {"target_return", "double"},
                      {"target_volatility", "double"},
                      {"short_allowed", "boolean"},
                      {"max_weight", "double"},
                      {"min_weight", "double"},
                      {"sector_constraints", "dataframe"},
                      {"sector_map", "dataframe"}}),
        optimize_op);
    add("optimization.risk_parity.risk_parity",
        "fincore.optimization.risk_parity.risk_parity",
        "fincore::risk_parity", "report_document",
        input_schema({{"returns", "dataframe"}},
                     {{"risk_budget", "dataframe[double-list]"},
                      {"max_iter", "integer"}}),
        risk_parity_op);

    // report (1) ----------------------------------------------------------
    add("report.factor.build_factor_report",
        "fincore.report.factor.compute.build_factor_report",
        "fincore::build_factor_report", "report_document",
        input_schema({{"factor_data", "dataframe"}},
                     {{"title", "string"},
                      {"long_short", "boolean"},
                      {"group_neutral", "boolean"},
                      {"equal_weight", "boolean"},
                      {"by_group", "boolean"},
                      {"periods", "dataframe[string-list]"},
                      {"turnover_periods", "dataframe[int-list]"},
                      {"time_aggregation", "dataframe[string-list]"},
                      {"include_portfolio_inputs", "boolean"},
                      {"portfolio_benchmark_period", "string"},
                      {"event_returns", "dataframe"},
                      {"event_before", "integer"},
                      {"event_after", "integer"},
                      {"forward_labels", "dataframe[string-list]"}}),
        build_factor_report_op);

    // data (1 native snapshot; the three provider routes are external) ----
}

}  // namespace fincore::runtime_factor_internal

namespace fincore {

std::vector<operation_spec> attribution_factor_operations() {
    std::vector<operation_spec> operations;
    operations.reserve(63U);
    runtime_factor_internal::append_attribution_ops(operations);
    runtime_factor_internal::append_factor_analysis_lead_op(operations);
    runtime_factor_internal::append_factor_prep_ops(operations);
    runtime_factor_internal::append_factor_research_ops(operations);
    runtime_factor_internal::append_factor_pit_ops_impl(operations);
    runtime_factor_internal::append_factor_perf_and_opt_ops(operations);
    runtime_factor_internal::append_data_snapshot_ops(operations);
    return operations;
}

}  // namespace fincore
