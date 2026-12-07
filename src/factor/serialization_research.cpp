#include <fincore/factor/serialization.hpp>

#include <fincore/detail/digest.hpp>
#include <fincore/detail/json.hpp>
#include <fincore/data/snapshots.hpp>
#include <fincore/error.hpp>
#include <fincore/factor/research.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fincore {

namespace {

constexpr const char* research_result_tables[] = {
    "signals",     "labels",      "ic",          "ic_summary",
    "quantile_returns", "turnover", "spreads",  "stability",
    "correlation", "comparisons", "coverage",   "diagnostics"};

factor_value cell(const double value) {
    return std::isfinite(value) ? factor_value{value} : factor_value{};
}

factor_value cell(const timestamp value) { return factor_value{value}; }

factor_value cell(const std::string& value) { return factor_value{value}; }

factor_value cell(const std::size_t value) {
    return factor_value{static_cast<std::int64_t>(value)};
}

void append_manifest(factor_value::object_type& object,
                     const std::map<std::string, std::string>& manifest) {
    factor_value::object_type entries;
    for (const auto& [key, value] : manifest) {
        entries[key] = value;
    }
    object["manifest"] = factor_value{std::move(entries)};
}

research_table make_table(std::string name, std::vector<std::string> columns) {
    research_table table;
    table.name = std::move(name);
    table.columns = std::move(columns);
    return table;
}

research_table signals_table(const research_result& result) {
    research_table table = make_table(
        "signals", {"date", "asset", "factor", "direction", "value",
                    "processed_value", "preprocess", "group"});
    for (const research_signal_row& row : result.signals) {
        table.rows.push_back({cell(row.date), cell(row.asset), cell(row.factor),
                              cell(static_cast<std::int64_t>(row.direction)),
                              cell(row.value), cell(row.processed_value),
                              cell(row.preprocess), cell(row.group)});
    }
    return table;
}

research_table labels_table(const research_result& result) {
    research_table table =
        make_table("labels", {"date", "asset", "period", "value"});
    for (const research_label_row& row : result.labels) {
        table.rows.push_back(
            {cell(row.date), cell(row.asset), cell(row.period), cell(row.value)});
    }
    return table;
}

research_table ic_table(const research_result& result) {
    research_table table = make_table("ic", {"date", "group", "label", "value"});
    const factor_ic_table& ic = result.information_coefficient;
    const std::size_t labels = ic.labels.size();
    const std::size_t rows = labels == 0U ? 0U : ic.values.size() / labels;
    for (std::size_t row = 0; row < rows; ++row) {
        const std::string group =
            row < ic.groups.size() ? ic.groups[row] : std::string{};
        const timestamp date = row < ic.dates.size() ? ic.dates[row] : 0;
        for (std::size_t label = 0; label < labels; ++label) {
            table.rows.push_back(
                {cell(date), cell(group), cell(ic.labels[label]),
                 cell(ic.values[row * labels + label])});
        }
    }
    return table;
}

research_table ic_summary_table(const research_result& result) {
    research_table table = make_table("ic_summary", {"group", "label", "mean"});
    const factor_ic_summary& summary = result.information_coefficient_summary;
    const std::size_t labels = summary.labels.size();
    const std::size_t rows =
        labels == 0U ? 0U : summary.means.size() / labels;
    for (std::size_t row = 0; row < rows; ++row) {
        const std::string group =
            row < summary.groups.size() ? summary.groups[row] : std::string{};
        for (std::size_t label = 0; label < labels; ++label) {
            table.rows.push_back({cell(group), cell(summary.labels[label]),
                                  cell(summary.means[row * labels + label])});
        }
    }
    return table;
}

research_table quantile_returns_table(const research_result& result) {
    research_table table =
        make_table("quantile_returns",
                   {"quantile", "group", "label", "mean", "standard_error"});
    const quantile_return_table& returns = result.quantile_returns;
    const std::size_t labels = returns.labels.size();
    const std::size_t rows = labels == 0U ? 0U : returns.means.size() / labels;
    for (std::size_t row = 0; row < rows; ++row) {
        const std::string group =
            row < returns.groups.size() ? returns.groups[row] : std::string{};
        const int quantile =
            row < returns.quantiles.size() ? returns.quantiles[row] : 0;
        for (std::size_t label = 0; label < labels; ++label) {
            const std::size_t index = row * labels + label;
            table.rows.push_back(
                {cell(static_cast<std::int64_t>(quantile)), cell(group),
                 cell(returns.labels[label]), cell(returns.means[index]),
                 cell(index < returns.standard_errors.size()
                          ? returns.standard_errors[index]
                          : std::numeric_limits<double>::quiet_NaN())});
        }
    }
    return table;
}

research_table series_table(const std::string& name,
                            const std::vector<factor_series_result>& series,
                            const std::vector<int>& lags) {
    research_table table = make_table(name, {"lag", "date", "value"});
    for (std::size_t index = 0; index < series.size(); ++index) {
        const int lag = index < lags.size() ? lags[index]
                                            : static_cast<int>(index) + 1;
        const factor_series_result& values = series[index];
        for (std::size_t row = 0; row < values.dates.size(); ++row) {
            table.rows.push_back(
                {cell(static_cast<std::int64_t>(lag)), cell(values.dates[row]),
                 cell(values.values[row])});
        }
    }
    return table;
}

research_table spread_table(const research_result& result) {
    research_table table = make_table("spreads", {"period", "value"});
    for (std::size_t index = 0; index < result.spread.size(); ++index) {
        table.rows.push_back(
            {cell("period_" + std::to_string(index)), cell(result.spread[index])});
    }
    return table;
}

research_table coverage_table(const research_result& result) {
    research_table table = make_table("coverage", {"period", "value"});
    for (std::size_t index = 0; index < result.coverage.size(); ++index) {
        table.rows.push_back({cell("period_" + std::to_string(index)),
                              cell(result.coverage[index])});
    }
    return table;
}

research_table diagnostics_table(const research_result& result) {
    research_table table = make_table("diagnostics", {"message"});
    for (const std::string& message : result.diagnostics) {
        table.rows.push_back({cell(message)});
    }
    return table;
}

research_table empty_table(const std::string& name,
                           std::vector<std::string> columns) {
    return make_table(name, std::move(columns));
}

}  // namespace

