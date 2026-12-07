#include "operations_factor_internal.hpp"

namespace fincore::runtime_factor_internal {

const runtime_value& require_value(const runtime_inputs& inputs,
                                   const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    return found->second;
}

const runtime_value* optional_value(const runtime_inputs& inputs,
                                    const std::string& name) {
    const auto found = inputs.find(name);
    return found == inputs.end() ? nullptr : &found->second;
}

double require_number(const runtime_inputs& inputs, const std::string& name) {
    const auto* value = std::get_if<double>(&require_value(inputs, name).data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a number: " + name};
    }
    return *value;
}

std::optional<double> optional_number(const runtime_inputs& inputs,
                                      const std::string& name) {
    const auto* value = optional_value(inputs, name);
    if (value == nullptr) {
        return std::nullopt;
    }
    const auto* number = std::get_if<double>(&value->data);
    if (number == nullptr) {
        throw input_error{"runtime input must be a number: " + name};
    }
    return *number;
}

std::int64_t require_integer(const runtime_inputs& inputs,
                             const std::string& name) {
    const auto* value =
        std::get_if<std::int64_t>(&require_value(inputs, name).data);
    if (value == nullptr) {
        throw input_error{"runtime input must be an integer: " + name};
    }
    return *value;
}

std::optional<std::int64_t> optional_integer(const runtime_inputs& inputs,
                                             const std::string& name) {
    const auto* value = optional_value(inputs, name);
    if (value == nullptr) {
        return std::nullopt;
    }
    const auto* integer = std::get_if<std::int64_t>(&value->data);
    if (integer == nullptr) {
        throw input_error{"runtime input must be an integer: " + name};
    }
    return *integer;
}

std::size_t optional_size(const runtime_inputs& inputs,
                          const std::string& name,
                          const std::size_t fallback) {
    const auto value = optional_integer(inputs, name);
    if (!value.has_value()) {
        return fallback;
    }
    if (*value < 0) {
        throw input_error{"runtime input must be non-negative: " + name};
    }
    return static_cast<std::size_t>(*value);
}

int require_int(const runtime_inputs& inputs, const std::string& name) {
    const auto value = require_integer(inputs, name);
    if (value < std::numeric_limits<int>::min() ||
        value > std::numeric_limits<int>::max()) {
        throw input_error{"runtime input is out of int range: " + name};
    }
    return static_cast<int>(value);
}

int optional_int(const runtime_inputs& inputs, const std::string& name,
                 const int fallback) {
    const auto value = optional_integer(inputs, name);
    if (!value.has_value()) {
        return fallback;
    }
    if (*value < std::numeric_limits<int>::min() ||
        *value > std::numeric_limits<int>::max()) {
        throw input_error{"runtime input is out of int range: " + name};
    }
    return static_cast<int>(*value);
}

bool optional_bool(const runtime_inputs& inputs, const std::string& name,
                   const bool fallback) {
    const auto* value = optional_value(inputs, name);
    if (value == nullptr) {
        return fallback;
    }
    const auto* flag = std::get_if<bool>(&value->data);
    if (flag == nullptr) {
        throw input_error{"runtime input must be a boolean: " + name};
    }
    return *flag;
}

std::string require_string(const runtime_inputs& inputs,
                           const std::string& name) {
    const auto* value =
        std::get_if<std::string>(&require_value(inputs, name).data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a string: " + name};
    }
    return *value;
}

std::string optional_string(const runtime_inputs& inputs,
                            const std::string& name,
                            const std::string& fallback) {
    const auto* value = optional_value(inputs, name);
    if (value == nullptr) {
        return fallback;
    }
    const auto* text = std::get_if<std::string>(&value->data);
    if (text == nullptr) {
        throw input_error{"runtime input must be a string: " + name};
    }
    return *text;
}

const dataframe& require_frame(const runtime_inputs& inputs,
                               const std::string& name) {
    const auto* value = std::get_if<dataframe>(&require_value(inputs, name).data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a dataframe: " + name};
    }
    return *value;
}

const dataframe* optional_frame(const runtime_inputs& inputs,
                                const std::string& name) {
    const auto* value = optional_value(inputs, name);
    if (value == nullptr) {
        return nullptr;
    }
    const auto* frame = std::get_if<dataframe>(&value->data);
    if (frame == nullptr) {
        throw input_error{"runtime input must be a dataframe: " + name};
    }
    return frame;
}

// ---------------------------------------------------------------------------
// DataFrame type helpers.
// ---------------------------------------------------------------------------

bool has_column_of_type(const dataframe& frame, const std::string& name,
                        const std::type_index type) {
    const auto columns = frame.get_columns_info<
        bool, char, signed char, unsigned char, short, unsigned short, int,
        unsigned int, long, unsigned long, long long, unsigned long long,
        float, double, std::string>();
    for (const auto& info : columns) {
        if (std::string{std::get<0>(info).c_str()} == name) {
            return std::get<2>(info) == type;
        }
    }
    return false;
}

const std::vector<std::string>&
require_string_column(const dataframe& frame, const std::string_view name_view) {
    const std::string name{name_view};
    if (!frame.has_column(name.c_str())) {
        throw input_error{"required string column is absent: " + name};
    }
    if (!has_column_of_type(frame, name, std::type_index(typeid(std::string)))) {
        throw input_error{"required column must be a string column: " + name};
    }
    const auto& values = frame.get_column<std::string>(name.c_str());
    if (values.size() != frame.get_index().size()) {
        throw input_error{"string column must match the frame index length: " +
                          name};
    }
    return values;
}

std::vector<std::int64_t>
int64_values(const dataframe& frame, const std::string& name) {
    if (!frame.has_column(name.c_str()) ||
        !has_column_of_type(frame, name,
                            std::type_index(typeid(std::int64_t)))) {
        throw input_error{"required int64 column is absent: " + name};
    }
    const auto& values = frame.get_column<std::int64_t>(name.c_str());
    if (values.size() != frame.get_index().size()) {
        throw input_error{"int64 column must match the frame index length: " +
                          name};
    }
    return {values.begin(), values.end()};
}

std::vector<int> int_values(const dataframe& frame, const std::string& name) {
    if (!frame.has_column(name.c_str())) {
        throw input_error{"required integer column is absent: " + name};
    }
    if (has_column_of_type(frame, name, std::type_index(typeid(int)))) {
        const auto& values = frame.get_column<int>(name.c_str());
        if (values.size() != frame.get_index().size()) {
            throw input_error{
                "integer column must match the frame index length: " + name};
        }
        return {values.begin(), values.end()};
    }
    const auto wide = int64_values(frame, name);
    std::vector<int> values;
    values.reserve(wide.size());
    for (const auto value : wide) {
        if (value < std::numeric_limits<int>::min() ||
            value > std::numeric_limits<int>::max()) {
            throw input_error{"integer column is out of int range: " + name};
        }
        values.push_back(static_cast<int>(value));
    }
    return values;
}

std::vector<timestamp> frame_dates(const dataframe& frame) {
    if (frame.has_column("date")) {
        const auto columns = frame.get_columns_info<std::int64_t>();
        for (const auto& info : columns) {
            if (std::string{std::get<0>(info).c_str()} == "date") {
                const auto& values =
                    frame.get_column<std::int64_t>("date");
                if (values.size() != frame.get_index().size()) {
                    throw input_error{
                        "date column must match the frame index length"};
                }
                return {values.begin(), values.end()};
            }
        }
    }
    const auto& index = frame.get_index();
    return {index.begin(), index.end()};
}

std::string first_double_column(const dataframe& frame,
                                const std::string& excluded) {
    for (const auto& info : frame.get_columns_info<double>()) {
        const std::string name{std::get<0>(info).c_str()};
        if (name != excluded) {
            return name;
        }
    }
    return {};
}

std::vector<double> double_values(const dataframe& frame,
                                  const std::string& name) {
    const auto& values = require_double_column(frame, name);
    return {values.begin(), values.end()};
}

std::vector<double> first_double_values(const dataframe& frame,
                                        const std::string& name) {
    const std::string column = first_double_column(frame);
    if (column.empty()) {
        throw input_error{"runtime dataframe input must have a double column: " +
                          name};
    }
    return double_values(frame, column);
}

dataframe make_frame(std::vector<timestamp> index) {
    dataframe frame;
    frame.load_index(std::move(index));
    return frame;
}

std::vector<timestamp> ordinal_index(const std::size_t size) {
    std::vector<timestamp> index;
    index.reserve(size);
    for (std::size_t position = 0U; position < size; ++position) {
        index.push_back(static_cast<timestamp>(position));
    }
    return index;
}

void add_double_column(dataframe& frame, const std::string& name,
                       std::vector<double> values) {
    frame.load_column<double>(name.c_str(), std::move(values),
                              hmdf::nan_policy::dont_pad_with_nans);
}

void add_int_column(dataframe& frame, const std::string& name,
                    std::vector<int> values) {
    frame.load_column<int>(name.c_str(), std::move(values),
                           hmdf::nan_policy::dont_pad_with_nans);
}

void add_int64_column(dataframe& frame, const std::string& name,
                      std::vector<std::int64_t> values) {
    frame.load_column<std::int64_t>(name.c_str(), std::move(values),
                                    hmdf::nan_policy::dont_pad_with_nans);
}

void add_bool_column(dataframe& frame, const std::string& name,
                     std::vector<bool> values) {
    frame.load_column<bool>(name.c_str(), std::move(values),
                            hmdf::nan_policy::dont_pad_with_nans);
}

void add_string_column(dataframe& frame, const std::string& name,
                       std::vector<std::string> values) {
    frame.load_column<std::string>(name.c_str(), std::move(values),
                                   hmdf::nan_policy::dont_pad_with_nans);
}

dataframe string_list_frame(const std::vector<std::string>& values,
                            const std::string& column) {
    auto frame = make_frame(ordinal_index(values.size()));
    add_string_column(frame, column, values);
    return frame;
}

dataframe int_list_frame(const std::vector<int>& values,
                         const std::string& column) {
    auto frame = make_frame(ordinal_index(values.size()));
    add_int_column(frame, column, values);
    return frame;
}

dataframe timestamp_list_frame(const std::vector<timestamp>& values,
                               const std::string& column) {
    auto frame = make_frame(ordinal_index(values.size()));
    add_int64_column(frame, column, values);
    return frame;
}

// ---------------------------------------------------------------------------
// Typed list inputs. Native callers pass lists as single-column dataframes;
// scalar variants are accepted where the source accepts a conformable object.
// ---------------------------------------------------------------------------

std::vector<std::string>
parse_string_list(const runtime_inputs& inputs, const std::string& name,
                  const bool required) {
    const auto* value = optional_value(inputs, name);
    if (value == nullptr) {
        if (required) {
            throw input_error{"missing runtime input: " + name};
        }
        return {};
    }
    if (const auto* text = std::get_if<std::string>(&value->data)) {
        return {*text};
    }
    const auto* frame = std::get_if<dataframe>(&value->data);
    if (frame == nullptr) {
        throw input_error{
            "runtime input must be a string or a single-column string "
            "dataframe: " +
            name};
    }
    if (frame->has_column("value") &&
        has_column_of_type(*frame, "value",
                           std::type_index(typeid(std::string)))) {
        const auto& column = require_string_column(*frame, "value");
        return {column.begin(), column.end()};
    }
    const auto columns = frame->get_columns_info<std::string>();
    if (columns.empty()) {
        throw input_error{"string-list dataframe has no string column: " +
                          name};
    }
    const std::string column{std::get<0>(columns.front()).c_str()};
    const auto& values = require_string_column(*frame, column);
    return {values.begin(), values.end()};
}

std::vector<double>
parse_double_list(const runtime_inputs& inputs, const std::string& name,
                  const std::vector<double>& fallback) {
    const auto* value = optional_value(inputs, name);
    if (value == nullptr) {
        return fallback;
    }
    if (const auto* number = std::get_if<double>(&value->data)) {
        return {*number};
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value->data)) {
        return {static_cast<double>(*integer)};
    }
    const auto* frame = std::get_if<dataframe>(&value->data);
    if (frame == nullptr) {
        throw input_error{
            "runtime input must be a number or a single-column double "
            "dataframe: " +
            name};
    }
    return first_double_values(*frame, name);
}

