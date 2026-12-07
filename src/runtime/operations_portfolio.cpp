#include "operations_portfolio_internal.hpp"

namespace fincore::runtime_portfolio_internal {

std::vector<sector_definition> default_sector_definitions() {
    return {{101.0, "Basic Materials"},
            {102.0, "Consumer Cyclical"},
            {103.0, "Financial Services"},
            {104.0, "Real Estate"},
            {205.0, "Consumer Defensive"},
            {206.0, "Healthcare"},
            {207.0, "Utilities"},
            {308.0, "Communication Services"},
            {309.0, "Energy"},
            {310.0, "Industrials"},
            {311.0, "Technology"}};
}

std::vector<sector_definition> sector_definitions_from(
    const dataframe& mapping) {
    if (!has_typed_column<double>(mapping, "id") ||
        !has_typed_column<std::string>(mapping, "name")) {
        throw input_error{
            "sector_dict must contain double 'id' and string 'name' columns"};
    }
    const auto& ids = mapping.get_column<double>("id");
    const auto& names = mapping.get_column<std::string>("name");
    if (ids.size() != names.size()) {
        throw input_error{"sector_dict columns must have equal lengths"};
    }
    std::vector<sector_definition> result;
    result.reserve(ids.size());
    for (std::size_t row = 0U; row < ids.size(); ++row) {
        result.push_back({ids[row], names[row]});
    }
    return result;
}

std::vector<sector_assignment> sector_assignments_from(
    const dataframe& mapping) {
    if (!has_typed_column<std::string>(mapping, "symbol") ||
        !has_typed_column<std::string>(mapping, "sector")) {
        throw input_error{
            "symbol_sector_map must contain string 'symbol' and 'sector' "
            "columns"};
    }
    const auto& symbols = mapping.get_column<std::string>("symbol");
    const auto& sectors = mapping.get_column<std::string>("sector");
    if (symbols.size() != sectors.size()) {
        throw input_error{
            "symbol_sector_map columns must have equal lengths"};
    }
    std::vector<sector_assignment> result;
    result.reserve(symbols.size());
    for (std::size_t row = 0U; row < symbols.size(); ++row) {
        result.push_back({symbols[row], sectors[row]});
    }
    return result;
}


namespace {

dataframe transaction_frame(
    const std::span<const portfolio_transaction> transactions) {
    std::vector<timestamp> index;
    std::vector<double> amounts;
    std::vector<double> prices;
    index.reserve(transactions.size());
    amounts.reserve(transactions.size());
    prices.reserve(transactions.size());
    for (const auto& transaction : transactions) {
        index.push_back(transaction.date);
        amounts.push_back(transaction.amount);
        prices.push_back(transaction.price);
    }
    frame_builder builder(std::move(index));
    builder.add_double("amount", std::move(amounts));
    builder.add_double("price", std::move(prices));
    return builder.finish();
}

std::vector<trade_record> trade_records(
    const std::span<const portfolio_transaction> transactions) {
    std::vector<trade_record> result;
    result.reserve(transactions.size());
    for (const auto& transaction : transactions) {
        result.push_back(
            {transaction.date, transaction.symbol, transaction.amount});
    }
    return result;
}


turnover_denominator parse_turnover_denominator(const std::string& value) {
    const auto lower = lowercase(value);
    if (lower == "agb" || lower == "actual_gross_book") {
        return turnover_denominator::actual_gross_book;
    }
    if (lower == "portfolio_value") {
        return turnover_denominator::portfolio_value;
    }
    throw input_error{
        "denominator must be either 'AGB' or 'portfolio_value'"};
}

dataframe serialize_exposure_bundle(const exposure_bundle& bundle) {
    frame_builder builder(bundle.long_exposure.get_index());
    const auto append = [&builder](const dataframe& frame,
                                   const std::string& prefix) {
        for (const auto& info : frame.get_columns_info<double>()) {
            if (std::get<2>(info) != typeid(double)) {
                continue;
            }
            const std::string name{std::get<0>(info).c_str()};
            const auto& values = frame.get_column<double>(name.c_str());
            builder.add_double(prefix + name,
                               std::vector<double>(values.begin(),
                                                   values.end()));
        }
    };
    append(bundle.long_exposure, "long:");
    append(bundle.short_exposure, "short:");
    append(bundle.gross_exposure, "gross:");
    append(bundle.net_exposure, "net:");
    return builder.finish();
}

dataframe serialize_top_positions(const top_positions& positions) {
    std::size_t rows = positions.long_positions.size() +
                       positions.short_positions.size() +
                       positions.absolute_positions.size();
    frame_builder builder(ordinal_index(rows));
    std::vector<std::string> rankings;
    std::vector<std::string> symbols;
    std::vector<double> values;
    rankings.reserve(rows);
    symbols.reserve(rows);
    values.reserve(rows);
    const auto append = [&rankings, &symbols, &values](
                            const std::string& ranking,
                            const std::vector<ranked_position>& entries) {
        for (const auto& entry : entries) {
            rankings.push_back(ranking);
            symbols.push_back(entry.symbol);
            values.push_back(entry.value);
        }
    };
    append("long", positions.long_positions);
    append("short", positions.short_positions);
    append("absolute", positions.absolute_positions);
    builder.add_string("ranking", std::move(rankings));
    builder.add_string("symbol", std::move(symbols));
    builder.add_double("value", std::move(values));
    return builder.finish();
}

dataframe serialize_capacity_assessment(const capacity_assessment& assessment) {
    const auto& liquidation = assessment.liquidation_days;
    const std::size_t liquidation_rows =
        liquidation.get_index().size() *
        liquidation.get_columns_info<double>().size();
    const std::size_t rows = liquidation_rows +
                             assessment.ticker_maximums.size() +
                             assessment.low_liquidity_transactions.size();
    frame_builder builder(ordinal_index(rows));
    std::vector<std::string> tables;
    std::vector<std::string> symbols;
    std::vector<bool> has_dates;
    std::vector<timestamp> dates;
    std::vector<double> days;
    std::vector<double> allocations;
    std::vector<double> consumptions;
    tables.reserve(rows);
    symbols.reserve(rows);
    has_dates.reserve(rows);
    dates.reserve(rows);
    days.reserve(rows);
    allocations.reserve(rows);
    consumptions.reserve(rows);

    for (const auto& info : liquidation.get_columns_info<double>()) {
        if (std::get<2>(info) != typeid(double)) {
            continue;
        }
        const std::string symbol{std::get<0>(info).c_str()};
        const auto& values = liquidation.get_column<double>(symbol.c_str());
        for (std::size_t row = 0U; row < liquidation.get_index().size();
             ++row) {
            tables.push_back("liquidation_days");
            symbols.push_back(symbol);
            has_dates.push_back(true);
            dates.push_back(liquidation.get_index()[row]);
            days.push_back(values[row]);
            allocations.push_back(nan);
            consumptions.push_back(nan);
        }
    }
    for (const auto& entry : assessment.ticker_maximums) {
        tables.push_back("ticker_maximums");
        symbols.push_back(entry.symbol);
        has_dates.push_back(false);
        dates.push_back(0);
        days.push_back(entry.days_to_liquidate);
        allocations.push_back(entry.position_allocation_pct);
        consumptions.push_back(nan);
    }
    for (const auto& entry : assessment.low_liquidity_transactions) {
        tables.push_back("low_liquidity_transactions");
        symbols.push_back(entry.symbol);
        has_dates.push_back(true);
        dates.push_back(entry.date);
        days.push_back(nan);
        allocations.push_back(nan);
        consumptions.push_back(entry.max_percent_bar_consumed);
    }
    builder.add_string("table", std::move(tables));
    builder.add_string("symbol", std::move(symbols));
    builder.add_bool("has_date", std::move(has_dates));
    builder.add_timestamp("date", std::move(dates));
    builder.add_double("days_to_liquidate", std::move(days));
    builder.add_double("position_allocation_pct", std::move(allocations));
    builder.add_double("max_percent_bar_consumed", std::move(consumptions));
    return builder.finish();
}

dataframe serialize_ticker_liquidity(
    const std::vector<ticker_liquidity>& entries) {
    frame_builder builder(ordinal_index(entries.size()));
    std::vector<std::string> symbols;
    std::vector<double> days;
    std::vector<double> allocations;
    symbols.reserve(entries.size());
    days.reserve(entries.size());
    allocations.reserve(entries.size());
    for (const auto& entry : entries) {
        symbols.push_back(entry.symbol);
        days.push_back(entry.days_to_liquidate);
        allocations.push_back(entry.position_allocation_pct);
    }
    builder.add_string("symbol", std::move(symbols));
    builder.add_double("days_to_liquidate", std::move(days));
    builder.add_double("position_allocation_pct", std::move(allocations));
    return builder.finish();
}

dataframe serialize_transaction_liquidity(
    const std::vector<transaction_liquidity>& entries) {
    frame_builder builder(ordinal_index(entries.size()));
    std::vector<std::string> symbols;
    std::vector<timestamp> dates;
    std::vector<double> consumptions;
    symbols.reserve(entries.size());
    dates.reserve(entries.size());
    consumptions.reserve(entries.size());
    for (const auto& entry : entries) {
        symbols.push_back(entry.symbol);
        dates.push_back(entry.date);
        consumptions.push_back(entry.max_percent_bar_consumed);
    }
    builder.add_string("symbol", std::move(symbols));
    builder.add_timestamp("date", std::move(dates));
    builder.add_double("max_percent_bar_consumed", std::move(consumptions));
    return builder.finish();
}

dataframe serialize_daily_txn_bars(const std::vector<daily_txn_bar>& entries) {
    frame_builder builder(ordinal_index(entries.size()));
    std::vector<timestamp> dates;
    std::vector<std::string> symbols;
    std::vector<double> amounts;
    std::vector<double> prices;
    std::vector<double> volumes;
    dates.reserve(entries.size());
    symbols.reserve(entries.size());
    amounts.reserve(entries.size());
    prices.reserve(entries.size());
    volumes.reserve(entries.size());
    for (const auto& entry : entries) {
        dates.push_back(entry.date);
        symbols.push_back(entry.symbol);
        amounts.push_back(entry.amount);
        prices.push_back(entry.price);
        volumes.push_back(entry.volume);
    }
    builder.add_timestamp("date", std::move(dates));
    builder.add_string("symbol", std::move(symbols));
    builder.add_double("amount", std::move(amounts));
    builder.add_double("price", std::move(prices));
    builder.add_double("volume", std::move(volumes));
    return builder.finish();
}


}  // namespace

void append_portfolio_positions_operations(
    std::vector<operation_spec>& operations) {
    // ---------------------------------------------------------------- portfolio
    operations.push_back(make_spec(
        "portfolio.capacity.assess_liquidity",
        "fincore.portfolio.capacity.assess_liquidity", "assess_liquidity",
        R"({"required":{"positions":"dataframe","transactions":"portfolio_transactions","prices":"dataframe","volumes":"dataframe"},"optional":{"max_bar_consumption":"double","capital_base":"double","mean_volume_window":"integer","last_n_days":"integer"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            capacity_config config;
            config.max_bar_consumption =
                optional_number(inputs, "max_bar_consumption",
                                config.max_bar_consumption);
            config.capital_base = optional_number(inputs, "capital_base",
                                                  config.capital_base);
            config.mean_volume_window =
                optional_size(inputs, "mean_volume_window",
                              config.mean_volume_window);
            config.last_n_days =
                optional_size_value(inputs, "last_n_days");
            const auto trades =
                trade_records(require_transactions(inputs, "transactions"));
            return runtime_value(serialize_capacity_assessment(
                assess_liquidity(require_frame(inputs, "positions"), trades,
                                 require_frame(inputs, "prices"),
                                 require_frame(inputs, "volumes"), config)));
        }));

