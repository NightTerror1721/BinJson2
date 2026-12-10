#pragma once

#include <binjson2/core/types.hpp>

namespace binjson2 {

// Version of the C++ port. It follows the C# library version, not the container
// format version; the format version is defined in spec/FORMAT.md.
inline constexpr StringView LibraryVersion = "2.0.0";
inline constexpr UInt8 FormatVersion = 1;

[[nodiscard]] StringView libraryName() noexcept;

} // namespace binjson2
