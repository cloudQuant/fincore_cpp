#pragma once

#include <fincore/dataframe.hpp>
#include <fincore/error.hpp>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <typeinfo>
#include <vector>

namespace fincore::detail {

[[nodiscard]] constexpr bool has_embedded_nul(
    const std::string_view name) noexcept {
    return name.find('\0') != std::string_view::npos;
}

inline void validate_column_name(
    const std::string_view name,
    const char* const empty_or_invalid_message =
        "column name must not be empty or contain an embedded NUL") {
    if (name.empty() || has_embedded_nul(name)) {
        throw input_error{empty_or_invalid_message};
    }
}

inline void reject_embedded_nul(
    const std::string_view name,
    const char* const message = "column name must not contain an embedded NUL") {
    if (has_embedded_nul(name)) {
        throw input_error{message};
    }
}

template <typename T>
[[nodiscard]] inline bool has_typed_column(const dataframe& frame,
                                           const std::string_view name) {
    if (name.empty() || has_embedded_nul(name)) {
        return false;
    }
    const auto infos = frame.get_columns_info<T>();
    for (const auto& entry : infos) {
        if (std::get<2>(entry) == typeid(T) &&
            std::string_view{std::get<0>(entry).c_str()} == name) {
            return true;
        }
    }
    return false;
}

struct named_double_columns {
    std::vector<std::string> names;
    std::vector<std::span<const double>> values;
};

[[nodiscard]] inline named_double_columns extract_rectangular_double_columns(
    const dataframe& frame,
    const char* const error_message =
        "dataframe must contain only equally sized double columns") {
    const auto shape = frame.shape();
    const auto info = frame.get_columns_info<double>();
    if (info.size() != shape.second) {
        throw input_error{error_message};
    }

    named_double_columns columns;
    columns.names.reserve(info.size());
    columns.values.reserve(info.size());
    const auto& index = frame.get_index();
    for (const auto& entry : info) {
        if (std::get<2>(entry) != typeid(double)) {
            throw input_error{error_message};
        }
        const std::string col_name{std::get<0>(entry).c_str()};
        const auto& col_vec = frame.get_column<double>(col_name.c_str());
        if (col_vec.size() != index.size()) {
            throw input_error{error_message};
        }
        columns.values.emplace_back(col_vec.data(), col_vec.size());
        columns.names.push_back(col_name);
    }
    return columns;
}

}  // namespace fincore::detail
