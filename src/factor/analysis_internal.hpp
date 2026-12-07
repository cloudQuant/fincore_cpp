#pragma once

#include <fincore/factor/analysis.hpp>

#include <string>
#include <vector>

namespace fincore::factor_analysis_internal {

std::vector<std::string> selected_periods_checked(
    const prepared_factor_data& data, const std::vector<std::string>& periods);

std::string compute_analysis_fingerprint(
    const prepared_factor_data& data, const factor_analysis_config& config,
    const std::vector<std::string>& selected_periods,
    const dataframe* event_returns, int event_before, int event_after);

}  // namespace fincore::factor_analysis_internal
