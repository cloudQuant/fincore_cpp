#include "operations_portfolio_internal.hpp"

namespace fincore::runtime_portfolio_internal {
namespace {

std::vector<round_trip_transaction> round_trip_transactions(
    const std::span<const portfolio_transaction> transactions) {
    std::vector<round_trip_transaction> result;
    result.reserve(transactions.size());
    for (const auto& transaction : transactions) {
        result.push_back({transaction.date, transaction.symbol,
                          transaction.amount, transaction.price});
    }
    return result;
}


dataframe serialize_round_trip_stats(const round_trip_stats& stats) {
    std::size_t rows = 0U;
    const auto count = [&rows](const round_trip_stat_table& table) {
        rows += table.values.size();
    };
    count(stats.pnl);
    count(stats.summary);
    count(stats.duration);
    count(stats.returns);
    for (const auto& row : stats.symbol_values) {
        rows += row.size();
    }
    frame_builder builder(ordinal_index(rows));
    std::vector<std::string> tables;
    std::vector<std::string> row_labels;
    std::vector<std::string> column_labels;
    std::vector<double> values;
    tables.reserve(rows);
    row_labels.reserve(rows);
    column_labels.reserve(rows);
    values.reserve(rows);
    const auto append = [&](const std::string& table_name,
                            const round_trip_stat_table& table) {
        for (std::size_t row = 0U; row < table.values.size(); ++row) {
            if (row >= table.row_labels.size()) {
                throw input_error{"round-trip statistic row label missing"};
            }
            for (std::size_t column = 0U;
                 column < table.values[row].size(); ++column) {
                if (column >= table.column_labels.size()) {
                    throw input_error{
                        "round-trip statistic column label missing"};
                }
                tables.push_back(table_name);
                row_labels.push_back(table.row_labels[row]);
                column_labels.push_back(table.column_labels[column]);
                values.push_back(table.values[row][column]);
            }
        }
    };
    append("pnl", stats.pnl);
    append("summary", stats.summary);
    append("duration", stats.duration);
    append("returns", stats.returns);
    for (std::size_t row = 0U; row < stats.symbol_values.size(); ++row) {
        for (std::size_t column = 0U;
             column < stats.symbol_values[row].size(); ++column) {
            tables.push_back("symbol");
            row_labels.push_back(row < stats.symbol_labels.size()
                                     ? stats.symbol_labels[row]
                                     : std::string{});
            column_labels.push_back(
                column < stats.symbol_stat_labels.size()
                    ? stats.symbol_stat_labels[column]
                    : std::string{});
            values.push_back(stats.symbol_values[row][column]);
        }
    }
    builder.add_string("table", std::move(tables));
    builder.add_string("row_label", std::move(row_labels));
    builder.add_string("column_label", std::move(column_labels));
    builder.add_double("value", std::move(values));
    return builder.finish();
}

dataframe serialize_long_short_aggregate(const long_short_aggregate& aggregate) {
    frame_builder builder(ordinal_index(aggregate.statistic_names.size()));
    std::vector<double> all_trades = aggregate.all_trades;
    std::vector<double> long_trades = aggregate.long_trades;
    std::vector<double> short_trades = aggregate.short_trades;
    builder.add_string("statistic", aggregate.statistic_names);
    builder.add_double("all_trades", std::move(all_trades));
    builder.add_double("long_trades", std::move(long_trades));
    builder.add_double("short_trades", std::move(short_trades));
    return builder.finish();
}


std::map<std::string, std::string> sector_mapping_map(
    const dataframe& mapping) {
    const auto assignments = sector_assignments_from(mapping);
    std::map<std::string, std::string> result;
    for (const auto& assignment : assignments) {
        result.emplace(assignment.symbol, assignment.sector);
    }
    return result;
}

std::vector<round_trip_statistic> round_trip_statistics_from(
    const std::string& requested) {
    std::vector<round_trip_statistic> result;
    std::size_t start = 0U;
    while (start <= requested.size()) {
        const auto comma = requested.find(',', start);
        auto token = requested.substr(
            start, comma == std::string::npos ? std::string::npos
                                              : comma - start);
        token.erase(token.begin(),
                    std::find_if(token.begin(), token.end(),
                                 [](const unsigned char character) {
                                     return !std::isspace(character);
                                 }));
        token.erase(
            std::find_if(token.rbegin(), token.rend(),
                         [](const unsigned char character) {
                             return !std::isspace(character);
                         })
                .base(),
            token.end());
        if (!token.empty()) {
            const auto lower = lowercase(token);
            if (lower == "mean") {
                result.push_back(
                    {token, [](std::span<const double> values) {
                         if (values.empty()) {
                             return nan;
                         }
                         double total = 0.0;
                         for (const double value : values) {
                             total += value;
                         }
                         return total / static_cast<double>(values.size());
                     }});
            } else if (lower == "sum") {
                result.push_back(
                    {token, [](std::span<const double> values) {
                         double total = 0.0;
                         for (const double value : values) {
                             total += value;
                         }
                         return total;
                     }});
            } else if (lower == "median") {
                result.push_back(
                    {token, [](std::span<const double> values) {
                         if (values.empty()) {
                             return nan;
                         }
                         std::vector<double> sorted(values.begin(),
                                                    values.end());
                         std::sort(sorted.begin(), sorted.end());
                         const std::size_t middle = sorted.size() / 2U;
                         return sorted.size() % 2U != 0U
                                    ? sorted[middle]
                                    : (sorted[middle - 1U] +
                                       sorted[middle]) /
                                          2.0;
                     }});
            } else if (lower == "std" ||
                       lower == "sample_standard_deviation") {
                result.push_back(
                    {token, [](std::span<const double> values) {
                         if (values.size() < 2U) {
                             return nan;
                         }
                         double mean = 0.0;
                         for (const double value : values) {
                             mean += value;
                         }
                         mean /= static_cast<double>(values.size());
                         double sum = 0.0;
                         for (const double value : values) {
                             const double delta = value - mean;
                             sum += delta * delta;
                         }
                         return std::sqrt(
                             sum / static_cast<double>(values.size() - 1U));
                     }});
            } else if (lower == "min") {
                result.push_back(
                    {token, [](std::span<const double> values) {
                         if (values.empty()) {
                             return nan;
                         }
                         return *std::min_element(values.begin(),
                                                  values.end());
                     }});
            } else if (lower == "max") {
                result.push_back(
                    {token, [](std::span<const double> values) {
                         if (values.empty()) {
                             return nan;
                         }
                         return *std::max_element(values.begin(),
                                                  values.end());
                     }});
            } else if (lower == "count") {
                result.push_back(
                    {token, [](std::span<const double> values) {
                         return static_cast<double>(values.size());
                     }});
            } else {
                throw input_error{"unknown round-trip statistic: " + token};
            }
        }
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1U;
    }
    if (result.empty()) {
        throw input_error{"statistics must name at least one statistic"};
    }
    return result;
}


bootstrap_statistic parse_bootstrap_statistic(const std::string& value) {
    const auto lower = lowercase(value);
    if (lower == "mean") {
        return bootstrap_statistic::mean;
    }
    if (lower == "std" || lower == "sample_standard_deviation") {
        return bootstrap_statistic::sample_standard_deviation;
    }
    if (lower == "median") {
        return bootstrap_statistic::median;
    }
    if (lower == "sharpe") {
        return bootstrap_statistic::sharpe_ratio;
    }
    if (lower == "sortino") {
        return bootstrap_statistic::sortino_ratio;
    }
    if (lower == "min") {
        return bootstrap_statistic::minimum;
    }
    if (lower == "max") {
        return bootstrap_statistic::maximum;
    }
    throw input_error{"unknown bootstrap statistic: " + value};
}


dataframe serialize_simulation_statistics(
    const simulation_terminal_statistics& statistics) {
    frame_builder builder(ordinal_index(1U));
    builder.add_double("mean", {statistics.mean});
    builder.add_double("sample_standard_deviation",
                       {statistics.sample_standard_deviation});
    builder.add_double("median", {statistics.median});
    builder.add_double("percentile_1",
                       {statistics.percentiles.percentile_1});
    builder.add_double("percentile_5",
                       {statistics.percentiles.percentile_5});
    builder.add_double("percentile_25",
                       {statistics.percentiles.percentile_25});
    builder.add_double("percentile_50",
                       {statistics.percentiles.percentile_50});
    builder.add_double("percentile_75",
                       {statistics.percentiles.percentile_75});
    builder.add_double("percentile_95",
                       {statistics.percentiles.percentile_95});
    builder.add_double("percentile_99",
                       {statistics.percentiles.percentile_99});
    return builder.finish();
}

dataframe serialize_simulation_parameters(
    const simulation_parameters& parameters) {
    frame_builder builder(ordinal_index(1U));
    builder.add_double("drift", {parameters.drift});
    builder.add_double("volatility", {parameters.volatility});
    return builder.finish();
}

dataframe serialize_bootstrap_summary(const bootstrap_summary_result& summary) {
    const std::size_t rows = 4U;
    frame_builder builder(ordinal_index(rows));
    std::vector<std::string> names{"mean", "std", "sharpe", "sortino"};
    std::vector<double> values;
    std::vector<double> errors;
    std::vector<double> lower;
    std::vector<double> upper;
    const auto append = [&values, &errors, &lower,
                         &upper](const bootstrap_summary_statistic& entry) {
        values.push_back(entry.value);
        errors.push_back(entry.standard_error);
        lower.push_back(entry.confidence_interval.lower);
        upper.push_back(entry.confidence_interval.upper);
    };
    append(summary.mean);
    append(summary.sample_standard_deviation);
    append(summary.sharpe_ratio);
    append(summary.sortino_ratio);
    builder.add_string("statistic", std::move(names));
    builder.add_double("value", std::move(values));
    builder.add_double("standard_error", std::move(errors));
    builder.add_double("ci_lower", std::move(lower));
    builder.add_double("ci_upper", std::move(upper));
    return builder.finish();
}

dataframe serialize_stress_results(
    const std::vector<stress_scenario_result>& results,
    const std::string& column) {
    std::size_t rows = 0U;
    for (const auto& result : results) {
        rows += result.stressed_returns.get_index().size();
    }
    frame_builder builder(ordinal_index(rows));
    std::vector<std::string> scenarios;
    std::vector<timestamp> dates;
    std::vector<double> stressed;
    std::vector<double> cumulative;
    std::vector<double> drawdown;
    std::vector<double> volatility;
    std::vector<double> final_values;
    scenarios.reserve(rows);
    dates.reserve(rows);
    stressed.reserve(rows);
    cumulative.reserve(rows);
    drawdown.reserve(rows);
    volatility.reserve(rows);
    final_values.reserve(rows);
    for (const auto& result : results) {
        const auto values = require_double_column(result.stressed_returns,
                                                  column);
        for (std::size_t row = 0U;
             row < result.stressed_returns.get_index().size(); ++row) {
            scenarios.push_back(result.name);
            dates.push_back(result.stressed_returns.get_index()[row]);
            stressed.push_back(values[row]);
            cumulative.push_back(result.cumulative_return);
            drawdown.push_back(result.max_drawdown);
            volatility.push_back(result.volatility);
            final_values.push_back(result.final_value);
        }
    }
    builder.add_string("scenario", std::move(scenarios));
    builder.add_timestamp("date", std::move(dates));
    builder.add_double("stressed_return", std::move(stressed));
    builder.add_double("cumulative_return", std::move(cumulative));
    builder.add_double("max_drawdown", std::move(drawdown));
    builder.add_double("volatility", std::move(volatility));
    builder.add_double("final_value", std::move(final_values));
    return builder.finish();
}


std::vector<predefined_stress_scenario> stress_scenarios_from(
    const std::string& requested) {
    std::vector<predefined_stress_scenario> result;
    std::size_t start = 0U;
    while (start <= requested.size()) {
        const auto comma = requested.find(',', start);
        auto token = requested.substr(
            start, comma == std::string::npos ? std::string::npos
                                              : comma - start);
        token.erase(std::remove_if(token.begin(), token.end(),
                                   [](const unsigned char character) {
                                       return std::isspace(character);
                                   }),
                    token.end());
        if (!token.empty()) {
            const auto lower = lowercase(token);
            if (lower == "crash") {
                result.push_back(predefined_stress_scenario::crash);
            } else if (lower == "spike") {
                result.push_back(predefined_stress_scenario::spike);
            } else if (lower == "vol_crush") {
                result.push_back(
                    predefined_stress_scenario::volatility_crush);
            } else if (lower == "vol_spike") {
                result.push_back(
                    predefined_stress_scenario::volatility_spike);
            }
        }
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1U;
    }
    return result;
}

std::vector<custom_stress_scenario> custom_scenarios_from(
    const dataframe& frame) {
    if (!has_typed_column<std::string>(frame, "name")) {
        throw input_error{
            "custom_scenarios must contain a string 'name' column"};
    }
    const auto names = require_string_column(frame, "name");
    auto shifts = column_or_default(frame, "return_shift", 0.0);
    auto multipliers =
        column_or_default(frame, "return_multiplier", 1.0);
    std::vector<custom_stress_scenario> result;
    result.reserve(names.size());
    for (std::size_t row = 0U; row < names.size(); ++row) {
        result.push_back({names[row], shifts[row], multipliers[row]});
    }
    return result;
}

std::vector<stress_scenario_result> stress_results_from_table(
    const dataframe& table) {
    if (!has_typed_column<std::string>(table, "scenario")) {
        throw input_error{
            "stress_results must contain a string 'scenario' column"};
    }
    const auto names = require_string_column(table, "scenario");
    const auto cumulative =
        column_or_default(table, "cumulative_return", nan);
    const auto drawdown = column_or_default(table, "max_drawdown", nan);
    const auto volatility = column_or_default(table, "volatility", nan);
    const auto final_values = column_or_default(table, "final_value", nan);
    std::vector<stress_scenario_result> result;
    std::vector<std::string> seen;
    for (std::size_t row = 0U; row < names.size(); ++row) {
        if (std::find(seen.begin(), seen.end(), names[row]) != seen.end()) {
            continue;
        }
        seen.push_back(names[row]);
        result.push_back({names[row], dataframe{}, cumulative[row],
                          drawdown[row], volatility[row], final_values[row]});
    }
    return result;
}


}  // namespace

void append_portfolio_round_trips_operations(
    std::vector<operation_spec>& operations) {
    operations.push_back(make_spec(
        "portfolio.round_trips.add_closing_transactions",
        "fincore.portfolio.round_trips.add_closing_transactions",
        "add_closing_transactions",
        R"({"required":{"positions":"dataframe","transactions":"portfolio_transactions"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto trades = round_trip_transactions(
                require_transactions(inputs, "transactions"));
            const auto result = add_closing_transactions(
                require_frame(inputs, "positions"), trades);
            frame_builder builder(ordinal_index(result.size()));
            std::vector<timestamp> dates;
            std::vector<std::string> symbols;
            std::vector<double> amounts;
            std::vector<double> prices;
            dates.reserve(result.size());
            symbols.reserve(result.size());
            amounts.reserve(result.size());
            prices.reserve(result.size());
            for (const auto& transaction : result) {
                dates.push_back(transaction.date);
                symbols.push_back(transaction.symbol);
                amounts.push_back(transaction.amount);
                prices.push_back(transaction.price);
            }
            builder.add_timestamp("date", std::move(dates));
            builder.add_string("symbol", std::move(symbols));
            builder.add_double("amount", std::move(amounts));
            builder.add_double("price", std::move(prices));
            return runtime_value(builder.finish());
        }));

    operations.push_back(make_spec(
        "portfolio.round_trips.agg_all_long_short",
        "fincore.portfolio.round_trips.agg_all_long_short",
        "agg_all_long_short",
        R"({"required":{"round_trips":"dataframe","column":"string","statistics":"string"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto statistics =
                round_trip_statistics_from(require_string(inputs,
                                                          "statistics"));
            return runtime_value(serialize_long_short_aggregate(
                agg_all_long_short(require_frame(inputs, "round_trips"),
                                   require_string(inputs, "column"),
                                   statistics)));
        }));

    operations.push_back(make_spec(
        "portfolio.round_trips.apply_sector_mappings_to_round_trips",
        "fincore.portfolio.round_trips.apply_sector_mappings_to_round_trips",
        "apply_sector_mappings_to_round_trips",
        R"({"required":{"round_trips":"dataframe","sector_mappings":"dataframe"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(apply_sector_mappings_to_round_trips(
                require_frame(inputs, "round_trips"),
                sector_mapping_map(
                    require_frame(inputs, "sector_mappings"))));
        }));

    operations.push_back(make_spec(
        "portfolio.round_trips.extract_round_trips",
        "fincore.portfolio.round_trips.extract_round_trips",
        "extract_round_trips",
        R"({"required":{"transactions":"dataframe"},"optional":{"max_delta_nanoseconds":"integer"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto max_delta = optional_integer(inputs,
                                                    "max_delta_nanoseconds");
            return runtime_value(extract_round_trips(
                require_frame(inputs, "transactions"),
                std::chrono::nanoseconds{max_delta.value_or(eight_hours_ns)}));
        }));

    operations.push_back(make_spec(
        "portfolio.round_trips.gen_round_trip_stats",
        "fincore.portfolio.round_trips.gen_round_trip_stats",
        "gen_round_trip_stats",
        R"({"required":{"round_trips":"dataframe"},"optional":{"pnl_column":"string","returns_column":"string","long_column":"string","symbol_column":"string","open_column":"string","close_column":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_round_trip_stats(
                gen_round_trip_stats(
                    require_frame(inputs, "round_trips"),
                    optional_string(inputs, "pnl_column", "pnl"),
                    optional_string(inputs, "returns_column", "rt_returns"),
                    optional_string(inputs, "long_column", "long"),
                    optional_string(inputs, "symbol_column", "symbol"),
                    optional_string(inputs, "open_column", "open_dt"),
                    optional_string(inputs, "close_column", "close_dt"))));
        }));

    const auto groupby_consecutive_callable =
        [](const runtime_inputs& inputs) {
            const auto max_delta =
                optional_integer(inputs, "max_delta_nanoseconds");
            return runtime_value(groupby_consecutive_transactions(
                require_frame(inputs, "transactions"),
                std::chrono::nanoseconds{
                    max_delta.value_or(eight_hours_ns)}));
        };

    operations.push_back(make_spec(
        "portfolio.round_trips.groupby_consecutive",
        "fincore.portfolio.round_trips.groupby_consecutive",
        "groupby_consecutive_transactions",
        R"({"required":{"transactions":"dataframe"},"optional":{"max_delta_nanoseconds":"integer"}})",
        true, std::string{no_rng}, groupby_consecutive_callable));

}

