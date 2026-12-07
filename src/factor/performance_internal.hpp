#pragma once

#include <fincore/detail/factor_compute.hpp>
#include <fincore/factor/exceptions.hpp>
#include <fincore/factor/performance.hpp>

#include "research_detailed_internal.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace fincore::factor_perf_internal {

inline constexpr double nan = std::numeric_limits<double>::quiet_NaN();

struct date_panel_index {
    std::vector<timestamp> dates;
    std::vector<std::uint32_t> row_date_id;
};

struct group_panel_index {
    std::vector<std::string> groups;
    std::vector<std::uint32_t> row_group_id;
};

struct csr_buckets {
    std::vector<std::uint32_t> offsets;
    std::vector<std::uint32_t> rows;
};

struct quantile_panel_index {
    std::vector<int> quantiles;
    std::vector<std::uint32_t> row_quantile_id;
};

struct spearman_workspace {
    std::vector<std::size_t> order;
    std::vector<double> left_ranks;
    std::vector<double> right_ranks;
};

struct demeaning {
    std::vector<std::vector<double>> values;
};

detail::factor_compute_diagnostics& diagnostics_state() noexcept;

date_panel_index build_date_index(const prepared_factor_data& data);
group_panel_index build_group_index(const prepared_factor_data& data,
                                    const char* missing_error);
csr_buckets build_csr_buckets(std::size_t bucket_count,
                              std::span<const std::size_t> row_bucket);
quantile_panel_index build_quantile_index(const prepared_factor_data& data);

void average_ranks_into(std::span<const double> values,
                        std::vector<std::size_t>& order,
                        std::vector<double>& ranks);
double pearson(std::span<const double> left, std::span<const double> right);
double spearman_reuse(std::span<const double> left,
                      std::span<const double> right,
                      spearman_workspace& ws);

demeaning demean_returns(const prepared_factor_data& data, bool by_group);
std::vector<std::vector<double>> forward_matrix(
    const prepared_factor_data& data);
std::vector<double> compute_weights(const prepared_factor_data& data,
                                    bool demeaned, bool group_adjust,
                                    bool equal_weight);
double student_t_two_sided_p_value(double statistic, double df);

}  // namespace fincore::factor_perf_internal