std::vector<int> parse_int_list(const runtime_inputs& inputs,
                                const std::string& name,
                                const std::vector<int>& fallback) {
    const auto* value = optional_value(inputs, name);
    if (value == nullptr) {
        return fallback;
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value->data)) {
        if (*integer < std::numeric_limits<int>::min() ||
            *integer > std::numeric_limits<int>::max()) {
            throw input_error{"runtime input is out of int range: " + name};
        }
        return {static_cast<int>(*integer)};
    }
    const auto* frame = std::get_if<dataframe>(&value->data);
    if (frame == nullptr) {
        throw input_error{
            "runtime input must be an integer or a single-column integer "
            "dataframe: " +
            name};
    }
    if (frame->has_column("value") && frame->get_index().size() > 0U) {
        const auto columns = frame->get_columns_info<int, std::int64_t>();
        for (const auto& info : columns) {
            if (std::string{std::get<0>(info).c_str()} == "value") {
                return int_values(*frame, "value");
            }
        }
    }
    const auto columns = frame->get_columns_info<int, std::int64_t>();
    if (columns.empty()) {
        throw input_error{"integer-list dataframe has no integer column: " +
                          name};
    }
    const std::string column{std::get<0>(columns.front()).c_str()};
    return int_values(*frame, column);
}