void append_simulation_operations(std::vector<operation_spec>& operations) {
    // -------------------------------------------------------------- simulation
    operations.push_back(make_spec(
        "simulation.base.annualize", "fincore.simulation.base.annualize",
        "annualize",
        R"({"required":{"daily_value":"double"},"optional":{"period":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(
                annualize(require_number(inputs, "daily_value"),
                          optional_string(inputs, "period", "daily")));
        }));

    const auto compute_statistics_callable = [](const runtime_inputs& inputs) {
        const auto result =
            analyze_simulation_paths(require_frame(inputs, "paths"));
        return runtime_value(
            serialize_simulation_statistics(result.statistics()));
    };

    operations.push_back(make_spec(
        "simulation.base.compute_statistics",
        "fincore.simulation.base.compute_statistics",
        "analyze_simulation_paths",
        R"({"required":{"paths":"dataframe"},"optional":{}})",
        true, std::string{no_rng}, compute_statistics_callable));

    operations.push_back(make_spec(
        "simulation.base.estimate_parameters",
        "fincore.simulation.base.estimate_parameters",
        "estimate_simulation_parameters",
        R"({"required":{"returns":"dataframe"},"optional":{"frequency":"integer"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_simulation_parameters(
                estimate_simulation_parameters(
                    require_frame(inputs, "returns"),
                    optional_size(inputs, "frequency", 252U))));
        }));

    operations.push_back(make_spec(
        "simulation.base.validate_returns",
        "fincore.simulation.base.validate_returns", "validate_returns",
        R"({"required":{"returns":"dataframe"},"optional":{"column":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const std::string returns_name = "returns";
            const auto& returns = require_frame(inputs, returns_name);
            const auto column = optional_string(inputs, "column", "returns");
            auto values = validate_returns(returns, column);
            return runtime_value(
                make_series(returns.get_index(), column, std::move(values)));
        }));

    operations.push_back(make_spec(
        "simulation.bootstrap.bootstrap",
        "fincore.simulation.bootstrap.bootstrap", "bootstrap_distribution",
        R"({"required":{"returns":"dataframe"},"optional":{"n_samples":"integer","statistic":"string","seed":"integer"}})",
        false, std::string{seeded_rng}, [](const runtime_inputs& inputs) {
            const auto seed = optional_integer(inputs, "seed");
            return runtime_value(bootstrap_distribution(
                require_frame(inputs, "returns"),
                optional_size(inputs, "n_samples", 10000U),
                parse_bootstrap_statistic(
                    optional_string(inputs, "statistic", "mean")),
                seed.has_value()
                    ? std::optional<std::uint64_t>{
                          static_cast<std::uint64_t>(*seed)}
                    : std::nullopt));
        }));

    operations.push_back(make_spec(
        "simulation.bootstrap.bootstrap_ci",
        "fincore.simulation.bootstrap.bootstrap_ci",
        "bootstrap_confidence_interval",
        R"({"required":{"returns":"dataframe"},"optional":{"n_samples":"integer","alpha":"double","statistic":"string","method":"string","seed":"integer"}})",
        false, std::string{seeded_rng}, [](const runtime_inputs& inputs) {
            const auto method =
                lowercase(optional_string(inputs, "method", "percentile"));
            if (method != "percentile") {
                throw input_error{"method must be 'percentile'"};
            }
            const auto seed = optional_integer(inputs, "seed");
            const auto result = bootstrap_confidence_interval(
                require_frame(inputs, "returns"),
                optional_size(inputs, "n_samples", 10000U),
                optional_number(inputs, "alpha", 0.05),
                parse_bootstrap_statistic(
                    optional_string(inputs, "statistic", "mean")),
                seed.has_value()
                    ? std::optional<std::uint64_t>{
                          static_cast<std::uint64_t>(*seed)}
                    : std::nullopt);
            frame_builder builder(ordinal_index(1U));
            builder.add_double("lower", {result.lower});
            builder.add_double("upper", {result.upper});
            return runtime_value(builder.finish());
        }));

    operations.push_back(make_spec(
        "simulation.bootstrap.bootstrap_summary",
        "fincore.simulation.bootstrap.bootstrap_summary",
        "bootstrap_summary",
        R"({"required":{"returns":"dataframe"},"optional":{"n_samples":"integer","alpha":"double","seed":"integer"}})",
        false, std::string{seeded_rng}, [](const runtime_inputs& inputs) {
            const auto seed = optional_integer(inputs, "seed");
            return runtime_value(serialize_bootstrap_summary(
                bootstrap_summary(
                    require_frame(inputs, "returns"),
                    optional_size(inputs, "n_samples", 10000U),
                    optional_number(inputs, "alpha", 0.05),
                    seed.has_value()
                        ? std::optional<std::uint64_t>{
                              static_cast<std::uint64_t>(*seed)}
                        : std::nullopt)));
        }));

    operations.push_back(make_spec(
        "simulation.monte_carlo.MonteCarlo.from_parameters",
        "fincore.simulation.monte_carlo.MonteCarlo.from_parameters",
        "simulate_monte_carlo_from_parameters",
        R"({"required":{"mu":"double","sigma":"double"},"optional":{"S0":"double","n_paths":"integer","horizon":"integer","seed":"integer"}})",
        false, std::string{seeded_rng}, [](const runtime_inputs& inputs) {
            const auto seed = optional_integer(inputs, "seed");
            return runtime_value(
                simulate_monte_carlo_from_parameters(
                    require_number(inputs, "mu"),
                    require_number(inputs, "sigma"),
                    optional_number(inputs, "S0", 1.0),
                    optional_size(inputs, "n_paths", 1000U),
                    optional_size(inputs, "horizon", 252U),
                    seed.has_value()
                        ? std::optional<std::uint64_t>{
                              static_cast<std::uint64_t>(*seed)}
                        : std::nullopt)
                    .paths());
        }));

    operations.push_back(make_spec(
        "simulation.paths.antithetic_variates",
        "fincore.simulation.paths.antithetic_variates",
        "antithetic_variates",
        R"({"required":{"paths":"dataframe"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(
                antithetic_variates(require_frame(inputs, "paths")));
        }));

    operations.push_back(make_spec(
        "simulation.paths.gbm_from_returns",
        "fincore.simulation.paths.gbm_from_returns", "gbm_from_returns",
        R"({"required":{"returns":"dataframe"},"optional":{"horizon":"integer","n_paths":"integer","frequency":"integer","seed":"integer"}})",
        false, std::string{seeded_rng}, [](const runtime_inputs& inputs) {
            const auto seed = optional_integer(inputs, "seed");
            return runtime_value(gbm_from_returns(
                require_frame(inputs, "returns"),
                optional_size(inputs, "horizon", 252U),
                optional_size(inputs, "n_paths", 1000U),
                optional_size(inputs, "frequency", 252U),
                seed.has_value()
                    ? std::optional<std::uint64_t>{
                          static_cast<std::uint64_t>(*seed)}
                    : std::nullopt));
        }));

    operations.push_back(make_spec(
        "simulation.paths.geometric_brownian_motion",
        "fincore.simulation.paths.geometric_brownian_motion",
        "geometric_brownian_motion",
        R"({"required":{"S0":"double","mu":"double","sigma":"double","T":"double","dt":"double","n_paths":"integer"},"optional":{"seed":"integer"}})",
        false, std::string{seeded_rng}, [](const runtime_inputs& inputs) {
            const auto seed = optional_integer(inputs, "seed");
            return runtime_value(geometric_brownian_motion(
                require_number(inputs, "S0"), require_number(inputs, "mu"),
                require_number(inputs, "sigma"),
                require_number(inputs, "T"), require_number(inputs, "dt"),
                require_size(inputs, "n_paths"),
                seed.has_value()
                    ? std::optional<std::uint64_t>{
                          static_cast<std::uint64_t>(*seed)}
                    : std::nullopt));
        }));

    operations.push_back(make_spec(
        "simulation.paths.latin_hypercube_sampling",
        "fincore.simulation.paths.latin_hypercube_sampling",
        "latin_hypercube_sampling",
        R"({"required":{"n_samples":"integer","n_dimensions":"integer"},"optional":{"seed":"integer"}})",
        false, std::string{seeded_rng}, [](const runtime_inputs& inputs) {
            const auto seed = optional_integer(inputs, "seed");
            return runtime_value(latin_hypercube_sampling(
                require_size(inputs, "n_samples"),
                require_size(inputs, "n_dimensions"),
                seed.has_value()
                    ? std::optional<std::uint64_t>{
                          static_cast<std::uint64_t>(*seed)}
                    : std::nullopt));
        }));

    operations.push_back(make_spec(
        "simulation.scenarios.generate_correlation_breakdown",
        "fincore.simulation.scenarios.generate_correlation_breakdown",
        "generate_correlation_breakdown",
        R"({"required":{"n_assets":"integer"},"optional":{"target_correlation":"double"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto count = require_size(inputs, "n_assets");
            std::vector<std::string> owned;
            owned.reserve(count);
            for (std::size_t position = 0U; position < count; ++position) {
                owned.push_back("asset_" + std::to_string(position + 1U));
            }
            std::vector<std::string_view> names;
            names.reserve(owned.size());
            for (const auto& name : owned) {
                names.push_back(name);
            }
            return runtime_value(generate_correlation_breakdown(
                names, optional_number(inputs, "target_correlation", 1.0)));
        }));

    operations.push_back(make_spec(
        "simulation.scenarios.scenario_table",
        "fincore.simulation.scenarios.scenario_table", "scenario_table",
        R"({"required":{"stress_results":"dataframe"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto results = stress_results_from_table(
                require_frame(inputs, "stress_results"));
            return runtime_value(scenario_table(results));
        }));

    operations.push_back(make_spec(
        "simulation.scenarios.stress_test",
        "fincore.simulation.scenarios.stress_test", "stress_test",
        R"({"required":{"returns":"dataframe"},"optional":{"scenarios":"string","custom_scenarios":"dataframe"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const std::string returns_name = "returns";
            const auto& returns = require_frame(inputs, returns_name);
            const auto* custom = optional_frame(inputs, "custom_scenarios");
            auto custom_scenarios =
                custom == nullptr ? std::vector<custom_stress_scenario>{}
                                  : custom_scenarios_from(*custom);
            std::vector<stress_scenario_result> results;
            if (inputs.find("scenarios") == inputs.end() &&
                custom == nullptr) {
                results = stress_test(returns);
            } else {
                auto scenarios = std::vector<predefined_stress_scenario>{};
                if (inputs.find("scenarios") != inputs.end()) {
                    scenarios = stress_scenarios_from(
                        require_string(inputs, "scenarios"));
                }
                results =
                    stress_test(returns, scenarios, custom_scenarios);
            }
            return runtime_value(serialize_stress_results(results,
                                                          "returns"));
        }));

}

}  // namespace fincore::runtime_portfolio_internal