    operations.push_back(make_spec(
        "portfolio.positions.compute_cap_exposures",
        "fincore.portfolio.positions.compute_cap_exposures",
        "compute_cap_exposures",
        R"({"required":{"positions":"dataframe","caps":"dataframe"},"optional":{"cash_column_name":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_exposure_bundle(
                compute_cap_exposures(
                    require_frame(inputs, "positions"),
                    require_frame(inputs, "caps"),
                    optional_string(inputs, "cash_column_name", "cash"))));
        }));

    operations.push_back(make_spec(
        "portfolio.positions.compute_sector_exposures",
        "fincore.portfolio.positions.compute_sector_exposures",
        "compute_sector_exposures",
        R"({"required":{"positions":"dataframe","sectors":"dataframe"},"optional":{"sector_dict":"dataframe","cash_column_name":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto* mapping = optional_frame(inputs, "sector_dict");
            auto definitions = mapping == nullptr
                                   ? default_sector_definitions()
                                   : sector_definitions_from(*mapping);
            return runtime_value(serialize_exposure_bundle(
                compute_sector_exposures(
                    require_frame(inputs, "positions"),
                    require_frame(inputs, "sectors"), definitions,
                    optional_string(inputs, "cash_column_name", "cash"))));
        }));

    operations.push_back(make_spec(
        "portfolio.positions.compute_style_factor_exposures",
        "fincore.portfolio.positions.compute_style_factor_exposures",
        "compute_style_factor_exposures",
        R"({"required":{"positions":"dataframe","risk_factor":"dataframe"},"optional":{"cash_column_name":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(compute_style_factor_exposures(
                require_frame(inputs, "positions"),
                require_frame(inputs, "risk_factor"),
                optional_string(inputs, "cash_column_name", "cash")));
        }));

    operations.push_back(make_spec(
        "portfolio.positions.compute_volume_exposures",
        "fincore.portfolio.positions.compute_volume_exposures",
        "compute_volume_exposures",
        R"({"required":{"shares_held":"dataframe","volumes":"dataframe","percentile":"double"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_exposure_bundle(
                compute_volume_exposures(
                    require_frame(inputs, "shares_held"),
                    require_frame(inputs, "volumes"),
                    require_number(inputs, "percentile"))));
        }));

    const auto stack_positions_callable = [](const runtime_inputs& inputs) {
        const auto records = stack_positions(
            require_frame(inputs, "positions"),
            optional_bool(inputs, "pos_in_dollars", true),
            optional_string(inputs, "cash_column_name", "cash"));
        frame_builder builder(ordinal_index(records.size()));
        std::vector<timestamp> dates;
        std::vector<std::string> symbols;
        std::vector<double> values;
        dates.reserve(records.size());
        symbols.reserve(records.size());
        values.reserve(records.size());
        for (const auto& record : records) {
            dates.push_back(record.date);
            symbols.push_back(record.symbol);
            values.push_back(record.value);
        }
        builder.add_timestamp("date", std::move(dates));
        builder.add_string("symbol", std::move(symbols));
        builder.add_double("value", std::move(values));
        return runtime_value(builder.finish());
    };

    operations.push_back(make_spec(
        "portfolio.positions.extract_pos",
        "fincore.portfolio.positions.extract_pos", "stack_positions",
        R"({"required":{"positions":"dataframe"},"optional":{"pos_in_dollars":"boolean","cash_column_name":"string"}})",
        true, std::string{no_rng}, stack_positions_callable));

    operations.push_back(make_spec(
        "portfolio.positions.get_long_short_notional",
        "fincore.portfolio.positions.get_long_short_notional",
        "get_long_short_notional",
        R"({"required":{"positions":"dataframe"},"optional":{"cash_column_name":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const std::string positions_name = "positions";
            const auto& positions = require_frame(inputs, positions_name);
            const auto result = get_long_short_notional(
                positions,
                optional_string(inputs, "cash_column_name", "cash"));
            frame_builder builder(positions.get_index());
            builder.add_double("long", result.first);
            builder.add_double("short", result.second);
            return runtime_value(builder.finish());
        }));

    operations.push_back(make_spec(
        "portfolio.positions.get_long_short_pos",
        "fincore.portfolio.positions.get_long_short_pos",
        "get_long_short_pos",
        R"({"required":{"positions":"dataframe"},"optional":{"cash_column_name":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(get_long_short_pos(
                require_frame(inputs, "positions"),
                optional_string(inputs, "cash_column_name", "cash")));
        }));

    operations.push_back(make_spec(
        "portfolio.positions.get_max_median_position_concentration",
        "fincore.portfolio.positions.get_max_median_position_concentration",
        "get_max_median_position_concentration",
        R"({"required":{"positions":"dataframe"},"optional":{"cash_column_name":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(get_max_median_position_concentration(
                require_frame(inputs, "positions"),
                optional_string(inputs, "cash_column_name", "cash")));
        }));

    operations.push_back(make_spec(
        "portfolio.positions.get_percent_alloc",
        "fincore.portfolio.positions.get_percent_alloc", "get_percent_alloc",
        R"({"required":{"positions":"dataframe"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(
                get_percent_alloc(require_frame(inputs, "positions")));
        }));

    operations.push_back(make_spec(
        "portfolio.positions.get_sector_exposures",
        "fincore.portfolio.positions.get_sector_exposures",
        "get_sector_exposures",
        R"({"required":{"positions":"dataframe","symbol_sector_map":"dataframe"},"optional":{"cash_column_name":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto assignments = sector_assignments_from(
                require_frame(inputs, "symbol_sector_map"));
            return runtime_value(get_sector_exposures(
                require_frame(inputs, "positions"), assignments,
                optional_string(inputs, "cash_column_name", "cash")));
        }));

    operations.push_back(make_spec(
        "portfolio.positions.get_top_long_short_abs",
        "fincore.portfolio.positions.get_top_long_short_abs",
        "get_top_long_short_abs",
        R"({"required":{"positions":"dataframe"},"optional":{"top":"integer","cash_column_name":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_top_positions(
                get_top_long_short_abs(
                    require_frame(inputs, "positions"),
                    optional_size(inputs, "top", 10U),
                    optional_string(inputs, "cash_column_name", "cash"))));
        }));

    operations.push_back(make_spec(
        "portfolio.positions.gross_lev",
        "fincore.portfolio.positions.gross_lev", "gross_lev",
        R"({"required":{"positions":"dataframe"},"optional":{"cash_column_name":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(gross_lev(
                require_frame(inputs, "positions"),
                optional_string(inputs, "cash_column_name", "cash")));
        }));

    operations.push_back(make_spec(
        "portfolio.positions.stack_positions",
        "fincore.portfolio.positions.stack_positions", "stack_positions",
        R"({"required":{"positions":"dataframe"},"optional":{"pos_in_dollars":"boolean","cash_column_name":"string"}})",
        true, std::string{no_rng}, stack_positions_callable));

}

