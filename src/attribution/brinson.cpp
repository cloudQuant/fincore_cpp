#include <fincore/attribution/brinson.hpp>

#include <fincore/error.hpp>
#include <fincore/errors.hpp>

#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace fincore {
namespace {

struct selected_columns {
    std::vector<std::span<const double>> portfolio_returns;
    std::vector<std::span<const double>> benchmark_returns;
    std::vector<std::span<const double>> portfolio_weights;
    std::vector<std::span<const double>> benchmark_weights;
};

struct output_column {
    std::string name;
    std::vector<double> values;
};

std::vector<std::string> checked_sector_names(
    const std::span<const std::string_view> sector_column_names) {
    if (sector_column_names.empty()) {
        throw input_error{"sector column names must not be empty"};
    }

    std::unordered_set<std::string> seen;
    seen.reserve(sector_column_names.size());
    std::vector<std::string> names;
    names.reserve(sector_column_names.size());
    for (const std::string_view name : sector_column_names) {
        if (name.empty()) {
            throw input_error{"sector column names must not contain an empty name"};
        }
        const std::string owned_name{name};
        if (!seen.insert(owned_name).second) {
            throw input_error{"sector column names must be distinct"};
        }
        names.push_back(owned_name);
    }
    return names;
}

void require_unique_index(const dataframe& frame) {
    std::unordered_set<timestamp> values;
    values.reserve(frame.get_index().size());
    for (const timestamp value : frame.get_index()) {
        if (!values.insert(value).second) {
            throw input_error{"Brinson indexes must not contain duplicates"};
        }
    }
}

void require_matching_index(const dataframe& expected, const dataframe& actual) {
    if (expected.get_index() != actual.get_index()) {
        throw input_error{"Brinson indexes must match exactly"};
    }
}

selected_columns validate_inputs(
    const dataframe& portfolio_returns,
    const dataframe& benchmark_returns,
    const dataframe& portfolio_weights,
    const dataframe& benchmark_weights,
    const std::vector<std::string>& sector_names) {
    require_unique_index(portfolio_returns);
    require_unique_index(benchmark_returns);
    require_unique_index(portfolio_weights);
    require_unique_index(benchmark_weights);
    require_matching_index(portfolio_returns, benchmark_returns);
    require_matching_index(portfolio_returns, portfolio_weights);
    require_matching_index(portfolio_returns, benchmark_weights);

    selected_columns columns;
    columns.portfolio_returns.reserve(sector_names.size());
    columns.benchmark_returns.reserve(sector_names.size());
    columns.portfolio_weights.reserve(sector_names.size());
    columns.benchmark_weights.reserve(sector_names.size());
    for (const std::string& name : sector_names) {
        columns.portfolio_returns.push_back(
            require_double_column(portfolio_returns, name));
        columns.benchmark_returns.push_back(
            require_double_column(benchmark_returns, name));
        columns.portfolio_weights.push_back(
            require_double_column(portfolio_weights, name));
        columns.benchmark_weights.push_back(
            require_double_column(benchmark_weights, name));
    }
    return columns;
}

dataframe make_result_frame(const std::vector<timestamp>& index,
                            std::vector<output_column> columns) {
    dataframe result;
    result.load_index(std::vector<timestamp>{index});
    for (auto& column : columns) {
        result.load_column<double>(column.name.c_str(), std::move(column.values),
                                   hmdf::nan_policy::dont_pad_with_nans);
    }
    return result;
}

double carino_k(const double rp, const double rb) {
    if (rp == rb) {
        return 1.0 / (1.0 + rp);
    }
    return std::log1p((rp - rb) / (1.0 + rb)) / (rp - rb);
}

void require_finite_span(const std::span<const double> values,
                         const char* message) {
    for (const double value : values) {
        if (!std::isfinite(value)) {
            throw input_error{message};
        }
    }
}

void require_carino_return(const double value, const char* message) {
    if (!std::isfinite(value) || value <= -1.0) {
        throw input_error{message};
    }
}

}  // namespace

