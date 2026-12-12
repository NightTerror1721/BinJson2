#pragma once

// Text forms of the scalar payloads that JSON needs (spec/FORMAT.md, section 13): shortest
// round-trip float text, guid text, timestamp text, base64 and the UTF-8/UTF-16 bridge that
// keeps the parser's line, column and offset in UTF-16 code units like the C# parser.
//
// This is internal to the JSON module. The C# reference is BJJsonNumbers, Guid, DateTime plus
// BJTime, Convert.ToBase64String/FromBase64String and the string handling of BJJsonParser.

#include <binjson2/core/types.hpp>
#include <binjson2/dom/guid.hpp>
#include <binjson2/dom/value.hpp>
#include <internal/guid_text.hpp>

#include <string>
#include <string_view>

namespace binjson2::detail {

// ---------------------------------------------------------------------------- UTF-8 / UTF-16

enum class Utf8Status : UInt8 {
    Ok = 0,
    // The byte at `position` starts an invalid or truncated sequence.
    InvalidByte,
    // Another code unit would exceed the caller's limit.
    UnitLimit,
};

struct Utf8Conversion final {
    Utf8Status status = Utf8Status::Ok;
    // The offending byte index for InvalidByte; the produced unit count for UnitLimit.
    Size position = 0;
};

// Decodes UTF-8 into UTF-16, rejecting invalid sequences (including overlong forms and
// surrogates, like the input of the C# parser). Stops when another code unit would make the
// output longer than `maxUnits`. Allocates the destination buffer.
[[nodiscard]] Utf8Conversion utf8ToUtf16(StringView utf8, std::u16string& out, Size maxUnits);

// Encodes UTF-16 into UTF-8; false on an unpaired surrogate. On failure `out` is unspecified.
// Allocates the destination buffer.
[[nodiscard]] bool utf16ToUtf8(std::u16string_view text, String& out);

// ---------------------------------------------------------------------------- floats

// Shortest text that reads back to the same value, in the .NET "R" spelling: fixed notation
// for decimal exponents in [-4, 16] (double) or [-4, 8] (float), scientific otherwise, with
// an upper-case E and a two-digit exponent, and always with a '.' or an exponent.
[[nodiscard]] String formatFloat32(Float32 value);
[[nodiscard]] String formatFloat64(Float64 value);

// The section 13 rule: a double whose shortest text would read back as a 32-bit float.
[[nodiscard]] bool readsAsFloat32(Float64 value);

// ---------------------------------------------------------------------------- guid

// formatGuid (the lower-case D form) is shared with the legacy exporter and lives in
// <internal/guid_text.hpp>; the declaration reaches this module through that header.

// .NET Guid.TryParse forms N, D, B, P and X, case-insensitive, with surrounding whitespace.
[[nodiscard]] bool tryParseGuid(StringView text, Guid& value) noexcept;

// ---------------------------------------------------------------------------- timestamp

// Milliseconds of the .NET DateTime range, years 1 to 9999 (spec/FORMAT.md, section 13). The
// public names live on Value (ADR 0010); these aliases keep the JSON module on the same literals.
inline constexpr Int64 MinDateTimeMilliseconds = Value::MinDateTimeMilliseconds;
inline constexpr Int64 MaxDateTimeMilliseconds = Value::MaxDateTimeMilliseconds;

[[nodiscard]] constexpr bool fitsDateTime(Int64 unixMilliseconds) noexcept
{
    return unixMilliseconds >= MinDateTimeMilliseconds &&
           unixMilliseconds <= MaxDateTimeMilliseconds;
}

// yyyy-MM-ddTHH:mm:ss.fffZ. Precondition, asserted in debug builds: fitsDateTime(ms).
[[nodiscard]] String formatTimestampText(Int64 unixMilliseconds);

// ISO 8601: yyyy-MM-dd, optionally followed by [T ]HH:mm[:ss[.fffffffff]] and Z or a numeric
// offset. Truncates sub-millisecond digits towards the past like the C# BJTime conversion,
// and rejects a result outside the .NET DateTime range.
[[nodiscard]] bool tryParseTimestampText(StringView text, Int64& unixMilliseconds) noexcept;

// ---------------------------------------------------------------------------- base64

[[nodiscard]] String encodeBase64(Bytes data);

enum class Base64Status : UInt8 {
    Ok = 0,
    // Not a valid base64 string (Convert.FromBase64String would throw).
    Invalid,
    // Valid, but the decoded size is over the caller's limit; nothing was allocated.
    TooLarge,
};

struct Base64Decode final {
    Base64Status status = Base64Status::Ok;
    // The decoded size, also filled for TooLarge so the caller can report the C# message.
    Size size = 0;
};

// Convert.FromBase64String semantics: standard alphabet, spaces/tabs/CR/LF ignored, correct
// padding structure required, unused padding bits not checked (.NET 8), everything else
// rejected. The decoded size is checked before anything is allocated.
[[nodiscard]] Base64Decode decodeBase64(StringView text, Size maxBytes, ByteVector& out);

} // namespace binjson2::detail
