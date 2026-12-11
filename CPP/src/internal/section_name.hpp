#pragma once

// The section-name rule of spec/FORMAT.md, section 9.3: 1 to 32 bytes from [a-z0-9._-]. One
// implementation shared by the sections encoder (precondition check) and the section indexer
// (data check); do not restate the rule in a second place.

#include <binjson2/core/types.hpp>

namespace binjson2::detail {

inline constexpr Size MaxSectionNameBytes = 32;

[[nodiscard]] constexpr bool isSectionNameChar(Byte value) noexcept
{
    return (value >= 'a' && value <= 'z') || (value >= '0' && value <= '9') ||
           value == '.' || value == '_' || value == '-';
}

[[nodiscard]] inline bool isValidSectionName(StringView name) noexcept
{
    if (name.empty() || name.size() > MaxSectionNameBytes)
    {
        return false;
    }
    for (const char character : name)
    {
        if (!isSectionNameChar(static_cast<Byte>(character)))
        {
            return false;
        }
    }
    return true;
}

} // namespace binjson2::detail