std::vector<timestamp>
parse_timestamp_list(const runtime_inputs& inputs, const std::string& name,
                     const bool required) {
    const auto* value = optional_value(inputs, name);
    if (value == nullptr) {
        if (required) {
            throw input_error{"missing runtime input: " + name};
        }
        return {};
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value->data)) {
        return {*integer};
    }
    const auto* frame = std::get_if<dataframe>(&value->data);
    if (frame == nullptr) {
        throw input_error{
            "runtime input must be an integer timestamp or an int64 "
            "dataframe: " +
            name};
    }
    if (frame->has_column("date") &&
        has_column_of_type(*frame, "date",
                           std::type_index(typeid(std::int64_t)))) {
        return int64_values(*frame, "date");
    }
    if (frame->has_column("value") &&
        has_column_of_type(*frame, "value",
                           std::type_index(typeid(std::int64_t)))) {
        return int64_values(*frame, "value");
    }
    const auto columns = frame->get_columns_info<std::int64_t>();
    if (columns.empty()) {
        throw input_error{"timestamp-list dataframe has no int64 column: " +
                          name};
    }
    const std::string column{std::get<0>(columns.front()).c_str()};
    return int64_values(*frame, column);
}

std::int64_t parse_timedelta(const runtime_inputs& inputs,
                             const std::string& name) {
    const auto* value = optional_value(inputs, name);
    if (value == nullptr) {
        throw input_error{"missing runtime input: " + name};
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value->data)) {
        return *integer;
    }
    if (const auto* text = std::get_if<std::string>(&value->data)) {
        return parse_timedelta_nanoseconds(*text);
    }
    throw input_error{
        "runtime input must be an integer nanosecond duration or a duration "
        "string: " +
        name};
}