dataframe brinson_results(
    const dataframe& portfolio_returns,
    const dataframe& benchmark_returns,
    const dataframe& portfolio_weights,
    const dataframe& benchmark_weights,
    const std::span<const std::string_view> sector_column_names) {
    const auto sector_names = checked_sector_names(sector_column_names);
    const auto columns = validate_inputs(
        portfolio_returns, benchmark_returns, portfolio_weights,
        benchmark_weights, sector_names);
    const auto& index = portfolio_returns.get_index();

    std::vector<double> allocation(index.size(), 0.0);
    std::vector<double> selection(index.size(), 0.0);
    std::vector<double> interaction(index.size(), 0.0);
    std::vector<double> total(index.size(), 0.0);
    std::vector<double> portfolio(index.size(), 0.0);
    std::vector<double> benchmark(index.size(), 0.0);
    // Allocation carries the sector's own benchmark return rather than its
    // excess over the total benchmark return, which is the BHB reading rather
    // than the Fachler one. That is what makes the sum below exact: the three
    // terms add to portfolio minus benchmark on every row, because the cross
    // products cancel the doubled weight and return terms.
    for (std::size_t row = 0U; row < index.size(); ++row) {
        for (std::size_t sector = 0U; sector < sector_names.size(); ++sector) {
            const double portfolio_return = columns.portfolio_returns[sector][row];
            const double benchmark_return = columns.benchmark_returns[sector][row];
            const double portfolio_weight = columns.portfolio_weights[sector][row];
            const double benchmark_weight = columns.benchmark_weights[sector][row];
            allocation[row] +=
                (portfolio_weight - benchmark_weight) * benchmark_return;
            selection[row] +=
                benchmark_weight * (portfolio_return - benchmark_return);
            interaction[row] += (portfolio_weight - benchmark_weight) *
                                (portfolio_return - benchmark_return);
            portfolio[row] += portfolio_weight * portfolio_return;
            benchmark[row] += benchmark_weight * benchmark_return;
        }
        total[row] = allocation[row] + selection[row] + interaction[row];
    }

    return make_result_frame(
        index, {{std::string{brinson_allocation_column}, std::move(allocation)},
                {std::string{brinson_selection_column}, std::move(selection)},
                {std::string{brinson_interaction_column}, std::move(interaction)},
                {std::string{brinson_total_column}, std::move(total)},
                {std::string{brinson_portfolio_return_column}, std::move(portfolio)},
                {std::string{brinson_benchmark_return_column}, std::move(benchmark)}});
}

brinson_period_result brinson_attribution(
    const dataframe& portfolio_returns,
    const dataframe& benchmark_returns,
    const dataframe& portfolio_weights,
    const dataframe& benchmark_weights,
    const std::span<const std::string_view> sector_column_names) {
    const dataframe result = brinson_results(
        portfolio_returns, benchmark_returns, portfolio_weights,
        benchmark_weights, sector_column_names);
    if (result.get_index().size() != 1U) {
        throw input_error{"Brinson single-period attribution requires exactly one row"};
    }
    return {result.get_column<double>(brinson_allocation_column.data())[0],
            result.get_column<double>(brinson_selection_column.data())[0],
            result.get_column<double>(brinson_interaction_column.data())[0],
            result.get_column<double>(brinson_total_column.data())[0],
            result.get_column<double>(brinson_portfolio_return_column.data())[0],
            result.get_column<double>(brinson_benchmark_return_column.data())[0]};
}

