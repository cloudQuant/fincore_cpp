#pragma once

#include <fincore/factor/research_detailed.hpp>
#include <fincore/detail/stable_double_order.hpp>

#include "research_detailed_internal.hpp"

#include <fincore/factor/exceptions.hpp>
#include <fincore/factor/performance.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <map>
#include <numeric>
#include <sstream>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <typeinfo>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>


namespace fincore::research_detailed_prep_internal {

inline constexpr double nan = std::numeric_limits<double>::quiet_NaN();

struct summary_values {
    double mean = nan;
    double deviation = nan;
    double ratio = nan;
    std::size_t count = 0U;
};

struct horizon_date_run {
    std::size_t begin = 0U;
    std::size_t end = 0U;
};

struct detailed_horizon_workspace {
    std::vector<std::size_t> panel_rows;
    std::vector<int> quantiles;
    std::vector<double> factor_ranks;
    std::vector<horizon_date_run> date_runs;
    std::vector<int> available_quantiles;
    factor_loss_report loss_report;
};

struct detailed_factor_order_cache {
    explicit detailed_factor_order_cache(const factor_series& panel);
    std::map<timestamp, std::vector<std::size_t>> sorted_finite_rows_by_date;
    std::vector<std::size_t> row_offset_to_paired_local;
};

std::string csv_list(const std::vector<std::string>& values);
template <typename T>
std::string csv_list(const std::vector<T>& values) {
    std::string result;
    for (const auto value : values) {
        if (!result.empty()) {
            result.push_back(',');
        }
        result += std::to_string(value);
    }
    return result;
}

std::string python_repr(std::string_view value);
double pearson(std::span<const double> left, std::span<const double> right);
summary_values summarize(const std::vector<double>& values);
void append_diagnostic(research_detailed_result& result,
                       const std::string& factor, const std::string& stage,
                       const std::string& severity, const std::string& code,
                       const std::string& message);
void preprocess_cross_section(std::size_t begin, std::size_t end,
                              factor_series& panel, const std::string& method,
                              std::vector<std::size_t>& order,
                              std::vector<std::size_t>& sort_scratch);
std::size_t count_finite(const std::vector<double>& values);
detailed_horizon_workspace prepare_detailed_horizon(
    const factor_series& panel, const std::vector<double>& labels,
    const research_spec& spec, detailed_factor_order_cache& factor_order_cache,
    std::vector<std::size_t>& sort_scratch);
std::vector<double> average_ranks_including_infinities(
    const std::vector<double>& values, std::vector<std::size_t>& sort_scratch);
void average_ranks_including_infinities_into(
    std::span<const double> values, std::span<double> result,
    std::vector<std::size_t>& sort_scratch);
void average_ranks_in_panel_order_into(
    std::span<const double> values, const std::vector<std::size_t>& sorted_rows,
    std::span<double> result);
int turnover_lag(const std::string& label);
void add_manifest(research_detailed_result& result,
                  const std::string& factor_name, const research_spec& spec,
                  int direction, const std::vector<std::string>& periods);
void add_table_counts(research_detailed_result& result,
                      std::size_t signal_rows, std::size_t label_rows);

}  // namespace fincore::research_detailed_prep_internal