trading_calendar calendar_from_inputs(const runtime_inputs& inputs) {
    const auto* factor = optional_value(inputs, "factor_dates");
    const auto* prices = optional_value(inputs, "price_dates");
    if (factor != nullptr && prices != nullptr) {
        return infer_trading_calendar(
            parse_timestamp_list(inputs, "factor_dates", true),
            parse_timestamp_list(inputs, "price_dates", true));
    }
    if (factor != nullptr || prices != nullptr) {
        throw input_error{
            "factor_dates and price_dates must be supplied together"};
    }
    return business_day_calendar();
}

// ---------------------------------------------------------------------------
// Native record parsers.
// ---------------------------------------------------------------------------

factor_series parse_factor_series(const runtime_inputs& inputs,
                                  const std::string& name) {
    const auto& frame = require_frame(inputs, name);
    factor_series series;
    series.dates = frame_dates(frame);
    const auto& assets = require_string_column(frame, "asset");
    const std::string value_column =
        frame.has_column("value") ? "value" : "factor";
    series.values = double_values(frame, value_column);
    if (assets.size() != series.dates.size() ||
        series.values.size() != series.dates.size()) {
        throw input_error{"factor series columns must match the row count: " +
                          name};
    }
    series.assets.assign(assets.begin(), assets.end());
    return series;
}

