#pragma once

#include <fincore/runtime/operations_metrics.hpp>

#include <fincore/error.hpp>
#include <fincore/metrics/alpha_beta.hpp>
#include <fincore/metrics/basic.hpp>
#include <fincore/metrics/consecutive.hpp>
#include <fincore/metrics/drawdown.hpp>
#include <fincore/metrics/ratios.hpp>
#include <fincore/metrics/returns.hpp>
#include <fincore/metrics/risk.hpp>
#include <fincore/metrics/rolling.hpp>
#include <fincore/metrics/stats.hpp>
#include <fincore/metrics/timing.hpp>
#include <fincore/metrics/yearly.hpp>
#include <fincore/performance/cashflows.hpp>
#include <fincore/performance/disclosures.hpp>
#include <fincore/performance/inference.hpp>
#include <fincore/performance/returns.hpp>

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>


namespace fincore::runtime_metrics_internal {

inline constexpr timestamp missing_timestamp = std::numeric_limits<timestamp>::min();

struct optional_field {
    std::string_view name;
    std::string_view type;
    std::string_view default_json = "null";
};

[[noreturn]] void reject_input(const std::string& message);
const runtime_value& require_value(const runtime_inputs& inputs,
                                   const std::string& name);
const dataframe& require_frame(const runtime_inputs& inputs,
                               const std::string& name);
const dataframe* optional_frame(const runtime_inputs& inputs,
                                const std::string& name);
std::optional<double> optional_double(const runtime_inputs& inputs,
                                      const std::string& name);
std::int64_t require_integer(const runtime_inputs& inputs,
                             const std::string& name);
std::int64_t integer_or(const runtime_inputs& inputs, const std::string& name,
                        std::int64_t fallback);
std::size_t to_size(std::int64_t value, const std::string& name);
std::size_t require_size(const runtime_inputs& inputs,
                         const std::string& name);
std::size_t size_or(const runtime_inputs& inputs, const std::string& name,
                    std::size_t fallback);
std::optional<std::string> optional_string(const runtime_inputs& inputs,
                                           const std::string& name);
std::string string_or(const runtime_inputs& inputs, const std::string& name,
                      std::string fallback);
bool bool_or(const runtime_inputs& inputs, const std::string& name,
             bool fallback);
frequency parse_frequency(const std::string& text);
frequency period_input(const runtime_inputs& inputs);
double annualization_input(const runtime_inputs& inputs);
return_aggregation_period aggregation_period_input(
    const runtime_inputs& inputs);
fee_treatment fee_treatment_input(const runtime_inputs& inputs);
double timing_input(const runtime_inputs& inputs);

std::string make_input_schema(
    std::initializer_list<std::pair<std::string_view, std::string_view>>
        required,
    std::initializer_list<optional_field> optional = {});

dataframe indexed_frame(std::vector<timestamp> index);
dataframe positional_frame(std::size_t rows);
void add_double_column(dataframe& frame, std::string_view name,
                       std::vector<double> values);
void add_integer_column(dataframe& frame, std::string_view name,
                        std::vector<std::int64_t> values);
void add_string_column(dataframe& frame, std::string_view name,
                       std::vector<std::string> values);
dataframe two_value_frame(std::string_view first_name, double first_value,
                          std::string_view second_name, double second_value);
dataframe optional_timestamp_frame(std::string_view column,
                                   std::optional<timestamp> value);
dataframe timestamp_pair_frame(std::optional<timestamp> start,
                               std::optional<timestamp> end);
dataframe drawdown_windows_frame(const std::vector<drawdown_window>& windows);
dataframe drawdown_windows_frame(const std::optional<drawdown_window>& window);
dataframe drawdown_periods_frame(const std::vector<drawdown_period>& periods);
dataframe drawdown_table_frame(const std::vector<drawdown_table_row>& rows);
dataframe double_series_frame(std::string_view column,
                              const std::vector<double>& values);
dataframe statistics_frame(const std::map<std::string, double>& values);
dataframe named_returns_frame(const std::vector<named_returns>& ranges);
bool has_double_column(const dataframe& frame, std::string_view name);
std::optional<dataframe> optional_cashflow_ledger(
    const runtime_inputs& inputs, const std::string& key,
    double default_timing);
dataframe peer_frame(const dataframe& source, std::string_view column);
std::vector<std::string> split_notes(const std::string& text);

operation_spec make_operation(
    std::string operation_id, std::string kernel_symbol,
    std::function<runtime_value(const runtime_inputs&)> callable,
    std::string input_schema);

void append_metrics_scalar_part1(std::vector<operation_spec>& operations);
void append_metrics_rolling_and_yearly(std::vector<operation_spec>& operations);
void append_performance_operations(std::vector<operation_spec>& operations);
void append_metrics_trailing_operations(std::vector<operation_spec>& operations);

}  // namespace fincore::runtime_metrics_internal