brinson_cumulative_result brinson_cumulative(
    const dataframe& portfolio_returns,
    const dataframe& benchmark_returns,
    const dataframe& portfolio_weights,
    const dataframe& benchmark_weights,
    const std::span<const std::string_view> sector_column_names) {
    const auto sector_names = checked_sector_names(sector_column_names);
    const auto columns = validate_inputs(
        portfolio_returns, benchmark_returns, portfolio_weights,
        benchmark_weights, sector_names);
    const std::size_t row_count = portfolio_returns.get_index().size();
    if (row_count == 0U) {
        return {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    }

    for (std::size_t sector = 0U; sector < sector_names.size(); ++sector) {
        require_finite_span(columns.portfolio_returns[sector],
                            "portfolio and benchmark returns must be finite");
        require_finite_span(columns.benchmark_returns[sector],
                            "portfolio and benchmark returns must be finite");
        require_finite_span(columns.portfolio_weights[sector],
                            "portfolio and benchmark weights must be finite");
        require_finite_span(columns.benchmark_weights[sector],
                            "portfolio and benchmark weights must be finite");
    }

    std::vector<double> allocation(row_count, 0.0);
    std::vector<double> selection(row_count, 0.0);
    std::vector<double> interaction(row_count, 0.0);
    std::vector<double> portfolio_period(row_count, 0.0);
    std::vector<double> benchmark_period(row_count, 0.0);

    double portfolio_wealth = 1.0;
    double benchmark_wealth = 1.0;
    for (std::size_t row = 0U; row < row_count; ++row) {
        double rp = 0.0;
        double rb = 0.0;
        double alloc = 0.0;
        double sel = 0.0;
        double inter = 0.0;
        for (std::size_t sector = 0U; sector < sector_names.size(); ++sector) {
            const double r_p = columns.portfolio_returns[sector][row];
            const double r_b = columns.benchmark_returns[sector][row];
            const double w_p = columns.portfolio_weights[sector][row];
            const double w_b = columns.benchmark_weights[sector][row];
            const double dw = w_p - w_b;
            const double dr = r_p - r_b;
            rp += w_p * r_p;
            rb += w_b * r_b;
            alloc += dw * r_b;
            sel += w_b * dr;
            inter += dw * dr;
        }
        require_carino_return(
            rp, "portfolio and benchmark period returns must be finite and "
                "greater than -1 for Carino linking");
        require_carino_return(
            rb, "portfolio and benchmark period returns must be finite and "
                "greater than -1 for Carino linking");
        portfolio_period[row] = rp;
        benchmark_period[row] = rb;
        allocation[row] = alloc;
        selection[row] = sel;
        interaction[row] = inter;
        portfolio_wealth *= 1.0 + rp;
        benchmark_wealth *= 1.0 + rb;
    }

    const double portfolio_cum = portfolio_wealth - 1.0;
    const double benchmark_cum = benchmark_wealth - 1.0;
    require_carino_return(
        portfolio_cum,
        "cumulative portfolio and benchmark returns must be finite and greater "
        "than -1 for Carino linking");
    require_carino_return(
        benchmark_cum,
        "cumulative portfolio and benchmark returns must be finite and greater "
        "than -1 for Carino linking");

    const double global_k = carino_k(portfolio_cum, benchmark_cum);
    double alloc_cum = 0.0;
    double sel_cum = 0.0;
    double inter_cum = 0.0;
    for (std::size_t row = 0U; row < row_count; ++row) {
        const double linked_scale =
            carino_k(portfolio_period[row], benchmark_period[row]) / global_k;
        alloc_cum += linked_scale * allocation[row];
        sel_cum += linked_scale * selection[row];
        inter_cum += linked_scale * interaction[row];
    }

    return {alloc_cum,
            sel_cum,
            inter_cum,
            alloc_cum + sel_cum + inter_cum,
            portfolio_cum,
            benchmark_cum};
}

}  // namespace fincore