std::vector<factor_weight_row>
parse_weight_rows(const runtime_inputs& inputs, const std::string& name) {
    const auto& frame = require_frame(inputs, name);
    const auto dates = frame_dates(frame);
    const auto& assets = require_string_column(frame, "asset");
    const std::string weight_column =
        frame.has_column("weight") ? "weight" : "factor";
    const auto weights = double_values(frame, weight_column);
    if (assets.size() != dates.size() || weights.size() != dates.size()) {
        throw input_error{"weight rows must match the date count: " + name};
    }
    std::vector<factor_weight_row> rows;
    rows.reserve(dates.size());
    for (std::size_t row = 0U; row < dates.size(); ++row) {
        rows.push_back({dates[row], assets[row], weights[row]});
    }
    return rows;
}

factor_grouping parse_grouping(const runtime_inputs& inputs) {
    factor_grouping grouping;
    const auto* groupby = optional_frame(inputs, "groupby");
    if (groupby != nullptr) {
        const auto& assets = require_string_column(*groupby, "asset");
        const auto& groups = require_string_column(*groupby, "group");
        if (assets.size() != groups.size()) {
            throw input_error{"groupby asset and group columns must align"};
        }
        for (std::size_t row = 0U; row < assets.size(); ++row) {
            grouping.group_by_asset.emplace(assets[row], groups[row]);
        }
    }
    const auto* labels = optional_frame(inputs, "groupby_labels");
    if (labels != nullptr) {
        const auto& groups = require_string_column(*labels, "group");
        const auto& values = require_string_column(*labels, "label");
        if (groups.size() != values.size()) {
            throw input_error{
                "groupby_labels group and label columns must align"};
        }
        for (std::size_t row = 0U; row < groups.size(); ++row) {
            grouping.group_labels.emplace(groups[row], values[row]);
        }
    }
    return grouping;
}

