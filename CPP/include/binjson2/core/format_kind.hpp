#pragma once

// What the first bytes of a file say it is (the C# BJFormatKind, used by
// BJContainer.Detect and BJFile.Detect). The detection itself is container::detectFormat,
// because the magic is a container-layer rule.
//
// The values' numeric order is public only by convention; branch on the enumerator.

#include <binjson2/core/types.hpp>

namespace binjson2 {

enum class FormatKind : UInt8 {
    // Empty, or neither a container nor a legacy v1 value.
    Unknown = 0,
    // A legacy BinJson v1 document: the first byte is a v1 type tag (0x00..0x10).
    LegacyV1,
    // A BinJson 2 container: the file starts with "BJ2\0".
    Container,
};

// The enumerator name, for diagnostics and test messages.
[[nodiscard]] constexpr StringView formatKindName(FormatKind kind) noexcept
{
    switch (kind)
    {
        case FormatKind::Unknown:
            return "Unknown";
        case FormatKind::LegacyV1:
            return "LegacyV1";
        case FormatKind::Container:
            return "Container";
    }
    return StringView{};
}

} // namespace binjson2
