#pragma once

#include <string_view>

namespace binjson2 {

// Version of the C++ port. It follows the C# library version, not the container
// format version; the format version is defined in spec/FORMAT.md.
inline constexpr std::string_view library_version = "2.0.0";
inline constexpr int format_version = 1;

[[nodiscard]] std::string_view library_name() noexcept;

} // namespace binjson2
