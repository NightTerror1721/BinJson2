#pragma once

// Fixed-size field types of a registered struct (spec/FORMAT.md, section 7.1).
//
// The numeric values follow the C# BJFieldType enum so the two ports agree in diagnostics and
// tests, but no numeric field-type code is encoded: the format and the vectors use the names
// ("int8", "uint8", ..., "bool8"). Keep the values aligned with C#; the spelling is what
// matters on the wire.
//
// An invalid value can only come from a cast. It is a caller error: the layout factory asserts
// isValidFieldType before it uses a type, and fieldTypeSize returns 0 for an unknown value so a
// release build cannot read past a table.

#include <binjson2/core/types.hpp>

namespace binjson2 {

enum class FieldType : UInt8 {
    Int8 = 1,
    UInt8,
    Int16,
    UInt16,
    Int32,
    UInt32,
    Int64,
    UInt64,
    Float32,
    Float64,
    Bool8,
};

inline constexpr Size FieldTypeCount = 11;

[[nodiscard]] constexpr bool isValidFieldType(FieldType type) noexcept
{
    return static_cast<UInt8>(type) >= static_cast<UInt8>(FieldType::Int8) &&
           static_cast<UInt8>(type) <= static_cast<UInt8>(FieldType::Bool8);
}

// Record bytes of one field: 1 for int8/uint8/bool8, 2 for int16/uint16, 4 for
// int32/uint32/float32 and 8 for int64/uint64/float64. 0 for an invalid field type.
[[nodiscard]] constexpr Size fieldTypeSize(FieldType type) noexcept
{
    switch (type)
    {
        case FieldType::Int8:
        case FieldType::UInt8:
        case FieldType::Bool8:
            return 1;
        case FieldType::Int16:
        case FieldType::UInt16:
            return 2;
        case FieldType::Int32:
        case FieldType::UInt32:
        case FieldType::Float32:
            return 4;
        case FieldType::Int64:
        case FieldType::UInt64:
        case FieldType::Float64:
            return 8;
    }
    return 0;
}

// Format spelling of a field type, or an empty view for an invalid value.
[[nodiscard]] constexpr StringView fieldTypeName(FieldType type) noexcept
{
    constexpr StringView Names[FieldTypeCount]{
        "int8",  "uint8",  "int16", "uint16", "int32", "uint32",
        "int64", "uint64", "float32", "float64", "bool8",
    };
    return isValidFieldType(type) ? Names[static_cast<Size>(type) - 1] : StringView{};
}

// Resolves a format spelling ("float32", ...). False for an unknown or differently cased name;
// `type` is unchanged then.
[[nodiscard]] constexpr bool tryParseFieldType(StringView name, FieldType& type) noexcept
{
    for (Size value = 1; value <= FieldTypeCount; ++value)
    {
        const auto candidate = static_cast<FieldType>(value);
        if (fieldTypeName(candidate) == name)
        {
            type = candidate;
            return true;
        }
    }
    return false;
}

} // namespace binjson2
