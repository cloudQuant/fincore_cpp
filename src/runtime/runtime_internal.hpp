#pragma once

#include <fincore/runtime/runtime.hpp>

#include <fincore/runtime/operations_metrics.hpp>
#include <fincore/runtime/operations_portfolio.hpp>
#include <fincore/runtime/operations_factor.hpp>
#include <fincore/detail/digest.hpp>
#include <fincore/detail/json.hpp>
#include <fincore/error.hpp>
#include <fincore/errors.hpp>
#include <fincore/metrics/alpha_beta.hpp>
#include <fincore/metrics/drawdown.hpp>
#include <fincore/metrics/ratios.hpp>
#include <fincore/metrics/returns.hpp>
#include <fincore/metrics/risk.hpp>
#include <fincore/metrics/stats.hpp>
#include <fincore/metrics/rolling.hpp>
#include <fincore/risk/backtesting.hpp>
#include <fincore/report/portfolio.hpp>
#include <fincore/report/risk.hpp>
#include <fincore/risk/report.hpp>
#include <fincore/risk/walk_forward.hpp>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <span>
#include <string_view>
#include <system_error>
#include <typeindex>
#include <typeinfo>
#include <type_traits>
#include <utility>
#include <vector>
#if defined(_WIN32)
#include <io.h>
#include <sys/stat.h>
#else
#include <sys/types.h>
#include <unistd.h>
#endif


namespace fincore::runtime_internal {

std::string digest_text(const std::string& text);
void validate_non_empty_keys(const runtime_inputs& values,
                             std::string_view map_name);
std::string runtime_map_digest(std::string_view map_type,
                               const runtime_inputs& values);
std::string canonical_operation(const operation_spec& spec);

}  // namespace fincore::runtime_internal
