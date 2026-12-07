#pragma once

#include <fincore/runtime/operations_portfolio.hpp>

#include <fincore/error.hpp>
#include <fincore/portfolio/capacity.hpp>
#include <fincore/portfolio/positions.hpp>
#include <fincore/portfolio/round_trips.hpp>
#include <fincore/portfolio/transactions.hpp>
#include <fincore/risk/backtesting.hpp>
#include <fincore/risk/evt.hpp>
#include <fincore/risk/garch.hpp>
#include <fincore/risk/models.hpp>
#include <fincore/risk/specs.hpp>
#include <fincore/simulation/base.hpp>
#include <fincore/simulation/bootstrap.hpp>
#include <fincore/simulation/correlation.hpp>
#include <fincore/simulation/monte_carlo.hpp>
#include <fincore/simulation/parameters.hpp>
#include <fincore/simulation/paths.hpp>
#include <fincore/simulation/result.hpp>
#include <fincore/simulation/scenarios.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <typeindex>
#include <utility>
#include <variant>
#include <vector>


namespace fincore::runtime_portfolio_internal {

using runtime_callable = std::function<runtime_value(const runtime_inputs&)>;

inline constexpr double nan = std::numeric_limits<double>::quiet_NaN();
inline constexpr std::int64_t eight_hours_ns = 8LL * 60LL * 60LL * 1'000'000'000LL;
inline constexpr std::string_view seeded_rng = "seeded_mt19937";
inline constexpr std::string_view no_rng = "none";

class frame_builder {
  public:
    explicit frame_builder(std::vector<timestamp> index)
        : rows_(index.size()) {
        frame_.load_index(std::move(index));
    }

    void add_double(const std::string& name, std::vector<double> values) {
        check_size(name, values.size());
        frame_.load_column<double>(name.c_str(), std::move(values),
                                   hmdf::nan_policy::dont_pad_with_nans);
    }

    void add_string(const std::string& name, std::vector<std::string> values) {
        check_size(name, values.size());
        frame_.load_column<std::string>(name.c_str(), std::move(values),
                                        hmdf::nan_policy::dont_pad_with_nans);
    }

    void add_bool(const std::string& name, std::vector<bool> values) {
        check_size(name, values.size());
        frame_.load_column<bool>(name.c_str(), std::move(values),
                                 hmdf::nan_policy::dont_pad_with_nans);
    }

    void add_timestamp(const std::string& name,
                       std::vector<timestamp> values) {
        check_size(name, values.size());
        frame_.load_column<timestamp>(name.c_str(), std::move(values),
                                      hmdf::nan_policy::dont_pad_with_nans);
    }

    dataframe finish() { return std::move(frame_); }

  private:
    void check_size(const std::string& name, const std::size_t size) const {
        if (size != rows_) {
            throw input_error{"runtime output column length mismatch: " +
                              name};
        }
    }

    dataframe frame_;
    std::size_t rows_;
};


template <typename T>
bool has_typed_column(const dataframe& frame, const std::string& name) {
    const auto columns = frame.get_columns_info<T>();
    return std::any_of(columns.begin(), columns.end(),
                       [&name](const auto& info) {
                           return std::string{std::get<0>(info).c_str()} ==
                                      name &&
                                  std::get<2>(info) == typeid(T);
                       });
}


std::string lowercase(std::string value);
const double& require_number(const runtime_inputs& inputs,
                             const std::string& name);
double optional_number(const runtime_inputs& inputs, const std::string& name,
                       double fallback);
std::optional<double> optional_number_value(const runtime_inputs& inputs,
                                            const std::string& name);
const std::int64_t& require_integer(const runtime_inputs& inputs,
                                    const std::string& name);
std::optional<std::int64_t> optional_integer(const runtime_inputs& inputs,
                                             const std::string& name);
std::size_t to_size(std::int64_t value, const std::string& name);
std::size_t require_size(const runtime_inputs& inputs,
                         const std::string& name);
std::size_t optional_size(const runtime_inputs& inputs,
                          const std::string& name, std::size_t fallback);
std::optional<std::size_t> optional_size_value(const runtime_inputs& inputs,
                                               const std::string& name);
bool optional_bool(const runtime_inputs& inputs, const std::string& name,
                   bool fallback);
std::string require_string(const runtime_inputs& inputs,
                           const std::string& name);
std::string optional_string(const runtime_inputs& inputs,
                            const std::string& name,
                            const std::string& fallback);
const dataframe& require_frame(const runtime_inputs& inputs,
                               const std::string& name);
const dataframe* optional_frame(const runtime_inputs& inputs,
                                const std::string& name);
std::span<const portfolio_transaction> require_transactions(
    const runtime_inputs& inputs, const std::string& name);
std::vector<std::string> require_string_column(const dataframe& frame,
                                               const std::string& name);
std::vector<double> column_or_default(const dataframe& frame,
                                      const std::string& name,
                                      double fallback);
std::vector<timestamp> ordinal_index(std::size_t size);
std::vector<sector_assignment> sector_assignments_from(
    const dataframe& mapping);
operation_spec make_spec(std::string operation_id, std::string capability_id,
                         std::string kernel_symbol, std::string input_schema,
                         bool deterministic, std::string rng_policy,
                         runtime_callable callable);

void append_portfolio_positions_operations(
    std::vector<operation_spec>& operations);
void append_portfolio_round_trips_operations(
    std::vector<operation_spec>& operations);
void append_portfolio_transactions_operations(
    std::vector<operation_spec>& operations);
void append_risk_operations(std::vector<operation_spec>& operations);
void append_simulation_operations(std::vector<operation_spec>& operations);
void append_portfolio_trailing_operations(
    std::vector<operation_spec>& operations);

}  // namespace fincore::runtime_portfolio_internal
