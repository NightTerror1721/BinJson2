#pragma once

// Element types of a typed array (spec/FORMAT.md, section 6). The stored byte mirrors the
// encoded elementType field, so a reader can cast the wire byte straight to this enum.
//
// It lives in its own header because both the writer and the reader name it; neither module
// owns the other.

#include <binjson2/core/types.hpp>

#include <limits>

namespace binjson2 {

enum class ElementType : UInt8 {
    Bool = 0x01,
    Int = 0x02,
    Float32 = 0x03,
    Float64 = 0x04,
    String = 0x05,
    Guid = 0x06,
};

// The C# BJWriter.Types.cs CheckedLength bound: a typed array's encoded element stream may not
// exceed INT32_MAX - 64 bytes. Exceeding it is a writer caller error (the C#
// ArgumentException "Typed array of N bytes, over 2 GB."), asserted in debug builds and a
// documented precondition in release (ADR 0005 and ADR 0013).
inline constexpr Size MaxTypedArrayByteLength =
    static_cast<Size>(std::numeric_limits<Int32>::max()) - 64;

// True when an encoded typed-array element stream fits the C# 2 GB bound. A cheap predicate so
// a caller (or a test) can check the caller precondition without building the stream.
[[nodiscard]] constexpr bool typedArrayLengthFits(UInt64 byteLength) noexcept
{
    return byteLength <= static_cast<UInt64>(MaxTypedArrayByteLength);
}

// The element type's name in the canonical text and diagnostics: "bool", "int", "float32",
// "float64", "string" or "guid". An out-of-range value returns an empty view, like the other
// name tables.
[[nodiscard]] constexpr StringView elementTypeName(ElementType type) noexcept
{
    switch (type)
    {
        case ElementType::Bool: return "bool";
        case ElementType::Int: return "int";
        case ElementType::Float32: return "float32";
        case ElementType::Float64: return "float64";
        case ElementType::String: return "string";
        case ElementType::Guid: return "guid";
    }
    return {};
}

} // namespace binjson2
