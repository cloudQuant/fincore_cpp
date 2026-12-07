#pragma once

#include <fincore/attribution/style.hpp>

#include <fincore/detail/numeric.hpp>
#include <fincore/error.hpp>
#include <fincore/errors.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <new>
#include <numeric>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>


namespace fincore::attribution_style_internal {

inline constexpr std::size_t minimum_volatility_observations{20U};
inline constexpr std::size_t maximum_volatility_window{60U};

struct welford_block_state {
    std::uint32_t count{0U};
    double mean{0.0};
    double m2{0.0};
};

void require_finite(double value, const char* message);
void require_finite_values(std::span<const double> values, const char* message);
double compounded_return(std::span<const double> returns, std::size_t start,
                         std::size_t count);
welford_block_state push_welford_obs(const welford_block_state& prev,
                                     double x) noexcept;
welford_block_state merge_welford_states(const welford_block_state& a,
                                         const welford_block_state& b) noexcept;
std::vector<timestamp> ordinal_index(std::size_t count);
[[nodiscard]] bool is_empty_shaped(const dataframe& frame);
std::string copy_external_name(const dataframe::ColNameType& raw_name,
                               const char* empty_message,
                               const char* nul_message);
std::string performance_output_name(const std::string& style_name);

}  // namespace fincore::attribution_style_internal