void append_portfolio_transactions_operations(
    std::vector<operation_spec>& operations) {
    operations.push_back(make_spec(
        "portfolio.transactions.adjust_returns_for_slippage",
        "fincore.portfolio.transactions.adjust_returns_for_slippage",
        "adjust_returns_for_slippage",
        R"({"required":{"returns":"dataframe","positions":"dataframe","transactions":"portfolio_transactions","slippage_bps":"double"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto frame = transaction_frame(
                require_transactions(inputs, "transactions"));
            return runtime_value(adjust_returns_for_slippage(
                require_frame(inputs, "returns"),
                require_frame(inputs, "positions"), frame,
                require_number(inputs, "slippage_bps")));
        }));

    operations.push_back(make_spec(
        "portfolio.transactions.apply_slippage_penalty",
        "fincore.portfolio.transactions.apply_slippage_penalty",
        "apply_slippage_penalty",
        R"({"required":{"returns":"dataframe","transactions_with_bar_data":"dataframe","simulate_starting_capital":"double","backtest_starting_capital":"double"},"optional":{"impact":"double"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(apply_slippage_penalty(
                require_frame(inputs, "returns"),
                require_frame(inputs, "transactions_with_bar_data"),
                require_number(inputs, "simulate_starting_capital"),
                require_number(inputs, "backtest_starting_capital"),
                optional_number(inputs, "impact", 0.1)));
        }));

    operations.push_back(make_spec(
        "portfolio.transactions.daily_txns_with_bar_data",
        "fincore.portfolio.transactions.daily_txns_with_bar_data",
        "daily_txns_with_bar_data",
        R"({"required":{"transactions":"portfolio_transactions","prices":"dataframe","volumes":"dataframe"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto trades =
                trade_records(require_transactions(inputs, "transactions"));
            return runtime_value(serialize_daily_txn_bars(
                daily_txns_with_bar_data(trades,
                                         require_frame(inputs, "prices"),
                                         require_frame(inputs, "volumes"))));
        }));

    const auto days_to_liquidate_callable = [](const runtime_inputs& inputs) {
        return runtime_value(days_to_liquidate_positions(
            require_frame(inputs, "positions"),
            require_frame(inputs, "prices"),
            require_frame(inputs, "volumes"),
            optional_number(inputs, "max_bar_consumption", 0.2),
            optional_number(inputs, "capital_base", 1'000'000.0),
            optional_size(inputs, "mean_volume_window", 5U)));
    };

    operations.push_back(make_spec(
        "portfolio.transactions.days_to_liquidate_positions",
        "fincore.portfolio.transactions.days_to_liquidate_positions",
        "days_to_liquidate_positions",
        R"({"required":{"positions":"dataframe","prices":"dataframe","volumes":"dataframe"},"optional":{"max_bar_consumption":"double","capital_base":"double","mean_volume_window":"integer"}})",
        true, std::string{no_rng}, days_to_liquidate_callable));

    operations.push_back(make_spec(
        "portfolio.transactions.get_low_liquidity_transactions",
        "fincore.portfolio.transactions.get_low_liquidity_transactions",
        "get_low_liquidity_transactions",
        R"({"required":{"transactions":"portfolio_transactions","prices":"dataframe","volumes":"dataframe"},"optional":{"last_n_days":"integer"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto trades =
                trade_records(require_transactions(inputs, "transactions"));
            return runtime_value(serialize_transaction_liquidity(
                get_low_liquidity_transactions(
                    trades, require_frame(inputs, "prices"),
                    require_frame(inputs, "volumes"),
                    optional_size_value(inputs, "last_n_days"))));
        }));

    operations.push_back(make_spec(
        "portfolio.transactions.get_max_days_to_liquidate_by_ticker",
        "fincore.portfolio.transactions.get_max_days_to_liquidate_by_ticker",
        "get_max_days_to_liquidate_by_ticker",
        R"({"required":{"positions":"dataframe","prices":"dataframe","volumes":"dataframe"},"optional":{"max_bar_consumption":"double","capital_base":"double","mean_volume_window":"integer","last_n_days":"integer"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_ticker_liquidity(
                get_max_days_to_liquidate_by_ticker(
                    require_frame(inputs, "positions"),
                    require_frame(inputs, "prices"),
                    require_frame(inputs, "volumes"),
                    optional_number(inputs, "max_bar_consumption", 0.2),
                    optional_number(inputs, "capital_base", 1'000'000.0),
                    optional_size(inputs, "mean_volume_window", 5U),
                    optional_size_value(inputs, "last_n_days"))));
        }));

    operations.push_back(make_spec(
        "portfolio.transactions.get_turnover",
        "fincore.portfolio.transactions.get_turnover", "get_turnover",
        R"({"required":{"positions":"dataframe","transactions":"portfolio_transactions"},"optional":{"denominator":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto frame = transaction_frame(
                require_transactions(inputs, "transactions"));
            return runtime_value(get_turnover(
                require_frame(inputs, "positions"), frame,
                parse_turnover_denominator(
                    optional_string(inputs, "denominator", "AGB"))));
        }));

    operations.push_back(make_spec(
        "portfolio.transactions.get_txn_vol",
        "fincore.portfolio.transactions.get_txn_vol", "get_txn_vol",
        R"({"required":{"transactions":"portfolio_transactions"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto frame = transaction_frame(
                require_transactions(inputs, "transactions"));
            return runtime_value(get_txn_vol(frame));
        }));

}