namespace fincore {
namespace {

std::vector<std::string> double_column_names(const dataframe& frame) {
    std::vector<std::string> names;
    for (const auto& info : frame.get_columns_info<double>()) {
        if (std::get<2>(info) == typeid(double)) {
            names.emplace_back(std::get<0>(info).c_str());
        }
    }
    return names;
}

void require_unique_double_columns(const std::vector<std::string>& columns,
                                   const std::string_view label) {
    std::unordered_set<std::string> seen;
    seen.reserve(columns.size());
    for (const std::string& column : columns) {
        if (!seen.insert(column).second) {
            throw fincore_error{validation_error(
                std::string{label} + " must not contain duplicate columns",
                std::string{label})};
        }
    }
}

void require_unique_facade_index(const dataframe& frame,
                                 const std::string_view label) {
    std::unordered_set<timestamp> seen;
    seen.reserve(frame.get_index().size());
    for (const timestamp ts : frame.get_index()) {
        if (!seen.insert(ts).second) {
            throw fincore_error{validation_error(
                std::string{label} + " index must not contain duplicates",
                std::string{label})};
        }
    }
}

dataframe align_frame_index(const dataframe& frame,
                            const std::vector<timestamp>& target_index,
                            const std::string_view label) {
    const auto columns = double_column_names(frame);
    require_unique_double_columns(columns, label);
    if (frame.get_index() == target_index) {
        return frame;
    }

    const auto& source_index = frame.get_index();
    std::unordered_map<timestamp, std::size_t> row_lookup;
    row_lookup.reserve(source_index.size());
    for (std::size_t row = 0U; row < source_index.size(); ++row) {
        if (!row_lookup.emplace(source_index[row], row).second) {
            throw fincore_error{validation_error(
                std::string{label} +
                    " index must cover returns index without duplicates",
                std::string{label})};
        }
    }

    std::vector<std::size_t> target_rows;
    target_rows.reserve(target_index.size());
    for (const timestamp ts : target_index) {
        const auto found = row_lookup.find(ts);
        if (found == row_lookup.end()) {
            throw fincore_error{validation_error(
                std::string{label} +
                    " index must cover returns index without duplicates",
                std::string{label})};
        }
        target_rows.push_back(found->second);
    }

    dataframe aligned;
    aligned.load_index(std::vector<timestamp>{target_index});
    for (const std::string& column : columns) {
        const auto source_values = require_double_column(frame, column);
        std::vector<double> values;
        values.reserve(target_rows.size());
        for (const std::size_t source_row : target_rows) {
            values.push_back(source_values[source_row]);
        }
        aligned.load_column<double>(column.c_str(), std::move(values),
                                    hmdf::nan_policy::dont_pad_with_nans);
    }
    return aligned;
}

dataframe align_frame_to_reference(
    const dataframe& frame, const std::vector<timestamp>& target_index,
    const std::vector<std::string>& required_columns,
    const std::string_view label) {
    const dataframe index_aligned =
        align_frame_index(frame, target_index, label);
    const auto available = double_column_names(index_aligned);
    const std::unordered_set<std::string> available_set{available.begin(),
                                                        available.end()};
    for (const std::string& column : required_columns) {
        if (!available_set.contains(column)) {
            throw fincore_error{validation_error(
                std::string{label} + " is missing required asset column: " +
                    column,
                std::string{label})};
        }
    }
    return index_aligned;
}

dataframe apply_sector_mapping(
    const dataframe& frame,
    const std::map<std::string, std::vector<std::string>>& mapping,
    const bool sum) {
    dataframe result;
    const auto& index = frame.get_index();
    result.load_index(std::vector<timestamp>{index.begin(), index.end()});
    const auto available = double_column_names(frame);
    const std::unordered_set<std::string> available_set{available.begin(),
                                                        available.end()};
    for (const auto& [sector, assets] : mapping) {
        if (sector.empty()) {
            throw fincore_error{
                validation_error("sector mapping names must not be empty")};
        }
        if (assets.empty()) {
            throw fincore_error{validation_error(
                "sector mapping assets must not be empty", sector)};
        }
        std::vector<double> values(index.size(), 0.0);
        for (const std::string& asset : assets) {
            if (!available_set.contains(asset)) {
                throw fincore_error{validation_error(
                    "sector mapping references missing asset column: " + asset,
                    sector)};
            }
            const auto column = require_double_column(frame, asset);
            if (column.size() != index.size()) {
                throw fincore_error{validation_error(
                    "sector mapping asset column length must match the index",
                    asset)};
            }
            for (std::size_t row = 0U; row < index.size(); ++row) {
                values[row] += column[row];
            }
        }
        if (!sum) {
            const double count = static_cast<double>(assets.size());
            for (double& value : values) {
                value /= count;
            }
        }
        result.load_column<double>(sector.c_str(), std::move(values),
                                   hmdf::nan_policy::dont_pad_with_nans);
    }
    return result;
}

dataframe equal_weights_frame(const std::vector<timestamp>& index,
                              const std::vector<std::string>& columns) {
    if (columns.empty()) {
        throw fincore_error{validation_error(
            "Brinson attribution requires at least one return column")};
    }
    const double weight = 1.0 / static_cast<double>(columns.size());
    dataframe result;
    result.load_index(std::vector<timestamp>{index});
    for (const std::string& column : columns) {
        result.load_column<double>(column.c_str(),
                                   std::vector<double>(index.size(), weight),
                                   hmdf::nan_policy::dont_pad_with_nans);
    }
    return result;
}

}  // namespace

BrinsonAttribution::BrinsonAttribution(
    std::map<std::string, std::vector<std::string>> sector_mapping)
    : sector_mapping_(std::move(sector_mapping)) {}

const std::map<std::string, std::vector<std::string>>&
BrinsonAttribution::sector_mapping() const noexcept {
    return sector_mapping_;
}

dataframe BrinsonAttribution::calculate(
    const dataframe& returns, std::optional<dataframe> benchmark_returns,
    std::optional<dataframe> weights, const std::string_view method) const {
    if (method != "brinson" && method != "brinson_hood") {
        throw fincore_error{validation_error(
            "Unknown attribution method. Use: 'brinson' or 'brinson_hood'.",
            "method", std::string{method})};
    }
    const auto return_columns = double_column_names(returns);
    if (returns.get_index().empty() || return_columns.empty()) {
        throw fincore_error{validation_error(
            "returns must be a non-empty DataFrame with at least one asset "
            "column.",
            "returns")};
    }
    require_unique_double_columns(return_columns, "returns");
    require_unique_facade_index(returns, "returns");

    const auto& base_index = returns.get_index();
    dataframe portfolio = returns;
    std::optional<dataframe> benchmark = std::move(benchmark_returns);
    std::optional<dataframe> portfolio_weights = std::move(weights);
    if (!sector_mapping_.empty()) {
        portfolio = apply_sector_mapping(returns, sector_mapping_, false);
        if (benchmark.has_value()) {
            *benchmark =
                align_frame_index(*benchmark, base_index, "benchmark_returns");
            benchmark =
                apply_sector_mapping(*benchmark, sector_mapping_, false);
        }
        if (portfolio_weights.has_value()) {
            *portfolio_weights =
                align_frame_index(*portfolio_weights, base_index, "weights");
            portfolio_weights =
                apply_sector_mapping(*portfolio_weights, sector_mapping_, true);
        }
    } else {
        if (benchmark.has_value()) {
            benchmark = align_frame_to_reference(
                *benchmark, base_index, return_columns, "benchmark_returns");
        }
        if (portfolio_weights.has_value()) {
            portfolio_weights = align_frame_to_reference(
                *portfolio_weights, base_index, return_columns, "weights");
        }
    }

    // The benchmark leg is always built as an equal-weight book over the same
    // sector columns, and an omitted benchmark copies the portfolio's returns, so
    // the selection term vanishes and only the deviation of the supplied weights
    // from equal weight is attributed.
    if (!benchmark.has_value()) {
        benchmark = portfolio;
    }
    const auto columns = double_column_names(portfolio);
    if (!portfolio_weights.has_value()) {
        portfolio_weights = equal_weights_frame(portfolio.get_index(), columns);
    }
    const dataframe benchmark_weights =
        equal_weights_frame(portfolio.get_index(), columns);

    std::vector<std::string_view> sector_names;
    sector_names.reserve(columns.size());
    for (const std::string& column : columns) {
        sector_names.emplace_back(column);
    }
    return brinson_results(portfolio, *benchmark, *portfolio_weights,
                           benchmark_weights, sector_names);
}

}  // namespace fincore
