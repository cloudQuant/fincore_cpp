#include "operations_factor_internal.hpp"

namespace fincore::runtime_factor_internal {

forward_return_table parse_forward_table(const runtime_inputs& inputs,
                                         const std::string& name) {
    const auto& frame = require_frame(inputs, name);
    forward_return_table table;
    table.dates = frame_dates(frame);
    const auto& assets = require_string_column(frame, "asset");
    if (assets.size() != table.dates.size()) {
        throw input_error{"forward-return asset column must match rows: " +
                          name};
    }
    table.assets.assign(assets.begin(), assets.end());
    for (const auto& info : frame.get_columns_info<double>()) {
        const std::string label{std::get<0>(info).c_str()};
        table.labels.push_back(label);
        const auto& values = require_double_column(frame, label);
        table.values.emplace_back(values.begin(), values.end());
    }
    return table;
}

std::vector<pit_point> parse_pit_points(const runtime_inputs& inputs,
                                        const std::string& name) {
    const auto& frame = require_frame(inputs, name);
    const auto as_of = int64_values(frame, "as_of");
    const auto known_at = int64_values(frame, "known_at");
    const auto effective_from = int64_values(frame, "effective_from");
    const auto values = double_values(frame, "value");
    if (as_of.size() != known_at.size() ||
        as_of.size() != effective_from.size() ||
        as_of.size() != values.size()) {
        throw input_error{"PIT point columns must align: " + name};
    }
    std::vector<pit_point> points;
    points.reserve(as_of.size());
    for (std::size_t row = 0U; row < as_of.size(); ++row) {
        pit_point point;
        point.as_of = as_of[row];
        point.known_at = known_at[row];
        point.effective_from = effective_from[row];
        point.value = values[row];
        points.push_back(point);
    }
    return points;
}

std::vector<pit_observation>
parse_pit_observations(const runtime_inputs& inputs,
                       const std::string& name) {
    const auto& frame = require_frame(inputs, name);
    const auto& assets = require_string_column(frame, "asset");
    const auto as_of = int64_values(frame, "as_of");
    const auto known_at = int64_values(frame, "known_at");
    const auto effective_from = int64_values(frame, "effective_from");
    const auto values = double_values(frame, "value");
    std::vector<bool> in_universe(assets.size(), true);
    if (frame.has_column("in_universe")) {
        if (!has_column_of_type(frame, "in_universe",
                                std::type_index(typeid(bool)))) {
            throw input_error{"in_universe must be a boolean column"};
        }
        const auto& column = frame.get_column<bool>("in_universe");
        in_universe.assign(column.begin(), column.end());
    }
    if (as_of.size() != assets.size() || known_at.size() != assets.size() ||
        effective_from.size() != assets.size() ||
        values.size() != assets.size() ||
        in_universe.size() != assets.size()) {
        throw input_error{"PIT observation columns must align: " + name};
    }
    std::vector<pit_observation> observations;
    observations.reserve(assets.size());
    for (std::size_t row = 0U; row < assets.size(); ++row) {
        pit_point point;
        point.as_of = as_of[row];
        point.known_at = known_at[row];
        point.effective_from = effective_from[row];
        point.value = values[row];
        observations.push_back({assets[row], point, in_universe[row]});
    }
    return observations;
}

// ---------------------------------------------------------------------------
// DataFrame projections for native record types.
// ---------------------------------------------------------------------------

dataframe series_frame(const factor_series_result& result) {
    auto frame = make_frame(result.dates);
    add_double_column(frame, "value", result.values);
    return frame;
}

dataframe factor_series_frame(const factor_series& series) {
    if (series.assets.empty()) {
        return series_frame({series.dates, series.values});
    }
    auto frame = make_frame(ordinal_index(series.dates.size()));
    add_int64_column(frame, "date", series.dates);
    add_string_column(frame, "asset", series.assets);
    add_double_column(frame, "value", series.values);
    return frame;
}

dataframe weights_frame(const std::vector<factor_weight_row>& rows) {
    auto frame = make_frame(ordinal_index(rows.size()));
    std::vector<timestamp> dates;
    std::vector<std::string> assets;
    std::vector<double> weights;
    dates.reserve(rows.size());
    assets.reserve(rows.size());
    weights.reserve(rows.size());
    for (const auto& row : rows) {
        dates.push_back(row.date);
        assets.push_back(row.asset);
        weights.push_back(row.weight);
    }
    add_int64_column(frame, "date", std::move(dates));
    add_string_column(frame, "asset", std::move(assets));
    add_double_column(frame, "weight", std::move(weights));
    return frame;
}

dataframe prepared_frame(const prepared_factor_data& data,
                         const std::string& horizon) {
    auto frame = make_frame(ordinal_index(data.rows.size()));
    if (!horizon.empty()) {
        add_string_column(frame, "horizon",
                          std::vector<std::string>(data.rows.size(), horizon));
    }
    std::vector<timestamp> dates;
    std::vector<std::string> assets;
    std::vector<int> quantiles;
    std::vector<std::string> groups;
    std::vector<double> factors;
    std::vector<std::vector<double>> forwards(data.forward_labels.size());
    bool has_groups = false;
    dates.reserve(data.rows.size());
    assets.reserve(data.rows.size());
    quantiles.reserve(data.rows.size());
    groups.reserve(data.rows.size());
    factors.reserve(data.rows.size());
    for (const auto& row : data.rows) {
        dates.push_back(row.date);
        assets.push_back(row.asset);
        quantiles.push_back(row.quantile);
        groups.push_back(row.group);
        factors.push_back(row.factor);
        has_groups = has_groups || row.has_group;
        for (std::size_t label = 0U; label < data.forward_labels.size();
             ++label) {
            forwards[label].push_back(label < row.forward_returns.size()
                                          ? row.forward_returns[label]
                                          : std::numeric_limits<double>::quiet_NaN());
        }
    }
    add_int64_column(frame, "date", std::move(dates));
    add_string_column(frame, "asset", std::move(assets));
    add_int_column(frame, "quantile", std::move(quantiles));
    if (has_groups) {
        add_string_column(frame, "group", std::move(groups));
    }
    add_double_column(frame, "factor", std::move(factors));
    for (std::size_t label = 0U; label < data.forward_labels.size(); ++label) {
        add_double_column(frame, data.forward_labels[label],
                          std::move(forwards[label]));
    }
    add_int64_column(frame, "loss_input_count",
                     std::vector<std::int64_t>(
                         data.rows.size(),
                         static_cast<std::int64_t>(data.loss_report.input_count)));
    add_int64_column(
        frame, "loss_finite_factor_count",
        std::vector<std::int64_t>(
            data.rows.size(),
            static_cast<std::int64_t>(data.loss_report.finite_factor_count)));
    add_int64_column(
        frame, "loss_forward_returns_count",
        std::vector<std::int64_t>(
            data.rows.size(),
            static_cast<std::int64_t>(data.loss_report.forward_returns_count)));
    add_int64_column(
        frame, "loss_binning_count",
        std::vector<std::int64_t>(
            data.rows.size(),
            static_cast<std::int64_t>(data.loss_report.binning_count)));
    add_double_column(
        frame, "loss_factor_input_loss",
        std::vector<double>(data.rows.size(),
                            data.loss_report.factor_input_loss));
    add_double_column(
        frame, "loss_forward_returns_loss",
        std::vector<double>(data.rows.size(),
                            data.loss_report.forward_returns_loss));
    add_double_column(frame, "loss_binning_loss",
                      std::vector<double>(data.rows.size(),
                                          data.loss_report.binning_loss));
    add_double_column(frame, "loss_total_loss",
                      std::vector<double>(data.rows.size(),
                                          data.loss_report.total_loss));
    return frame;
}

dataframe forward_table_frame(const forward_return_table& table) {
    auto frame = make_frame(table.dates);
    add_string_column(frame, "asset", table.assets);
    for (std::size_t label = 0U; label < table.labels.size(); ++label) {
        add_double_column(frame, table.labels[label], table.values[label]);
    }
    return frame;
}

dataframe ic_table_frame(const factor_ic_table& table) {
    auto frame = make_frame(ordinal_index(table.dates.size()));
    std::vector<timestamp> dates;
    std::vector<std::string> groups;
    std::vector<std::string> labels;
    std::vector<double> values;
    std::vector<std::string> group_values;
    const bool has_groups = !table.groups.empty();
    for (std::size_t row = 0U; row < table.dates.size(); ++row) {
        for (std::size_t label = 0U; label < table.labels.size(); ++label) {
            dates.push_back(table.dates[row]);
            labels.push_back(table.labels[label]);
            values.push_back(table.values[row * table.labels.size() + label]);
            if (has_groups) {
                group_values.push_back(table.groups[row]);
            }
        }
    }
    add_int64_column(frame, "date", std::move(dates));
    if (has_groups) {
        add_string_column(frame, "group", std::move(group_values));
    }
    add_string_column(frame, "label", std::move(labels));
    add_double_column(frame, "value", std::move(values));
    return frame;
}

dataframe ic_summary_frame(const factor_ic_summary& summary) {
    auto frame = make_frame(ordinal_index(summary.means.size()));
    std::vector<std::string> labels;
    std::vector<double> means;
    std::vector<std::string> groups;
    const bool has_groups = !summary.groups.empty();
    if (has_groups) {
        for (std::size_t group = 0U; group < summary.groups.size(); ++group) {
            for (std::size_t label = 0U; label < summary.labels.size();
                 ++label) {
                groups.push_back(summary.groups[group]);
                labels.push_back(summary.labels[label]);
                means.push_back(
                    summary.means[group * summary.labels.size() + label]);
            }
        }
    } else {
        for (std::size_t label = 0U; label < summary.labels.size();
             ++label) {
            labels.push_back(summary.labels[label]);
            means.push_back(summary.means[label]);
        }
    }
    if (has_groups) {
        add_string_column(frame, "group", std::move(groups));
    }
    add_string_column(frame, "label", std::move(labels));
    add_double_column(frame, "mean", std::move(means));
    return frame;
}

dataframe quantile_spread_frame(const quantile_spread_result& result) {
    auto frame = make_frame(ordinal_index(result.labels.size()));
    if (!result.groups.empty()) {
        add_string_column(frame, "group", result.groups);
    }
    add_string_column(frame, "label", result.labels);
    add_double_column(frame, "spread", result.spreads);
    add_double_column(frame, "standard_error", result.standard_errors);
    return frame;
}

dataframe quantile_return_frame(const quantile_return_table& table) {
    auto frame = make_frame(ordinal_index(
        table.quantiles.size() * table.labels.size()));
    std::vector<int> quantiles;
    std::vector<std::string> groups;
    std::vector<std::string> labels;
    std::vector<double> means;
    std::vector<double> standard_errors;
    const bool has_groups = !table.groups.empty();
    for (std::size_t row = 0U; row < table.quantiles.size(); ++row) {
        for (std::size_t label = 0U; label < table.labels.size(); ++label) {
            quantiles.push_back(table.quantiles[row]);
            if (has_groups) {
                groups.push_back(table.groups[row]);
            }
            labels.push_back(table.labels[label]);
            means.push_back(table.means[row * table.labels.size() + label]);
            standard_errors.push_back(
                table.standard_errors[row * table.labels.size() + label]);
        }
    }
    add_int_column(frame, "quantile", std::move(quantiles));
    if (has_groups) {
        add_string_column(frame, "group", std::move(groups));
    }
    add_string_column(frame, "label", std::move(labels));
    add_double_column(frame, "mean", std::move(means));
    add_double_column(frame, "standard_error", std::move(standard_errors));
    return frame;
}

dataframe quantile_date_frame(const quantile_date_return_table& table) {
    const std::size_t rows = table.dates.size() * table.quantiles.size() *
                             table.labels.size();
    auto frame = make_frame(ordinal_index(rows));
    std::vector<timestamp> dates;
    std::vector<int> quantiles;
    std::vector<std::string> groups;
    std::vector<std::string> labels;
    std::vector<double> means;
    std::vector<double> standard_errors;
    const bool has_groups = !table.groups.empty();
    const std::size_t stride = table.quantiles.size() * table.labels.size();
    for (std::size_t date = 0U; date < table.dates.size(); ++date) {
        for (std::size_t quantile = 0U; quantile < table.quantiles.size();
             ++quantile) {
            for (std::size_t label = 0U; label < table.labels.size();
                 ++label) {
                dates.push_back(table.dates[date]);
                quantiles.push_back(table.quantiles[quantile]);
                if (has_groups) {
                    groups.push_back(table.groups[date]);
                }
                labels.push_back(table.labels[label]);
                means.push_back(table.means[date * stride +
                                            quantile * table.labels.size() +
                                            label]);
                standard_errors.push_back(
                    table.standard_errors[date * stride +
                                          quantile * table.labels.size() +
                                          label]);
            }
        }
    }
    add_int64_column(frame, "date", std::move(dates));
    add_int_column(frame, "quantile", std::move(quantiles));
    if (has_groups) {
        add_string_column(frame, "group", std::move(groups));
    }
    add_string_column(frame, "label", std::move(labels));
    add_double_column(frame, "mean", std::move(means));
    add_double_column(frame, "standard_error", std::move(standard_errors));
    return frame;
}

dataframe alpha_beta_frame(
    const std::vector<factor_alpha_beta_row>& rows) {
    auto frame = make_frame(ordinal_index(rows.size()));
    std::vector<std::string> labels;
    std::vector<double> alphas;
    std::vector<double> betas;
    for (const auto& row : rows) {
        labels.push_back(row.label);
        alphas.push_back(row.annual_alpha);
        betas.push_back(row.beta);
    }
    add_string_column(frame, "label", std::move(labels));
    add_double_column(frame, "annual_alpha", std::move(alphas));
    add_double_column(frame, "beta", std::move(betas));
    return frame;
}

dataframe event_window_frame(const event_window_result& result) {
    auto frame = make_frame(ordinal_index(result.cells.size()));
    std::vector<int> offsets;
    std::vector<timestamp> dates;
    std::vector<std::string> assets;
    std::vector<double> values;
    for (const auto& cell : result.cells) {
        offsets.push_back(cell.offset);
        dates.push_back(cell.event_date);
        assets.push_back(cell.asset);
        values.push_back(cell.value);
    }
    add_int_column(frame, "offset", std::move(offsets));
    add_int64_column(frame, "event_date", std::move(dates));
    add_string_column(frame, "asset", std::move(assets));
    add_double_column(frame, "value", std::move(values));
    return frame;
}

dataframe quantile_event_frame(
    const std::vector<quantile_event_statistics>& statistics) {
    std::size_t rows = 0U;
    for (const auto& item : statistics) {
        rows += item.offsets.size();
    }
    auto frame = make_frame(ordinal_index(rows));
    std::vector<int> quantiles;
    std::vector<int> offsets;
    std::vector<double> means;
    std::vector<double> deviations;
    for (const auto& item : statistics) {
        for (std::size_t offset = 0U; offset < item.offsets.size();
             ++offset) {
            quantiles.push_back(item.quantile);
            offsets.push_back(item.offsets[offset]);
            means.push_back(item.means.empty()
                                ? std::numeric_limits<double>::quiet_NaN()
                                : item.means[offset]);
            deviations.push_back(
                item.standard_deviations.size() > offset
                    ? item.standard_deviations[offset]
                    : std::numeric_limits<double>::quiet_NaN());
        }
    }
    add_int_column(frame, "quantile", std::move(quantiles));
    add_int_column(frame, "offset", std::move(offsets));
    add_double_column(frame, "mean", std::move(means));
    add_double_column(frame, "standard_deviation", std::move(deviations));
    return frame;
}

dataframe fdr_frame(const fdr_result& result) {
    auto frame = make_frame(ordinal_index(result.p_values.size()));
    std::vector<double> adjusted = result.adjusted_p_values;
    std::vector<bool> rejected = result.rejected;
    std::vector<double> alpha(result.p_values.size(), result.alpha);
    add_double_column(frame, "p_value", result.p_values);
    add_double_column(frame, "adjusted_p_value", std::move(adjusted));
    add_bool_column(frame, "rejected", std::move(rejected));
    add_double_column(frame, "alpha", std::move(alpha));
    return frame;
}

dataframe ic_interval_frame(const ic_interval& interval) {
    auto frame = make_frame(std::vector<timestamp>{0});
    add_double_column(frame, "lower", {interval.lower});
    add_double_column(frame, "upper", {interval.upper});
    return frame;
}

dataframe fama_macbeth_frame(const fama_macbeth_result& result) {
    auto frame = make_frame(std::vector<timestamp>{0});
    add_double_column(frame, "intercept_mean", {result.intercept.mean});
    add_double_column(frame, "intercept_std_error",
                      {result.intercept.std_error});
    add_double_column(frame, "intercept_t_stat", {result.intercept.t_stat});
    add_double_column(frame, "exposure_mean", {result.exposure.mean});
    add_double_column(frame, "exposure_std_error",
                      {result.exposure.std_error});
    add_double_column(frame, "exposure_t_stat", {result.exposure.t_stat});
    add_int64_column(
        frame, "n_cross_sections",
        {static_cast<std::int64_t>(result.n_cross_sections)});
    add_int64_column(frame, "newey_west_lags",
                     {static_cast<std::int64_t>(result.newey_west_lags)});
    add_string_column(frame, "covariance",
                      {result.covariance == fama_macbeth_covariance::iid
                           ? "iid"
                           : "newey_west"});
    return frame;
}

dataframe ic_inference_frame(const ic_inference_result& result) {
    auto frame = make_frame(ordinal_index(result.hypotheses.size()));
    std::vector<double> alpha(result.hypotheses.size(), result.alpha);
    std::vector<std::string> labels;
    std::vector<std::int64_t> counts;
    std::vector<double> means;
    std::vector<double> statistics;
    std::vector<double> p_values;
    std::vector<double> adjusted;
    std::vector<bool> rejected;
    std::vector<bool> testable;
    for (const auto& hypothesis : result.hypotheses) {
        labels.push_back(hypothesis.label);
        counts.push_back(
            static_cast<std::int64_t>(hypothesis.n_observations));
        means.push_back(hypothesis.mean_ic);
        statistics.push_back(hypothesis.t_stat);
        p_values.push_back(hypothesis.p_value);
        adjusted.push_back(hypothesis.adjusted_p_value);
        rejected.push_back(hypothesis.rejected);
        testable.push_back(hypothesis.testable);
    }
    add_double_column(frame, "alpha", std::move(alpha));
    add_string_column(frame, "label", std::move(labels));
    add_int64_column(frame, "n_observations", std::move(counts));
    add_double_column(frame, "mean_ic", std::move(means));
    add_double_column(frame, "t_stat", std::move(statistics));
    add_double_column(frame, "p_value", std::move(p_values));
    add_double_column(frame, "adjusted_p_value", std::move(adjusted));
    add_bool_column(frame, "rejected", std::move(rejected));
    add_bool_column(frame, "testable", std::move(testable));
    return frame;
}

dataframe calendar_frame(const trading_calendar& calendar) {
    auto frame = make_frame(ordinal_index(7U + calendar.holidays.size()));
    std::vector<int> weekdays;
    std::vector<bool> trading;
    std::vector<std::int64_t> holiday_days;
    for (int weekday = 0; weekday < 7; ++weekday) {
        weekdays.push_back(weekday);
        trading.push_back(calendar.weekdays[weekday]);
        holiday_days.push_back(0);
    }
    for (const auto holiday : calendar.holidays) {
        weekdays.push_back(-1);
        trading.push_back(false);
        holiday_days.push_back(holiday);
    }
    add_int_column(frame, "weekday", std::move(weekdays));
    add_bool_column(frame, "trading", std::move(trading));
    add_int64_column(frame, "holiday", std::move(holiday_days));
    return frame;
}

// ---------------------------------------------------------------------------
// Report document projections. report_document is the owning runtime value for
// composite native results (multiple frames, scalar records and warnings).
// ---------------------------------------------------------------------------

report_document make_document(const std::string& domain,
                              const std::string& title) {
    report_document document;
    document.domain = domain;
    document.title = title;
    return document;
}

report_section& add_section(report_document& document,
                            const std::string& key,
                            const std::string& title) {
    report_section section;
    section.key = key;
    section.title = title;
    document.sections.push_back(std::move(section));
    return document.sections.back();
}

void add_number_metric(report_section& section, const std::string& key,
                       const std::string& label, const std::string& unit,
                       const double value) {
    report_metric metric;
    metric.key = key;
    metric.label = label;
    metric.unit = unit;
    if (std::isfinite(value)) {
        metric.number = value;
    }
    section.metrics.push_back(std::move(metric));
}

void add_text_metric(report_section& section, const std::string& key,
                     const std::string& label, const std::string& value) {
    report_metric metric;
    metric.key = key;
    metric.label = label;
    metric.unit = "text";
    metric.text = value;
    section.metrics.push_back(std::move(metric));
}

template <typename T>
report_cell typed_cell(const dataframe& frame, const std::string& name,
                       const std::size_t row) {
    const auto& values = frame.get_column<T>(name.c_str());
    if constexpr (std::is_same_v<T, bool>) {
        return report_cell::boolean_cell(static_cast<bool>(values[row]));
    } else if constexpr (std::is_same_v<T, std::string>) {
        return report_cell::text_cell(values[row]);
    } else if constexpr (std::is_same_v<T, float> ||
                         std::is_same_v<T, double>) {
        const double value = static_cast<double>(values[row]);
        return std::isfinite(value) ? report_cell::number_cell(value)
                                    : report_cell::missing();
    } else {
        return report_cell::text_cell(
            std::to_string(static_cast<long long>(values[row])));
    }
}

report_cell cell_for(const dataframe& frame, const std::string& name,
                     const std::type_index type, const std::size_t row) {
    if (type == std::type_index(typeid(bool))) {
        return typed_cell<bool>(frame, name, row);
    }
    if (type == std::type_index(typeid(char))) {
        return typed_cell<char>(frame, name, row);
    }
    if (type == std::type_index(typeid(signed char))) {
        return typed_cell<signed char>(frame, name, row);
    }
    if (type == std::type_index(typeid(unsigned char))) {
        return typed_cell<unsigned char>(frame, name, row);
    }
    if (type == std::type_index(typeid(short))) {
        return typed_cell<short>(frame, name, row);
    }
    if (type == std::type_index(typeid(unsigned short))) {
        return typed_cell<unsigned short>(frame, name, row);
    }
    if (type == std::type_index(typeid(int))) {
        return typed_cell<int>(frame, name, row);
    }
    if (type == std::type_index(typeid(unsigned int))) {
        return typed_cell<unsigned int>(frame, name, row);
    }
    if (type == std::type_index(typeid(long))) {
        return typed_cell<long>(frame, name, row);
    }
    if (type == std::type_index(typeid(unsigned long))) {
        return typed_cell<unsigned long>(frame, name, row);
    }
    if (type == std::type_index(typeid(long long))) {
        return typed_cell<long long>(frame, name, row);
    }
    if (type == std::type_index(typeid(unsigned long long))) {
        return typed_cell<unsigned long long>(frame, name, row);
    }
    if (type == std::type_index(typeid(float))) {
        return typed_cell<float>(frame, name, row);
    }
    if (type == std::type_index(typeid(double))) {
        return typed_cell<double>(frame, name, row);
    }
    if (type == std::type_index(typeid(std::string))) {
        return typed_cell<std::string>(frame, name, row);
    }
    throw input_error{"unsupported dataframe column type: " + name};
}

report_table table_from_frame(const std::string& key, const std::string& title,
                              const dataframe& frame) {
    const auto columns = frame.get_columns_info<
        bool, char, signed char, unsigned char, short, unsigned short, int,
        unsigned int, long, unsigned long, long long, unsigned long long,
        float, double, std::string>();
    if (columns.size() != frame.shape().second) {
        throw input_error{"unsupported dataframe column type in projection"};
    }
    report_table table;
    table.key = key;
    table.title = title;
    table.columns.push_back("index");
    for (const auto& info : columns) {
        table.columns.push_back(std::string{std::get<0>(info).c_str()});
    }
    const auto& index = frame.get_index();
    table.rows.reserve(index.size());
    for (std::size_t row = 0U; row < index.size(); ++row) {
        std::vector<report_cell> cells;
        cells.reserve(table.columns.size());
        cells.push_back(
            report_cell::text_cell(std::to_string(index[row])));
        for (const auto& info : columns) {
            cells.push_back(cell_for(
                frame, std::string{std::get<0>(info).c_str()},
                std::get<2>(info), row));
        }
        table.rows.push_back(std::move(cells));
    }
    return table;
}

void add_table(report_section& section, const std::string& key,
               const std::string& title, const dataframe& frame) {
    section.tables.push_back(table_from_frame(key, title, frame));
}

dataframe loading_table_frame(const factor_loading_table& loadings) {
    std::size_t rows = 0U;
    for (std::size_t date = 0U; date < loadings.dates.size(); ++date) {
        rows += loadings.assets.size() * loadings.factors.size();
    }
    auto frame = make_frame(ordinal_index(rows));
    std::vector<std::int64_t> dates;
    std::vector<std::string> assets;
    std::vector<std::string> factors;
    std::vector<double> values;
    dates.reserve(rows);
    assets.reserve(rows);
    factors.reserve(rows);
    values.reserve(rows);
    for (std::size_t date = 0U; date < loadings.dates.size(); ++date) {
        for (std::size_t asset = 0U; asset < loadings.assets.size();
             ++asset) {
            for (std::size_t factor = 0U; factor < loadings.factors.size();
                 ++factor) {
                dates.push_back(loadings.dates[date]);
                assets.push_back(loadings.assets[asset]);
                factors.push_back(loadings.factors[factor]);
                values.push_back(
                    loadings.values[(date * loadings.assets.size() + asset) *
                                        loadings.factors.size() +
                                    factor]);
            }
        }
    }
    add_int64_column(frame, "date", std::move(dates));
    add_string_column(frame, "asset", std::move(assets));
    add_string_column(frame, "factor", std::move(factors));
    add_double_column(frame, "value", std::move(values));
    return frame;
}

factor_loading_table parse_loading_table(const runtime_inputs& inputs,
                                         const std::string& name) {
    const auto& frame = require_frame(inputs, name);
    const auto dates = frame_dates(frame);
    const auto& symbols = require_string_column(frame, "symbol");
    if (symbols.size() != dates.size()) {
        throw input_error{"factor-loading symbol column must match rows: " +
                          name};
    }
    factor_loading_table loadings;
    for (const auto& info : frame.get_columns_info<double>()) {
        loadings.factors.push_back(std::string{std::get<0>(info).c_str()});
    }
    if (loadings.factors.empty()) {
        throw input_error{"factor loadings must have a double factor column: " +
                          name};
    }
    std::vector<timestamp> unique_dates;
    std::set<timestamp> seen_dates;
    for (const auto date : dates) {
        if (seen_dates.insert(date).second) {
            unique_dates.push_back(date);
        }
    }
    std::vector<std::string> unique_assets;
    std::set<std::string> seen_assets;
    for (const auto& symbol : symbols) {
        if (seen_assets.insert(symbol).second) {
            unique_assets.push_back(symbol);
        }
    }
    loadings.dates = unique_dates;
    loadings.assets = unique_assets;
    loadings.values.assign(unique_dates.size() * unique_assets.size() *
                               loadings.factors.size(),
                           std::numeric_limits<double>::quiet_NaN());
    std::map<timestamp, std::size_t> date_positions;
    for (std::size_t position = 0U; position < unique_dates.size();
         ++position) {
        date_positions.emplace(unique_dates[position], position);
    }
    std::map<std::string, std::size_t> asset_positions;
    for (std::size_t position = 0U; position < unique_assets.size();
         ++position) {
        asset_positions.emplace(unique_assets[position], position);
    }
    std::set<std::pair<timestamp, std::string>> seen_keys;
    for (std::size_t row = 0U; row < dates.size(); ++row) {
        const auto key = std::make_pair(dates[row], symbols[row]);
        if (!seen_keys.insert(key).second) {
            throw input_error{
                "factor-loading timestamp and symbol keys must be unique"};
        }
        const std::size_t date = date_positions.at(dates[row]);
        const std::size_t asset = asset_positions.at(symbols[row]);
        for (std::size_t factor = 0U; factor < loadings.factors.size();
             ++factor) {
            const auto& column =
                require_double_column(frame, loadings.factors[factor]);
            loadings.values[(date * unique_assets.size() + asset) *
                                loadings.factors.size() +
                            factor] = column[row];
        }
    }
    return loadings;
}


}  // namespace fincore::runtime_factor_internal