prepared_factor_data parse_prepared_frame(const dataframe& frame,
                                          const std::string& default_label) {
    prepared_factor_data data;
    const auto dates = frame_dates(frame);
    const auto& assets = require_string_column(frame, "asset");
    const std::string factor_column =
        frame.has_column("factor") ? "factor" : "value";
    const auto factors = double_values(frame, factor_column);
    if (dates.size() != frame.get_index().size() ||
        assets.size() != dates.size() || factors.size() != dates.size()) {
        throw input_error{
            "factor data columns must match the frame index length"};
    }

    std::vector<int> quantiles(dates.size(), 0);
    if (frame.has_column("quantile")) {
        quantiles = int_values(frame, "quantile");
    }
    std::vector<std::string> groups(dates.size());
    const bool has_groups = frame.has_column("group");
    if (has_groups) {
        const auto& column = require_string_column(frame, "group");
        groups.assign(column.begin(), column.end());
    }

    data.forward_labels.clear();
    std::vector<std::string> labels;
    for (const auto& info : frame.get_columns_info<double>()) {
        const std::string name{std::get<0>(info).c_str()};
        if (name != factor_column && name.rfind("loss_", 0U) != 0U) {
            labels.push_back(name);
        }
    }
    if (labels.empty() && !default_label.empty()) {
        labels.push_back(default_label);
    }
    data.forward_labels = labels;

    data.rows.reserve(dates.size());
    for (std::size_t row = 0U; row < dates.size(); ++row) {
        factor_row value;
        value.date = dates[row];
        value.asset = assets[row];
        value.factor = factors[row];
        value.quantile = quantiles[row];
        value.has_group = has_groups && !groups[row].empty();
        value.group = has_groups ? groups[row] : std::string{};
        value.forward_returns.reserve(labels.size());
        for (const auto& label : labels) {
            if (label == default_label && !frame.has_column(label.c_str())) {
                value.forward_returns.push_back(0.0);
            } else {
                const auto& column = require_double_column(frame, label);
                value.forward_returns.push_back(column[row]);
            }
        }
        data.rows.push_back(std::move(value));
    }
    return data;
}

prepared_factor_data parse_prepared(const runtime_inputs& inputs,
                                    const std::string& name,
                                    const std::string& default_label) {
    auto data = parse_prepared_frame(require_frame(inputs, name),
                                     default_label);
    const auto labels = parse_string_list(inputs, "forward_labels", false);
    if (!labels.empty()) {
        std::vector<std::size_t> positions;
        positions.reserve(labels.size());
        for (const auto& label : labels) {
            const auto found = std::find(data.forward_labels.begin(),
                                         data.forward_labels.end(), label);
            if (found == data.forward_labels.end()) {
                throw input_error{"forward label is absent from factor data: " +
                                  label};
            }
            positions.push_back(static_cast<std::size_t>(
                std::distance(data.forward_labels.begin(), found)));
        }
        for (auto& row : data.rows) {
            std::vector<double> selected;
            selected.reserve(positions.size());
            for (const auto position : positions) {
                selected.push_back(row.forward_returns[position]);
            }
            row.forward_returns = std::move(selected);
        }
        data.forward_labels = labels;
    }
    return data;
}

factor_ic_table parse_ic_table(const runtime_inputs& inputs,
                               const std::string& name) {
    const auto& frame = require_frame(inputs, name);
    const auto dates = int64_values(frame, "date");
    const auto& labels = require_string_column(frame, "label");
    const auto values = double_values(frame, "value");
    const bool has_groups = frame.has_column("group");
    std::vector<std::string> groups(dates.size());
    if (has_groups) {
        const auto& column = require_string_column(frame, "group");
        groups.assign(column.begin(), column.end());
    }
    if (labels.size() != dates.size() || values.size() != dates.size()) {
        throw input_error{"IC table columns must align: " + name};
    }

    factor_ic_table table;
    std::map<std::string, std::size_t> label_positions;
    std::map<std::pair<timestamp, std::string>, std::size_t> row_positions;
    for (std::size_t row = 0U; row < dates.size(); ++row) {
        if (!label_positions.contains(labels[row])) {
            label_positions.emplace(labels[row], table.labels.size());
            table.labels.push_back(labels[row]);
        }
        const auto key = std::make_pair(dates[row], groups[row]);
        auto found = row_positions.find(key);
        if (found == row_positions.end()) {
            found = row_positions.emplace(key, table.dates.size()).first;
            table.dates.push_back(dates[row]);
            if (has_groups) {
                table.groups.push_back(groups[row]);
            }
        }
    }
    table.values.assign(table.dates.size() * table.labels.size(),
                        std::numeric_limits<double>::quiet_NaN());
    for (std::size_t row = 0U; row < dates.size(); ++row) {
        const auto row_index =
            row_positions.at(std::make_pair(dates[row], groups[row]));
        table.values[row_index * table.labels.size() +
                     label_positions.at(labels[row])] = values[row];
    }
    return table;
}

