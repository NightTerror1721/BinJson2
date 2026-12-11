#pragma once

// Tag bytes of the value codec (spec/FORMAT.md, section 3). One definition shared by the
// writer, the reader and the DOM layer; do not restate the table in a module.
//
// This is an internal header: it is not included by any public header and its names are not
// part of the documented API. The values are format constants and must match section 3.

#include <binjson2/core/types.hpp>

namespace binjson2 {

// Single-byte tags (spec/FORMAT.md, section 3).
inline constexpr Byte TagNull = 0x00;
inline constexpr Byte TagFalse = 0x01;
inline constexpr Byte TagTrue = 0x02;
inline constexpr Byte TagInt = 0x03;
inline constexpr Byte TagUIntBig = 0x04;
inline constexpr Byte TagFloat32 = 0x05;
inline constexpr Byte TagFloat64 = 0x06;
inline constexpr Byte TagFloat32Integral = 0x07;
inline constexpr Byte TagString = 0x08;
inline constexpr Byte TagStringRef = 0x09;
inline constexpr Byte TagStringDef = 0x0A;
inline constexpr Byte TagBinary = 0x0B;
inline constexpr Byte TagArray = 0x0C;
inline constexpr Byte TagObject = 0x0D;
inline constexpr Byte TagTypedArray = 0x0E;
inline constexpr Byte TagBlock = 0x0F;
inline constexpr Byte TagStruct = 0x10;
inline constexpr Byte TagExtension = 0x11;
inline constexpr Byte TagGuid = 0x12;
inline constexpr Byte TagTimestamp = 0x13;

// FixInt 40..7F, FixStr 80..9F, FixArray A0..AF, FixObject B0..BF, FixNeg E0..FF.
inline constexpr Byte TagFixIntFirst = 0x40;
inline constexpr Byte TagFixIntLast = 0x7F;
inline constexpr Byte TagFixStrFirst = 0x80;
inline constexpr Byte TagFixStrLast = 0x9F;
inline constexpr Byte TagFixArrayFirst = 0xA0;
inline constexpr Byte TagFixArrayLast = 0xAF;
inline constexpr Byte TagFixObjectFirst = 0xB0;
inline constexpr Byte TagFixObjectLast = 0xBF;
inline constexpr Byte TagFixNegFirst = 0xE0;
inline constexpr Byte TagFixNegLast = 0xFF;

// 14..3F and C0..DF are reserved (spec/FORMAT.md, section 3).
[[nodiscard]] constexpr bool isReservedTag(Byte tag) noexcept
{
    return (tag >= 0x14 && tag <= 0x3F) || (tag >= 0xC0 && tag <= 0xDF);
}

// What a tag byte is, without consuming it (the C# BJToken and TokenOf). EndOfData means a
// reserved tag, exactly like the C# classifier; a peek of such a value is a ReservedTag error.
enum class Token : UInt8 {
    EndOfData = 0,
    Null,
    Bool,
    Integer,
    Float,
    String,
    Binary,
    Array,
    Object,
    TypedArray,
    Struct,
    Block,
    Extension,
    Guid,
    Timestamp,
};

[[nodiscard]] constexpr Token tokenOf(Byte tag) noexcept
{
    if (tag >= TagFixIntFirst)
    {
        if (tag <= TagFixIntLast || tag >= TagFixNegFirst)
        {
            return Token::Integer;
        }
        if (tag <= TagFixStrLast)
        {
            return Token::String;
        }
        if (tag <= TagFixArrayLast)
        {
            return Token::Array;
        }
        if (tag <= TagFixObjectLast)
        {
            return Token::Object;
        }
        return Token::EndOfData;
    }

    switch (tag)
    {
        case TagNull: return Token::Null;
        case TagFalse:
        case TagTrue: return Token::Bool;
        case TagInt:
        case TagUIntBig: return Token::Integer;
        case TagFloat32:
        case TagFloat64:
        case TagFloat32Integral: return Token::Float;
        case TagString:
        case TagStringRef:
        case TagStringDef: return Token::String;
        case TagBinary: return Token::Binary;
        case TagArray: return Token::Array;
        case TagObject: return Token::Object;
        case TagTypedArray: return Token::TypedArray;
        case TagBlock: return Token::Block;
        case TagStruct: return Token::Struct;
        case TagExtension: return Token::Extension;
        case TagGuid: return Token::Guid;
        case TagTimestamp: return Token::Timestamp;
        default: return Token::EndOfData;
    }
}

// C# BJToken spelling, for TypeMismatch details and diagnostics labels.
[[nodiscard]] constexpr StringView tokenName(Token token) noexcept
{
    switch (token)
    {
        case Token::EndOfData: return "EndOfData";
        case Token::Null: return "Null";
        case Token::Bool: return "Bool";
        case Token::Integer: return "Integer";
        case Token::Float: return "Float";
        case Token::String: return "String";
        case Token::Binary: return "Binary";
        case Token::Array: return "Array";
        case Token::Object: return "Object";
        case Token::TypedArray: return "TypedArray";
        case Token::Struct: return "Struct";
        case Token::Block: return "Block";
        case Token::Extension: return "Extension";
        case Token::Guid: return "Guid";
        case Token::Timestamp: return "Timestamp";
    }
    return {};
}

[[nodiscard]] constexpr StringView tokenName(Byte tag) noexcept
{
    return tokenName(tokenOf(tag));
}

[[nodiscard]] constexpr bool isStringTag(Byte tag) noexcept
{
    return (tag >= TagFixStrFirst && tag <= TagFixStrLast) || tag == TagString ||
           tag == TagStringRef || tag == TagStringDef;
}

} // namespace binjson2
