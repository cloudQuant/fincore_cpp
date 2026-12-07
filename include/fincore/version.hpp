#pragma once

#include <string_view>

namespace fincore {

// Native C++23 library & CMake package version, aligned 1-to-1 with the
// corresponding upstream Python fincore release line (0.5.2).
inline constexpr int version_major = 0;
inline constexpr int version_minor = 5;
inline constexpr int version_patch = 2;
inline constexpr const char* version_string = "0.5.2";

// Pinned Python oracle identity (`fincore.__version__` at
// 3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb).
inline constexpr int pinned_version_major = 0;
inline constexpr int pinned_version_minor = 5;
inline constexpr int pinned_version_patch = 2;
inline constexpr const char* pinned_version_string = "0.5.2";
inline constexpr const char* pinned_oracle_commit =
    "3a47321e76ab07f353d42fef8aa7f4b7a2ae53fb";

/// The fincore release version as an owning-friendly view.
[[nodiscard]] std::string_view version() noexcept;

}  // namespace fincore