research_table research_result::table(const std::string_view name) const {
    const std::string key(name);
    if (key == "signals") {
        return signals_table(*this);
    }
    if (key == "labels") {
        return labels_table(*this);
    }
    if (key == "ic") {
        return ic_table(*this);
    }
    if (key == "ic_summary") {
        return ic_summary_table(*this);
    }
    if (key == "quantile_returns") {
        return quantile_returns_table(*this);
    }
    if (key == "turnover") {
        return series_table("turnover", turnover, {});
    }
    if (key == "stability") {
        return series_table("stability", stability, stability_lags);
    }
    if (key == "spreads") {
        return spread_table(*this);
    }
    if (key == "coverage") {
        return coverage_table(*this);
    }
    if (key == "diagnostics") {
        return diagnostics_table(*this);
    }
    if (key == "correlation") {
        return empty_table("correlation",
                           {"left", "right", "mean_correlation",
                            "std_correlation", "n_dates"});
    }
    if (key == "comparisons") {
        return empty_table("comparisons",
                           {"comparison", "left", "right", "period", "mean_ic",
                            "icir", "mean_ic_left", "mean_ic_right",
                            "icir_left", "icir_right", "n_dates_left",
                            "n_dates_right"});
    }
    throw research_dataset_error("unknown result table '" + key + "'",
                                 "unknown_result_table",
                                 {{"table", key}});
}

factor_value serializable_value(const research_result& result) {
    factor_value::object_type object;
    object["status"] = result.status;
    object["schema_version"] =
        static_cast<std::int64_t>(result.schema_version);
    append_manifest(object, result.manifest);
    factor_value::object_type tables;
    factor_value::object_type columns;
    for (const char* name : research_result_tables) {
        const research_table table = result.table(name);
        factor_value::array_type rows;
        rows.reserve(table.rows.size());
        for (const std::vector<factor_value>& row : table.rows) {
            factor_value::object_type entry;
            for (std::size_t index = 0;
                 index < table.columns.size() && index < row.size(); ++index) {
                entry[table.columns[index]] = row[index];
            }
            rows.emplace_back(std::move(entry));
        }
        tables[name] = factor_value{std::move(rows)};
        factor_value::array_type column_names;
        column_names.reserve(table.columns.size());
        for (const std::string& column : table.columns) {
            column_names.emplace_back(column);
        }
        columns[name] = factor_value{std::move(column_names)};
    }
    object["tables"] = factor_value{std::move(tables)};
    object["columns"] = factor_value{std::move(columns)};
    return factor_value{std::move(object)};
}

std::string research_result::to_serializable() const {
    return to_json_string(serializable_value(*this));
}

std::string fingerprint_value(const research_result& result) {
    return fingerprint_value(serializable_value(result));
}

// --- Research specification normalization --------------------------------

