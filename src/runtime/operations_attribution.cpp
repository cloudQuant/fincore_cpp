#include "operations_factor_internal.hpp"

namespace fincore::runtime_factor_internal {

std::vector<std::string> sector_names(const runtime_inputs& inputs,
                                      const std::string& frame_name) {
    const auto explicit_names = parse_string_list(inputs, "sector_columns",
                                                  false);
    if (!explicit_names.empty()) {
        return explicit_names;
    }
    const auto& frame = require_frame(inputs, frame_name);
    std::vector<std::string> names;
    for (const auto& info : frame.get_columns_info<double>()) {
        names.push_back(std::string{std::get<0>(info).c_str()});
    }
    if (names.empty()) {
        throw input_error{"Brinson weights must have a double sector column"};
    }
    return names;
}

std::vector<std::string_view> views(const std::vector<std::string>& values) {
    std::vector<std::string_view> result;
    result.reserve(values.size());
    for (const auto& value : values) {
        result.push_back(value);
    }
    return result;
}

dataframe with_leading_string_column(const dataframe& source,
                                     const std::string& name,
                                     const std::vector<std::string>& values) {
    if (values.size() != source.get_index().size()) {
        throw input_error{"period labels must match the result row count"};
    }
    auto frame = make_frame(std::vector<timestamp>(source.get_index().begin(),
                                                   source.get_index().end()));
    add_string_column(frame, name, values);
    for (const auto& info : source.get_columns_info<double>()) {
        const std::string column{std::get<0>(info).c_str()};
        add_double_column(frame, column,
                          double_values(source, column));
    }
    return frame;
}

// ---------------------------------------------------------------------------
// Factor configuration readers.
// ---------------------------------------------------------------------------

factor_analysis_config read_analysis_config(const runtime_inputs& inputs) {
    factor_analysis_config config;
    config.long_short = optional_bool(inputs, "long_short", true);
    config.group_neutral = optional_bool(inputs, "group_neutral", false);
    config.equal_weight = optional_bool(inputs, "equal_weight", false);
    config.by_group = optional_bool(inputs, "by_group", false);
    config.periods = parse_string_list(inputs, "periods", false);
    config.turnover_periods = parse_int_list(inputs, "turnover_periods", {1});
    config.time_aggregation =
        parse_string_list(inputs, "time_aggregation", false);
    if (config.time_aggregation.empty()) {
        config.time_aggregation = {"M"};
    }
    config.include_portfolio_inputs =
        optional_bool(inputs, "include_portfolio_inputs", true);
    config.portfolio_benchmark_period =
        optional_string(inputs, "portfolio_benchmark_period", "1D");
    return config;
}

quantization_config read_quantization_config(const runtime_inputs& inputs) {
    quantization_config config;
    config.quantiles = optional_int(inputs, "quantiles", 5);
    config.bins = parse_double_list(inputs, "bins", {});
    config.use_bins = inputs.find("bins") != inputs.end();
    config.by_group = optional_bool(inputs, "by_group", false);
    config.no_raise = optional_bool(inputs, "no_raise", false);
    config.zero_aware = optional_bool(inputs, "zero_aware", false);
    return config;
}

prepare_factor_config read_prepare_config(const runtime_inputs& inputs) {
    prepare_factor_config config;
    config.quantiles = optional_int(inputs, "quantiles", 5);
    config.bins = parse_double_list(inputs, "bins", {});
    config.use_bins = inputs.find("bins") != inputs.end();
    config.periods = parse_int_list(inputs, "periods", {1, 5, 10});
    config.max_loss = optional_number(inputs, "max_loss").value_or(0.35);
    config.binning_by_group =
        optional_bool(inputs, "binning_by_group", false);
    config.filter_zscore = optional_number(inputs, "filter_zscore");
    config.zero_aware = optional_bool(inputs, "zero_aware", false);
    config.cumulative_returns =
        optional_bool(inputs, "cumulative_returns", true);
    config.grouping = parse_grouping(inputs);
    return config;
}

// ---------------------------------------------------------------------------
// Kernel adapters.
// ---------------------------------------------------------------------------


namespace {

std::string json_string(const std::string& value) {
    std::string result{"\""};
    for (const char character : value) {
        if (character == '"' || character == '\\') {
            result.push_back('\\');
        }
        result.push_back(character);
    }
    result.push_back('"');
    return result;
}


}  // namespace

std::string input_schema(
    const std::initializer_list<schema_entry>& required,
    const std::initializer_list<schema_entry>& optional) {
    std::string result{"{\"required\":{"};
    bool first = true;
    for (const auto& [key, type] : required) {
        if (!first) {
            result.push_back(',');
        }
        first = false;
        result += json_string(key);
        result.push_back(':');
        result += json_string(type);
    }
    result += "},\"optional\":{";
    first = true;
    for (const auto& [key, type] : optional) {
        if (!first) {
            result.push_back(',');
        }
        first = false;
        result += json_string(key);
        result.push_back(':');
        result += json_string(type);
    }
    result += "}}";
    return result;
}


void push_factor_op(
    std::vector<operation_spec>& operations, const std::string& operation_id,
    const std::string& capability_id, const std::string& kernel_symbol,
    const std::string& output_projection, const std::string& schema,
    std::function<runtime_value(const runtime_inputs&)> callable) {
    const std::string domain =
        operation_id.substr(0U, operation_id.find('.'));
        operations.push_back(
            {operation_id, capability_id, domain, std::move(callable), true,
             "none", std::nullopt, std::nullopt,
             {{"owner", domain},
              {"kernel_symbol", kernel_symbol},
              {"source_operation_id", operation_id},
              {"input_schema", schema},
              {"output_projection", output_projection}}});
}

namespace {

runtime_value brinson_attribution_op(const runtime_inputs& inputs) {
    const auto sectors = sector_names(inputs, "portfolio_weights");
    const auto sector_views = views(sectors);
    const auto result = brinson_attribution(
        require_frame(inputs, "portfolio_returns"),
        require_frame(inputs, "benchmark_returns"),
        require_frame(inputs, "portfolio_weights"),
        require_frame(inputs, "benchmark_weights"), sector_views);
    auto frame = make_frame(std::vector<timestamp>{0});
    add_double_column(frame, brinson_allocation_column.data(),
                      {result.allocation});
    add_double_column(frame, brinson_selection_column.data(),
                      {result.selection});
    add_double_column(frame, brinson_interaction_column.data(),
                      {result.interaction});
    add_double_column(frame, brinson_total_column.data(), {result.total});
    add_double_column(frame, brinson_portfolio_return_column.data(),
                      {result.portfolio_return});
    add_double_column(frame, brinson_benchmark_return_column.data(),
                      {result.benchmark_return});
    return runtime_value(std::move(frame));
}

runtime_value brinson_cumulative_op(const runtime_inputs& inputs) {
    const auto sectors = sector_names(inputs, "portfolio_weights");
    const auto sector_views = views(sectors);
    const auto result = brinson_cumulative(
        require_frame(inputs, "portfolio_returns"),
        require_frame(inputs, "benchmark_returns"),
        require_frame(inputs, "portfolio_weights"),
        require_frame(inputs, "benchmark_weights"), sector_views);
    auto frame = make_frame(std::vector<timestamp>{0});
    add_double_column(frame, brinson_allocation_column.data(),
                      {result.allocation});
    add_double_column(frame, brinson_selection_column.data(),
                      {result.selection});
    add_double_column(frame, brinson_interaction_column.data(),
                      {result.interaction});
    add_double_column(frame, brinson_total_column.data(), {result.total});
    add_double_column(frame, "portfolio_cumulative",
                      {result.portfolio_cumulative});
    add_double_column(frame, "benchmark_cumulative",
                      {result.benchmark_cumulative});
    return runtime_value(std::move(frame));
}

runtime_value brinson_results_op(const runtime_inputs& inputs) {
    const auto sectors = sector_names(inputs, "portfolio_weights");
    const auto sector_views = views(sectors);
    auto frame = brinson_results(
        require_frame(inputs, "portfolio_returns"),
        require_frame(inputs, "benchmark_returns"),
        require_frame(inputs, "portfolio_weights"),
        require_frame(inputs, "benchmark_weights"), sector_views);
    const auto periods = parse_string_list(inputs, "periods", false);
    if (!periods.empty()) {
        frame = with_leading_string_column(frame, "period", periods);
    }
    return runtime_value(std::move(frame));
}

runtime_value idiosyncratic_risk_op(const runtime_inputs& inputs) {
    const auto result = calculate_idiosyncratic_risk(
        require_frame(inputs, "returns"),
        require_frame(inputs, "factor_data"),
        optional_number(inputs, "market_beta"),
        optional_number(inputs, "risk_free").value_or(0.0));
    auto frame = make_frame(ordinal_index(result.assets.size()));
    add_string_column(frame, "asset", result.assets);
    add_double_column(frame, "specific_volatility",
                      result.specific_volatility);
    add_double_column(frame, "market_beta",
                      std::vector<double>(result.assets.size(),
                                          result.market_beta));
    return runtime_value(std::move(frame));
}

runtime_value fetch_ff_factors_op(const runtime_inputs& inputs) {
    const auto start = require_string(inputs, "start");
    const auto end = require_string(inputs, "end");
    const auto library = optional_string(inputs, "library", "french");
    const auto copy = optional_bool(inputs, "copy", true);
    const dataframe provider_frame = require_frame(inputs, "provider");
    return runtime_value(fetch_ff_factors(
        start, end, library,
        [provider_frame](std::string_view, std::string_view,
                         std::string_view) { return provider_frame; },
        copy));
}

runtime_value align_and_warn_op(const runtime_inputs& inputs) {
    const auto loadings = parse_loading_table(inputs, "factor_loadings");
    const auto result = align_and_warn(
        require_frame(inputs, "returns"),
        require_frame(inputs, "positions"),
        require_frame(inputs, "factor_returns"), loadings);
    auto document = make_document("attribution", "Performance Attribution Alignment");
    auto& section = add_section(document, "alignment", "Aligned Inputs");
    add_table(section, "returns", "Returns", result.returns);
    add_table(section, "positions", "Positions", result.positions);
    add_table(section, "factor_returns", "Factor Returns",
              result.factor_returns);
    add_table(section, "factor_loadings", "Factor Loadings",
              loading_table_frame(result.factor_loadings));
    section.notes = result.warnings;
    return runtime_value(std::move(document));
}

runtime_value compute_exposures_impl(const runtime_inputs& inputs,
                                     const bool normalize) {
    const auto loadings = parse_loading_table(inputs, "factor_loadings");
    const auto symbol_column =
        optional_string(inputs, "symbol_column_name",
                        std::string{attribution_symbol_column});
    const auto cash_column_name =
        optional_string(inputs, "cash_column_name",
                        std::string{fincore::cash_column});
    const auto factor_views = views(loadings.factors);
    dataframe normalized = require_frame(inputs, "positions");
    if (normalize) {
        normalized = normalize_attribution_positions(
            normalized, optional_bool(inputs, "pos_in_dollars", true),
            cash_column_name);
    }
    return runtime_value(compute_exposures(normalized,
                                           require_frame(inputs,
                                                         "factor_loadings"),
                                           factor_views, cash_column_name,
                                           symbol_column));
}

runtime_value compute_exposures_op(const runtime_inputs& inputs) {
    return compute_exposures_impl(
        inputs, optional_bool(inputs, "stack_positions", true));
}

runtime_value create_perf_attrib_stats_op(const runtime_inputs& inputs) {
    perf_attribution_result result;
    result.risk_exposures = require_frame(inputs, "risk_exposures");
    result.attribution = require_frame(inputs, "perf_attrib");
    const auto statistics = create_perf_attrib_stats(
        result, optional_number(inputs, "annualization")
                    .value_or(daily_annualization));
    auto document =
        make_document("attribution", "Performance Attribution Statistics");
    auto& summary = add_section(document, "summary", "Summary");
    for (const auto& [key, value] : statistics.summary) {
        add_number_metric(summary, key, key, "ratio", value);
    }
    add_table(summary, "factor_summary", "Factor Summary",
              statistics.factor_summary);
    return runtime_value(std::move(document));
}

runtime_value cumulative_returns_less_costs_op(
    const runtime_inputs& inputs) {
    const auto returns_column_name =
        optional_string(inputs, "returns_column_name",
                        std::string{fincore::returns_column});
    const auto* costs = optional_frame(inputs, "costs");
    if (costs == nullptr) {
        return runtime_value(cumulative_returns_less_costs(
            require_frame(inputs, "returns"), returns_column_name));
    }
    const auto costs_column =
        optional_string(inputs, "costs_column_name",
                        std::string{fincore::returns_column});
    return runtime_value(cumulative_returns_less_costs(
        require_frame(inputs, "returns"), *costs, returns_column_name,
        costs_column));
}

runtime_value perf_attrib_impl(const runtime_inputs& inputs,
                               const bool normalize) {
    perf_attribution_result result;
    if (normalize) {
        result = perf_attrib(
            require_frame(inputs, "returns"),
            require_frame(inputs, "positions"),
            require_frame(inputs, "factor_returns"),
            require_frame(inputs, "factor_loadings"),
            optional_bool(inputs, "positions_in_dollars", true),
            optional_string(inputs, "returns_column_name",
                            std::string{returns_column}),
            optional_string(inputs, "cash_column_name",
                            std::string{cash_column}),
            optional_string(inputs, "symbol_column_name",
                            std::string{attribution_symbol_column}));
    } else {
        result = perf_attrib_core(
            require_frame(inputs, "returns"),
            require_frame(inputs, "positions"),
            require_frame(inputs, "factor_returns"),
            require_frame(inputs, "factor_loadings"),
            optional_string(inputs, "returns_column_name",
                            std::string{returns_column}),
            optional_string(inputs, "cash_column_name",
                            std::string{cash_column}),
            optional_string(inputs, "symbol_column_name",
                            std::string{attribution_symbol_column}));
    }
    auto document = make_document("attribution", "Performance Attribution");
    auto& section = add_section(document, "attribution", "Attribution");
    add_table(section, "risk_exposures", "Risk Exposures",
              result.risk_exposures);
    add_table(section, "attribution", "Factor Attribution",
              result.attribution);
    return runtime_value(std::move(document));
}

runtime_value style_analysis_op(const runtime_inputs& inputs) {
    style_analysis_options options;
    const auto market_caps = parse_double_list(inputs, "market_caps", {});
    const auto book_to_price = parse_double_list(inputs, "book_to_price", {});
    const auto value_scores = parse_double_list(inputs, "value_scores", {});
    const auto quantiles = parse_double_list(inputs, "size_quantiles",
                                             {0.5, 0.5});
    if (quantiles.size() != 2U) {
        throw input_error{"size_quantiles must contain exactly two values"};
    }
    options.market_caps = std::span<const double>{market_caps};
    options.book_to_price = std::span<const double>{book_to_price};
    options.value_scores = std::span<const double>{value_scores};
    options.momentum_window =
        optional_size(inputs, "momentum_window", 252U);
    options.size_quantiles = {quantiles[0], quantiles[1]};
    const auto result = style_analysis(
        require_frame(inputs, "returns"), options);
    auto document = make_document("attribution", "Style Analysis");
    auto& section = add_section(document, "style_analysis", "Style Analysis");
    add_table(section, "exposures", "Factor Exposures", result.exposures);
    add_table(section, "returns_by_style", "Returns by Style",
              result.returns_by_style);
    add_table(section, "overall_returns", "Overall Returns",
              result.overall_returns);
    return runtime_value(std::move(document));
}

runtime_value analyze_performance_by_style_op(const runtime_inputs& inputs) {
    const auto* exposures = optional_frame(inputs, "style_exposures");
    if (exposures == nullptr) {
        return runtime_value(analyze_performance_by_style(
            require_frame(inputs, "returns")));
    }
    return runtime_value(analyze_performance_by_style(
        require_frame(inputs, "returns"), *exposures));
}

runtime_value calculate_style_tilts_op(const runtime_inputs& inputs) {
    return runtime_value(calculate_style_tilts(
        require_frame(inputs, "returns"),
        optional_size(inputs, "window", 252U)));
}

runtime_value calculate_regression_attribution_op(
    const runtime_inputs& inputs) {
    const auto* styles = optional_frame(inputs, "style_returns");
    if (styles == nullptr) {
        return runtime_value(calculate_regression_attribution(
            require_frame(inputs, "portfolio_returns")));
    }
    const auto selected =
        parse_string_list(inputs, "selected_styles", true);
    if (selected.empty()) {
        throw input_error{
            "selected_styles must be non-empty with style_returns"};
    }
    const auto selected_views = views(selected);
    return runtime_value(calculate_regression_attribution(
        require_frame(inputs, "portfolio_returns"), *styles,
        selected_views));
}

runtime_value fetch_style_factors_op(const runtime_inputs& inputs) {
    const auto tickers = parse_string_list(inputs, "tickers", true);
    const auto factor_values =
        parse_string_list(inputs, "factors", false);
    std::optional<std::vector<std::string>> factors;
    if (!factor_values.empty()) {
        factors = factor_values;
    }
    const auto library = optional_string(inputs, "library", "us");
    const dataframe provider_frame = require_frame(inputs, "provider");
    return runtime_value(fetch_style_factors(
        tickers, factors, library,
        [provider_frame](const std::vector<std::string>&,
                         const std::optional<std::vector<std::string>>&,
                         std::string_view) { return provider_frame; }));
}

// Factor calendar -----------------------------------------------------------


}  // namespace

void append_attribution_ops(std::vector<operation_spec>& operations) {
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
    add("attribution.brinson.brinson_attribution",
        "fincore.attribution.brinson.brinson_attribution",
        "fincore::brinson_attribution", "dataframe[1 x 6]",
        input_schema({{"portfolio_returns", "dataframe"},
                      {"benchmark_returns", "dataframe"},
                      {"portfolio_weights", "dataframe"},
                      {"benchmark_weights", "dataframe"}},
                     {{"sector_columns", "dataframe[string-list]"}}),
        brinson_attribution_op);
    add("attribution.brinson.brinson_cumulative",
        "fincore.attribution.brinson.brinson_cumulative",
        "fincore::brinson_cumulative", "dataframe[1 x 6]",
        input_schema({{"portfolio_returns", "dataframe"},
                      {"benchmark_returns", "dataframe"},
                      {"portfolio_weights", "dataframe"},
                      {"benchmark_weights", "dataframe"}},
                     {{"sector_columns", "dataframe[string-list]"}}),
        brinson_cumulative_op);
    add("attribution.brinson.brinson_results",
        "fincore.attribution.brinson.brinson_results",
        "fincore::brinson_results", "dataframe",
        input_schema({{"portfolio_returns", "dataframe"},
                      {"benchmark_returns", "dataframe"},
                      {"portfolio_weights", "dataframe"},
                      {"benchmark_weights", "dataframe"}},
                     {{"sector_columns", "dataframe[string-list]"},
                      {"periods", "dataframe[string-list]"}}),
        brinson_results_op);
    add("attribution.fama_french.calculate_idiosyncratic_risk",
        "fincore.attribution.fama_french.calculate_idiosyncratic_risk",
        "fincore::calculate_idiosyncratic_risk", "dataframe",
        input_schema({{"returns", "dataframe"},
                      {"factor_data", "dataframe"}},
                     {{"market_beta", "double"}, {"risk_free", "double"}}),
        idiosyncratic_risk_op);
    add("attribution.fama_french.fetch_ff_factors",
        "fincore.attribution.fama_french.fetch_ff_factors",
        "fincore::fetch_ff_factors", "dataframe",
        input_schema({{"start", "string"},
                      {"end", "string"},
                      {"provider", "dataframe"}},
                     {{"library", "string"}, {"copy", "boolean"}}),
        fetch_ff_factors_op);
    add("attribution.performance.align_and_warn",
        "fincore.attribution.performance.align_and_warn",
        "fincore::align_and_warn", "report_document",
        input_schema({{"returns", "dataframe"},
                      {"positions", "dataframe"},
                      {"factor_returns", "dataframe"},
                      {"factor_loadings", "dataframe"}}),
        align_and_warn_op);
    add("attribution.performance.compute_exposures",
        "fincore.attribution.performance.compute_exposures",
        "fincore::compute_exposures", "dataframe",
        input_schema({{"positions", "dataframe"},
                      {"factor_loadings", "dataframe"}},
                     {{"stack_positions", "boolean"},
                      {"pos_in_dollars", "boolean"},
                      {"cash_column_name", "string"},
                      {"symbol_column_name", "string"}}),
        compute_exposures_op);
    add("attribution.performance.compute_exposures_internal",
        "fincore.attribution.performance.compute_exposures_internal",
        "fincore::compute_exposures", "dataframe",
        input_schema({{"positions", "dataframe"},
                      {"factor_loadings", "dataframe"}},
                     {{"cash_column_name", "string"},
                      {"symbol_column_name", "string"}}),
        [](const runtime_inputs& inputs) {
            return compute_exposures_impl(inputs, false);
        });
    add("attribution.performance.create_perf_attrib_stats",
        "fincore.attribution.performance.create_perf_attrib_stats",
        "fincore::create_perf_attrib_stats", "report_document",
        input_schema({{"perf_attrib", "dataframe"},
                      {"risk_exposures", "dataframe"}},
                     {{"annualization", "double"}}),
        create_perf_attrib_stats_op);
    add("attribution.performance.cumulative_returns_less_costs",
        "fincore.attribution.performance.cumulative_returns_less_costs",
        "fincore::cumulative_returns_less_costs", "dataframe",
        input_schema({{"returns", "dataframe"}},
                     {{"costs", "dataframe"},
                      {"returns_column_name", "string"},
                      {"costs_column_name", "string"}}),
        cumulative_returns_less_costs_op);
    add("attribution.performance.perf_attrib",
        "fincore.attribution.performance.perf_attrib",
        "fincore::perf_attrib", "report_document",
        input_schema({{"returns", "dataframe"},
                      {"positions", "dataframe"},
                      {"factor_returns", "dataframe"},
                      {"factor_loadings", "dataframe"}},
                     {{"positions_in_dollars", "boolean"},
                      {"returns_column_name", "string"},
                      {"cash_column_name", "string"},
                      {"symbol_column_name", "string"}}),
        [](const runtime_inputs& inputs) {
            return perf_attrib_impl(inputs, true);
        });
    add("attribution.performance.perf_attrib_core",
        "fincore.attribution.performance.perf_attrib_core",
        "fincore::perf_attrib_core", "report_document",
        input_schema({{"returns", "dataframe"},
                      {"positions", "dataframe"},
                      {"factor_returns", "dataframe"},
                      {"factor_loadings", "dataframe"}},
                     {{"returns_column_name", "string"},
                      {"cash_column_name", "string"},
                      {"symbol_column_name", "string"}}),
        [](const runtime_inputs& inputs) {
            return perf_attrib_impl(inputs, false);
        });
    add("attribution.style.analyze_performance_by_style",
        "fincore.attribution.style.analyze_performance_by_style",
        "fincore::analyze_performance_by_style", "dataframe",
        input_schema({{"returns", "dataframe"}},
                     {{"style_exposures", "dataframe"}}),
        analyze_performance_by_style_op);
    add("attribution.style.calculate_regression_attribution",
        "fincore.attribution.style.calculate_regression_attribution",
        "fincore::calculate_regression_attribution", "dataframe",
        input_schema({{"portfolio_returns", "dataframe"}},
                     {{"style_returns", "dataframe"},
                      {"selected_styles", "dataframe[string-list]"}}),
        calculate_regression_attribution_op);
    add("attribution.style.calculate_style_tilts",
        "fincore.attribution.style.calculate_style_tilts",
        "fincore::calculate_style_tilts", "dataframe",
        input_schema({{"returns", "dataframe"}},
                     {{"window", "integer"}}),
        calculate_style_tilts_op);
    add("attribution.style.fetch_style_factors",
        "fincore.attribution.style.fetch_style_factors",
        "fincore::fetch_style_factors", "dataframe",
        input_schema({{"tickers", "dataframe[string-list]"},
                      {"provider", "dataframe"}},
                     {{"factors", "dataframe[string-list]"},
                      {"library", "string"}}),
        fetch_style_factors_op);
    add("attribution.style.style_analysis",
        "fincore.attribution.style.style_analysis",
        "fincore::style_analysis", "report_document",
        input_schema({{"returns", "dataframe"}},
                     {{"market_caps", "dataframe[double-list]"},
                      {"book_to_price", "dataframe[double-list]"},
                      {"value_scores", "dataframe[double-list]"},
                      {"momentum_window", "integer"},
                      {"size_quantiles", "dataframe[double-list]"}}),
        style_analysis_op);

    // factor_analysis (41) ------------------------------------------------
}

}  // namespace fincore::runtime_factor_internal