quantile_return_table parse_quantile_table(const runtime_inputs& inputs,
                                           const std::string& name) {
    const auto& frame = require_frame(inputs, name);
    const auto quantiles = int_values(frame, "quantile");
    const auto& labels = require_string_column(frame, "label");
    const auto means = double_values(frame, "mean");
    std::vector<double> standard_errors(means.size(),
                                        std::numeric_limits<double>::quiet_NaN());
    if (frame.has_column("standard_error")) {
        standard_errors = double_values(frame, "standard_error");
    }
    const bool has_groups = frame.has_column("group");
    std::vector<std::string> groups(quantiles.size());
    if (has_groups) {
        const auto& column = require_string_column(frame, "group");
        groups.assign(column.begin(), column.end());
    }
    if (labels.size() != quantiles.size() || means.size() != quantiles.size() ||
        standard_errors.size() != quantiles.size()) {
        throw input_error{"quantile table columns must align: " + name};
    }

    quantile_return_table table;
    std::map<std::string, std::size_t> label_positions;
    std::map<std::pair<int, std::string>, std::size_t> row_positions;
    for (std::size_t row = 0U; row < quantiles.size(); ++row) {
        if (!label_positions.contains(labels[row])) {
            label_positions.emplace(labels[row], table.labels.size());
            table.labels.push_back(labels[row]);
        }
        const auto key = std::make_pair(quantiles[row], groups[row]);
        auto found = row_positions.find(key);
        if (found == row_positions.end()) {
            found = row_positions.emplace(key, table.quantiles.size()).first;
            table.quantiles.push_back(quantiles[row]);
            if (has_groups) {
                table.groups.push_back(groups[row]);
            }
        }
    }
    const std::size_t cells = table.quantiles.size() * table.labels.size();
    table.means.assign(cells, std::numeric_limits<double>::quiet_NaN());
    table.standard_errors.assign(cells,
                                 std::numeric_limits<double>::quiet_NaN());
    for (std::size_t row = 0U; row < quantiles.size(); ++row) {
        const auto row_index =
            row_positions.at(std::make_pair(quantiles[row], groups[row]));
        const std::size_t cell =
            row_index * table.labels.size() + label_positions.at(labels[row]);
        table.means[cell] = means[row];
        table.standard_errors[cell] = standard_errors[row];
    }
    return table;
}

void apply_standard_errors(const runtime_inputs& inputs,
                           quantile_return_table& table) {
    const auto* frame = optional_frame(inputs, "std_err");
    if (frame == nullptr) {
        return;
    }
    const auto quantiles = int_values(*frame, "quantile");
    const auto& labels = require_string_column(*frame, "label");
    const auto values = double_values(*frame, "mean");
    const bool has_groups = frame->has_column("group");
    std::vector<std::string> groups(quantiles.size());
    if (has_groups) {
        const auto& column = require_string_column(*frame, "group");
        groups.assign(column.begin(), column.end());
    }
    std::map<std::string, std::size_t> label_positions;
    for (std::size_t position = 0U; position < table.labels.size();
         ++position) {
        label_positions.emplace(table.labels[position], position);
    }
    std::map<std::pair<int, std::string>, std::size_t> row_positions;
    for (std::size_t position = 0U; position < table.quantiles.size();
         ++position) {
        row_positions.emplace(std::make_pair(table.quantiles[position],
                                             table.groups.empty()
                                                 ? std::string{}
                                                 : table.groups[position]),
                              position);
    }
    for (std::size_t row = 0U; row < quantiles.size(); ++row) {
        const auto label = label_positions.find(labels[row]);
        const auto quantile = row_positions.find(
            std::make_pair(quantiles[row], groups[row]));
        if (label == label_positions.end() ||
            quantile == row_positions.end()) {
            throw input_error{"std_err rows must match mean_returns rows"};
        }
        table.standard_errors[quantile->second * table.labels.size() +
                              label->second] = values[row];
    }
}


}  // namespace fincore::runtime_factor_internal