namespace {

constexpr const char* research_labels[] = {"close_to_close",
                                           "next_open_to_open", "precomputed"};
constexpr const char* research_preprocess_methods[] = {
    "cross_section_rank", "cross_section_zscore", "none"};

void validate_string_tuple(const std::vector<std::string>& values,
                           const std::string& field, bool allow_empty) {
    if (values.empty() && !allow_empty) {
        throw research_config_error(field + " must not be empty",
                                    "spec_field_empty", {{"field", field}});
    }
    std::vector<std::string> seen;
    for (const std::string& value : values) {
        if (value.empty()) {
            throw research_config_error(
                field + " must contain non-empty strings", "spec_field_value",
                {{"field", field}});
        }
        if (std::find(seen.begin(), seen.end(), value) != seen.end()) {
            throw research_config_error(
                field + " must not contain duplicates",
                "spec_field_duplicate", {{"field", field}});
        }
        seen.push_back(value);
    }
}

void validate_int_tuple(const std::vector<int>& values,
                        const std::string& field, bool allow_empty) {
    if (values.empty() && !allow_empty) {
        throw research_config_error(field + " must not be empty",
                                    "spec_field_empty", {{"field", field}});
    }
    std::vector<int> seen;
    for (const int value : values) {
        if (value < 1) {
            throw research_config_error(
                field + " must be at least 1", "spec_field_value",
                {{"field", field}, {"value", std::to_string(value)}});
        }
        if (std::find(seen.begin(), seen.end(), value) != seen.end()) {
            throw research_config_error(
                field + " must not contain duplicates",
                "spec_field_duplicate", {{"field", field}});
        }
        seen.push_back(value);
    }
}

void validate_positive(const int value, const std::string& field) {
    if (value < 1) {
        throw research_config_error(field + " must be at least 1",
                                    "spec_field_value",
                                    {{"field", field},
                                     {"value", std::to_string(value)}});
    }
}

[[maybe_unused]] std::string required_string(const std::optional<std::string>& value,
                            const std::string& field) {
    if (!value.has_value()) {
        throw research_config_error(field + " must be a string",
                                    "spec_field_type", {{"field", field}});
    }
    return *value;
}

}  // namespace