void append_portfolio_trailing_operations(
    std::vector<operation_spec>& operations) {
    operations.push_back(make_spec(
        "portfolio.transactions.map_transaction",
        "fincore.portfolio.transactions.map_transaction", "map_transaction",
        R"({"required":{"transaction":"portfolio_transactions"}})", true,
        std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto transactions =
                require_transactions(inputs, "transaction");
            if (transactions.size() != 1U) {
                throw input_error{
                    "map_transaction expects exactly one transaction"};
            }
            return runtime_value(std::vector<portfolio_transaction>{
                map_transaction(transactions.front())});
        }));
    operations.push_back(make_spec(
        "portfolio.transactions.make_transaction_frame",
        "fincore.portfolio.transactions.make_transaction_frame",
        "make_transaction_frame",
        R"({"required":{"transactions":"portfolio_transactions"}})", true,
        std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(make_transaction_frame(
                require_transactions(inputs, "transactions")));
        }));

}

}  // namespace fincore::runtime_portfolio_internal

namespace fincore {

std::vector<operation_spec> portfolio_risk_simulation_operations() {
    std::vector<operation_spec> operations;
    operations.reserve(58U);
    runtime_portfolio_internal::append_portfolio_positions_operations(
        operations);
    runtime_portfolio_internal::append_portfolio_round_trips_operations(
        operations);
    runtime_portfolio_internal::append_portfolio_transactions_operations(
        operations);
    runtime_portfolio_internal::append_risk_operations(operations);
    runtime_portfolio_internal::append_simulation_operations(operations);
    runtime_portfolio_internal::append_portfolio_trailing_operations(
        operations);
    return operations;
}

}  // namespace fincore
