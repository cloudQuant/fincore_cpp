#include <fincore/dataframe.hpp>

#include <algorithm>
#include <ranges>
#include <string>
#include <tuple>
#include <typeindex>
#include <unordered_map>

namespace fincore {
namespace {

std::string checked_column_name(std::string_view column_name) {
    if (column_name.empty()) {
        throw input_error{"column name must not be empty"};
    }
    return std::string{column_name};
}

}  // namespace

dataframe make_series(std::vector<timestamp> index,
                      std::string_view column_name,
                      std::vector<double> values) {
    const std::string name = checked_column_name(column_name);
    if (index.size() != values.size()) {
        throw input_error{"index and value vectors must have equal lengths"};
    }

    dataframe result;
    result.load_index(std::move(index));
    // dont_pad_with_nans: the length equality was checked above, and padding
    // would silently grow the column past the index instead.
    result.load_column<double>(name.c_str(), std::move(values),
                               hmdf::nan_policy::dont_pad_with_nans);
    return result;
}

std::span<const double> require_double_column(const dataframe& frame,
                                              std::string_view column_name) {
    const std::string name = checked_column_name(column_name);
    if (!frame.has_column(name.c_str())) {
        throw input_error{"required double column is absent"};
    }

    // The search is restricted to double columns, so a same-named column of
    // another type is reported as the wrong type rather than reinterpreted.
    const auto columns = frame.get_columns_info<double>();
    const auto column = std::ranges::find_if(
        columns, [&name](const auto& info) {
            return std::get<0>(info) == name.c_str();
        });
    if (column == columns.end() || std::get<2>(*column) != typeid(double)) {
        throw input_error{"required column is not a double column"};
    }

    const auto& values = frame.get_column<double>(name.c_str());
    if (values.size() != frame.get_index().size()) {
        throw input_error{
            "required double column must match the frame index length"};
    }
    return values;
}

namespace {

bool is_strictly_increasing(std::span<const timestamp> index) noexcept {
    for (std::size_t i = 1U; i < index.size(); ++i) {
        if (!(index[i - 1U] < index[i])) {
            return false;
        }
    }
    return true;
}

}  // namespace

std::pair<dataframe, dataframe> align_on_common_index(
    const dataframe& left,
    std::string_view left_column,
    const dataframe& right,
    std::string_view right_column) {
    const auto left_values = require_double_column(left, left_column);
    const auto right_values = require_double_column(right, right_column);
    const auto& left_index = left.get_index();
    const auto& right_index = right.get_index();

    if (is_strictly_increasing(right_index)) {
        if (left_index.size() == right_index.size() &&
            std::equal(left_index.begin(), left_index.end(),
                       right_index.begin())) {
            std::vector<timestamp> left_common(left_index.begin(),
                                               left_index.end());
            std::vector<timestamp> right_common(left_index.begin(),
                                                left_index.end());
            std::vector<double> common_left(left_values.begin(),
                                            left_values.end());
            std::vector<double> common_right(right_values.begin(),
                                             right_values.end());
            return {make_series(std::move(left_common), left_column,
                                std::move(common_left)),
                    make_series(std::move(right_common), right_column,
                                std::move(common_right))};
        }
        if (is_strictly_increasing(left_index)) {
            const std::size_t cap =
                std::min(left_index.size(), right_index.size());
            std::vector<timestamp> common_index;
            std::vector<double> common_left_values;
            std::vector<double> common_right_values;
            common_index.reserve(cap);
            common_left_values.reserve(cap);
            common_right_values.reserve(cap);

            std::size_t i = 0U;
            std::size_t j = 0U;
            while (i < left_index.size() && j < right_index.size()) {
                if (left_index[i] < right_index[j]) {
                    ++i;
                } else if (right_index[j] < left_index[i]) {
                    ++j;
                } else {
                    common_index.push_back(left_index[i]);
                    common_left_values.push_back(left_values[i]);
                    common_right_values.push_back(right_values[j]);
                    ++i;
                    ++j;
                }
            }
            auto right_common_index = common_index;
            return {make_series(std::move(common_index), left_column,
                                std::move(common_left_values)),
                    make_series(std::move(right_common_index), right_column,
                                std::move(common_right_values))};
        }
    }

    std::unordered_map<timestamp, double> right_values_by_timestamp;
    right_values_by_timestamp.reserve(right_index.size());
    for (std::size_t position = 0; position < right_index.size(); ++position) {
        right_values_by_timestamp.emplace(right_index[position], right_values[position]);
    }

    std::vector<timestamp> common_index;
    std::vector<double> common_left_values;
    std::vector<double> common_right_values;
    common_index.reserve(left_index.size());
    common_left_values.reserve(left_index.size());
    common_right_values.reserve(left_index.size());

    for (std::size_t position = 0; position < left_index.size(); ++position) {
        const auto right_value = right_values_by_timestamp.find(left_index[position]);
        if (right_value == right_values_by_timestamp.end()) {
            continue;
        }
        common_index.push_back(left_index[position]);
        common_left_values.push_back(left_values[position]);
        common_right_values.push_back(right_value->second);
    }

    auto right_common_index = common_index;
    return {make_series(std::move(common_index), left_column,
                        std::move(common_left_values)),
            make_series(std::move(right_common_index), right_column,
                        std::move(common_right_values))};
}

}  // namespace fincore