research_evaluation_spec normalize_research_evaluation_spec(
    const research_evaluation_input& values) {
    if (!values.unknown_fields.empty()) {
        std::string fields;
        for (const std::string& field : values.unknown_fields) {
            if (!fields.empty()) {
                fields += ", ";
            }
            fields += field;
        }
        throw research_config_error("unknown research evaluation spec fields",
                                    "unknown_spec_field", {{"fields", fields}});
    }
    if (!values.targets.has_value()) {
        throw research_config_error("targets must be a sequence of strings",
                                    "spec_field_type", {{"field", "targets"}});
    }
    research_evaluation_spec spec;
    spec.targets = *values.targets;
    validate_string_tuple(spec.targets, "targets", false);

    if (!values.start.has_value() || !values.end.has_value()) {
        const std::string field = !values.start.has_value() ? "start" : "end";
        throw research_config_error(field + " must be a timestamp",
                                    "spec_field_type", {{"field", field}});
    }
    spec.start = *values.start;
    spec.end = *values.end;
    if (spec.start > spec.end) {
        throw research_config_error("spec.start must not be after spec.end",
                                    "spec_window", {});
    }
    if (values.snapshot_id.has_value()) {
        spec.snapshot_id = *values.snapshot_id;
    }
    if (values.price_basis.has_value()) {
        spec.price_basis = *values.price_basis;
    }
    if (values.calendar_id.has_value()) {
        spec.calendar_id = *values.calendar_id;
    }
    if (values.frequency.has_value()) {
        spec.frequency = *values.frequency;
    }
    if (values.source_timezone.has_value()) {
        spec.source_timezone = *values.source_timezone;
    }
    if (values.feed_time_kind.has_value()) {
        spec.feed_time_kind = *values.feed_time_kind;
    }
    if (values.periods.has_value()) {
        spec.periods = *values.periods;
    }
    validate_int_tuple(spec.periods, "periods", false);

    if (values.label.has_value()) {
        spec.label = *values.label;
    }
    if (spec.label.empty()) {
        throw research_config_error("label must not be empty",
                                    "spec_field_empty", {{"field", "label"}});
    }
    const bool known_label =
        std::find(std::begin(research_labels), std::end(research_labels),
                  spec.label) != std::end(research_labels);
    if (!known_label) {
        throw research_config_error("unsupported label '" + spec.label + "'",
                                    "unsupported_label",
                                    {{"label", spec.label}});
    }
    if (values.precomputed_entry.has_value()) {
        spec.precomputed_entry = *values.precomputed_entry;
    }
    if (values.preprocess.has_value()) {
        spec.preprocess = *values.preprocess;
    }
    if (std::find(std::begin(research_preprocess_methods),
                  std::end(research_preprocess_methods),
                  spec.preprocess) == std::end(research_preprocess_methods)) {
        throw research_config_error(
            "unsupported preprocess '" + spec.preprocess + "'",
            "unsupported_preprocess", {{"preprocess", spec.preprocess}});
    }
    if (values.quantiles.has_value()) {
        spec.quantiles = *values.quantiles;
    }
    validate_positive(spec.quantiles, "quantiles");
    if (values.min_assets.has_value()) {
        spec.min_assets = *values.min_assets;
    }
    validate_positive(spec.min_assets, "min_assets");
    if (values.min_quantile_assets.has_value()) {
        spec.min_quantile_assets = *values.min_quantile_assets;
    }
    validate_positive(spec.min_quantile_assets, "min_quantile_assets");
    if (values.max_loss.has_value()) {
        spec.max_loss = *values.max_loss;
    }
    if (!std::isfinite(spec.max_loss) || spec.max_loss < 0.0 ||
        spec.max_loss > 1.0) {
        throw research_config_error("max_loss must be between 0 and 1",
                                    "spec_field_value",
                                    {{"field", "max_loss"}});
    }
    if (values.stability_lags.has_value()) {
        spec.stability_lags = *values.stability_lags;
    }
    validate_int_tuple(spec.stability_lags, "stability_lags", true);
    if (values.direction_overrides.has_value()) {
        spec.direction_overrides = *values.direction_overrides;
    }
    for (const auto& [name, direction] : spec.direction_overrides) {
        if (name.empty() || (direction != 1 && direction != -1)) {
            throw research_config_error(
                "direction_overrides values must be +1 or -1",
                "spec_field_value", {{"field", "direction_overrides"}});
        }
    }
    if (values.combinations.has_value()) {
        spec.combinations = *values.combinations;
    }
    for (const auto& [name, weights] : spec.combinations) {
        if (name.empty() || weights.empty()) {
            throw research_config_error(
                "combinations require at least one non-zero weight",
                "spec_field_value", {{"combination", name}});
        }
        bool non_zero = false;
        for (const auto& [factor, weight] : weights) {
            if (factor.empty() || !std::isfinite(weight)) {
                throw research_config_error(
                    "combination weights must be finite numbers",
                    "spec_field_value",
                    {{"combination", name}, {"factor", factor}});
            }
            non_zero = non_zero || weight != 0.0;
        }
        if (!non_zero) {
            throw research_config_error(
                "combinations require at least one non-zero weight",
                "spec_field_value", {{"combination", name}});
        }
    }
    if (values.comparisons.has_value()) {
        spec.comparisons = *values.comparisons;
    }
    for (const auto& [name, pair] : spec.comparisons) {
        if (name.empty() || pair.first.empty() || pair.second.empty()) {
            throw research_config_error("comparison names must be non-empty",
                                        "spec_field_value",
                                        {{"field", "comparisons"}});
        }
        if (pair.first == pair.second) {
            throw research_config_error("comparison sides must be distinct",
                                        "spec_field_value",
                                        {{"comparison", name}});
        }
    }
    if (values.segments.has_value()) {
        spec.segments = *values.segments;
    }
    for (const auto& [name, bounds] : spec.segments) {
        if (name.empty()) {
            throw research_config_error("segment names must be non-empty",
                                        "spec_field_value",
                                        {{"field", "segments"}});
        }
    }
    return spec;
}

research_spec to_research_spec(const research_evaluation_spec& values) {
    research_spec spec;
    spec.targets = values.targets;
    spec.start = values.start;
    spec.end = values.end;
    spec.periods = values.periods;
    spec.quantiles = values.quantiles;
    spec.min_assets = values.min_assets;
    spec.min_quantile_assets = values.min_quantile_assets;
    spec.label = values.label;
    spec.preprocess = values.preprocess;
    spec.max_loss = values.max_loss;
    spec.stability_lags = values.stability_lags;
    spec.direction_overrides = values.direction_overrides;
    spec.segments = values.segments;
    spec.comparisons = values.comparisons;
    spec.combinations = values.combinations;
    spec.snapshot_id = values.snapshot_id;
    spec.price_basis = values.price_basis;
    spec.calendar_id = values.calendar_id;
    spec.frequency = values.frequency;
    return spec;
}

}  // namespace fincore
