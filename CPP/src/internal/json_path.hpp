#pragma once

// Text of an object key in the two diagnostics forms that need escaping: the JSON-style path of
// an Error and the quoted key of the annotated dump. Shared by the reader, the dump and (through
// the reader) every other error path, so the spelling exists once.
//
// This is the C# BJReader.AppendKey / BJDump.Quote pair: `"` and `\` are backslash-escaped and
// control characters below 0x20 become `\u00xx`; every other byte is copied. The C# code walks
// UTF-16 chars, which is the same byte sequence for valid UTF-8 input (the reader rejects the
// rest when validation is on).
//
// Internal header: not part of the documented API.

#include <binjson2/core/types.hpp>

namespace binjson2::detail {

namespace pathdetail {

[[nodiscard]] constexpr bool isAsciiLetter(UInt8 value) noexcept
{
    return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z');
}

[[nodiscard]] constexpr bool isAsciiDigit(UInt8 value) noexcept
{
    return value >= '0' && value <= '9';
}

// The escaped body of a key, without either surrounding quote.
inline void appendEscapedKey(String& out, StringView key)
{
    constexpr char Digits[] = "0123456789abcdef";
    for (const char raw : key)
    {
        const auto character = static_cast<UInt8>(raw);
        if (character == '"' || character == '\\')
        {
            out.push_back('\\');
            out.push_back(static_cast<char>(character));
        }
        else if (character < 0x20)
        {
            out += "\\u00";
            out.push_back(Digits[character >> 4]);
            out.push_back(Digits[character & 0x0F]);
        }
        else
        {
            out.push_back(raw);
        }
    }
}

// True for a key the path may write as `$.name`: a non-empty ASCII letter or `_` first, then
// ASCII letters, digits and `_`. C# uses char.IsLetter over UTF-16, so a non-ASCII letter is
// quoted here instead of dotted; that is documented in io/reader.hpp and affects a message only.
[[nodiscard]] inline bool isIdentifierKey(StringView key) noexcept
{
    if (key.empty() || !(isAsciiLetter(static_cast<UInt8>(key[0])) || key[0] == '_'))
    {
        return false;
    }
    for (Size index = 1; index < key.size(); ++index)
    {
        const auto character = static_cast<UInt8>(key[index]);
        if (!(isAsciiLetter(character) || isAsciiDigit(character) || character == '_'))
        {
            return false;
        }
    }
    return true;
}

} // namespace pathdetail

// Appends one JSON-style path segment: `.name` for an identifier key, `["key with spaces"]`
// otherwise (the C# AppendKey).
inline void appendPathKey(String& path, StringView key)
{
    if (pathdetail::isIdentifierKey(key))
    {
        path.push_back('.');
        path.append(key);
        return;
    }

    path += "[\"";
    pathdetail::appendEscapedKey(path, key);
    path += "\"]";
}

// Appends a key in double quotes, the annotated dump's `key def "<key>"` form (the C# Quote).
inline void appendQuotedKey(String& out, StringView key)
{
    out.push_back('"');
    pathdetail::appendEscapedKey(out, key);
    out.push_back('"');
}

} // namespace binjson2::detail
