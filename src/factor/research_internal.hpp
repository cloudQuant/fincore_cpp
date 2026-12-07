#pragma once

#include <fincore/factor/research.hpp>

#include <limits>
#include <string>
#include <vector>

namespace fincore::factor_research_internal {

inline constexpr double nan = std::numeric_limits<double>::quiet_NaN();

struct evaluated_research {
    research_result result;
    factor_series panel;
};

std::vector<timestamp> research_study_dates(const dataframe& prices,
                                            const research_spec& spec);
std::vector<std::string> canonical_period_labels(
    const dataframe& prices, const research_spec& spec,
    const std::vector<timestamp>& study_dates);
forward_return_table next_open_table(const dataframe& prices,
                                     const research_spec& spec,
                                     const std::vector<std::string>& labels);

evaluated_research evaluate_factor_research_with_panel(
    const factor_series& factors, const dataframe& prices,
    const research_spec& spec);

}  // namespace fincore::factor_research_internal
