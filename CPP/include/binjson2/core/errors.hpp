#pragma once

#include <binjson2/core/types.hpp>

#include <array>
#include <cassert>
#include <expected>
#include <string>
#include <string_view>
#include <utility>

namespace binjson2 {

// Stable code of every data error (spec/FORMAT.md, section 12). Applications branch on the
// code, never on the message. The values mirror C# BJErrorCode exactly; do not reorder.
enum class ErrorCode : UInt8 {
    None = 0,
    Truncated,
    BadMagic,
    UnsupportedContainerVersion,
    UnknownFlags,
    ReservedNotZero,
    LengthMismatch,
    HashMismatch,
    HmacMismatch,
    HmacKeyRequired,
    DecompressionFailed,
    KindMismatch,
    BadTag,
    ReservedTag,
    VarintOverflow,
    InvalidUtf8,
    KeyIndexOutOfRange,
    DuplicateKeyDefinition,
    DuplicateKey,
    StringIndexOutOfRange,
    BadElementType,
    TypedArrayLengthMismatch,
    UnknownType,
    CustomTypeMismatch,
    StructSizeMismatch,
    BadSection,
    LimitExceeded,
    TrailingBytes,
    TypeMismatch,
    NumberOutOfRange,
    JsonSyntax,
    LegacyFormat,
};

// Which limit of ReadLimits an ErrorCode::LimitExceeded refers to. Mirrors C# BJLimitKind.
enum class LimitKind : UInt8 {
    None = 0,
    DecodedBytes,
    Depth,
    StringBytes,
    BinaryBytes,
    ContainerCount,
    Keys,
    Strings,
    Nodes,
    Sections,
};

inline constexpr Size ErrorCodeCount = 32;
inline constexpr Size LimitKindCount = 10;

// PascalCase name, identical to the C# enumerator and to the "error" string of the shared
// vectors. Out-of-range values return an empty view instead of reading past the table.
[[nodiscard]] constexpr StringView codeName(ErrorCode code) noexcept;
[[nodiscard]] constexpr StringView limitName(LimitKind limit) noexcept;

namespace detail {

inline constexpr std::array<StringView, ErrorCodeCount> ErrorCodeNames{
    "None",
    "Truncated",
    "BadMagic",
    "UnsupportedContainerVersion",
    "UnknownFlags",
    "ReservedNotZero",
    "LengthMismatch",
    "HashMismatch",
    "HmacMismatch",
    "HmacKeyRequired",
    "DecompressionFailed",
    "KindMismatch",
    "BadTag",
    "ReservedTag",
    "VarintOverflow",
    "InvalidUtf8",
    "KeyIndexOutOfRange",
    "DuplicateKeyDefinition",
    "DuplicateKey",
    "StringIndexOutOfRange",
    "BadElementType",
    "TypedArrayLengthMismatch",
    "UnknownType",
    "CustomTypeMismatch",
    "StructSizeMismatch",
    "BadSection",
    "LimitExceeded",
    "TrailingBytes",
    "TypeMismatch",
    "NumberOutOfRange",
    "JsonSyntax",
    "LegacyFormat",
};

inline constexpr std::array<StringView, LimitKindCount> LimitKindNames{
    "None",
    "DecodedBytes",
    "Depth",
    "StringBytes",
    "BinaryBytes",
    "ContainerCount",
    "Keys",
    "Strings",
    "Nodes",
    "Sections",
};

} // namespace detail

[[nodiscard]] constexpr StringView codeName(ErrorCode code) noexcept
{
    const auto index = static_cast<Size>(static_cast<UInt8>(code));
    return index < detail::ErrorCodeNames.size() ? detail::ErrorCodeNames[index] : StringView{};
}

[[nodiscard]] constexpr StringView limitName(LimitKind limit) noexcept
{
    const auto index = static_cast<Size>(static_cast<UInt8>(limit));
    return index < detail::LimitKindNames.size() ? detail::LimitKindNames[index] : StringView{};
}

// One data error: what failed, which limit, where, and the human-readable detail. It is a
// value type so it can be stored, compared and returned inside a Result.
//
// path is built only when an error is created, so it may allocate; the success path of a
// reader never formats a path. Short paths such as "$.levels[3].x" fit in the small-string
// buffer of std::string and do not allocate at all.
class Error final {
public:
    // Offset used when the failure has no byte position (typed access, writer misuse).
    static constexpr Int64 NoOffset = -1;
    // line and column are 1-based for text-JSON errors and 0 when they do not apply.
    explicit Error(ErrorCode code,
                   String detail = {},
                   Int64 offset = NoOffset,
                   String path = {},
                   LimitKind limit = LimitKind::None,
                   Int32 line = 0,
                   Int32 column = 0)
        : _offset{offset}, _line{line}, _column{column}, _code{code}, _limit{limit},
          _path{std::move(path)}, _detail{std::move(detail)}
    {
    }

    Error() = default;
    Error(const Error&) = default;
    Error& operator=(const Error&) = default;
    Error(Error&&) noexcept = default;
    Error& operator=(Error&&) noexcept = default;
    ~Error() = default;

    [[nodiscard]] ErrorCode code() const noexcept { return _code; }
    [[nodiscard]] LimitKind limit() const noexcept { return _limit; }
    [[nodiscard]] Int64 offset() const noexcept { return _offset; }
    [[nodiscard]] StringView path() const noexcept { return _path; }
    [[nodiscard]] StringView detail() const noexcept { return _detail; }
    [[nodiscard]] Int32 line() const noexcept { return _line; }
    [[nodiscard]] Int32 column() const noexcept { return _column; }

    [[nodiscard]] bool hasOffset() const noexcept { return _offset >= 0; }
    [[nodiscard]] bool hasPath() const noexcept { return !_path.empty(); }

    // Same shape as the C# BJFormatException message:
    //   Code[/Limit][ at offset N][ (path)]: detail
    // Line and column stay out of the message (C# does the same); read line()/column().
    [[nodiscard]] String to_string() const;

    friend bool operator==(const Error&, const Error&) = default;

private:
    Int64 _offset = NoOffset;
    Int32 _line = 0;
    Int32 _column = 0;
    ErrorCode _code = ErrorCode::None;
    LimitKind _limit = LimitKind::None;
    String _path{};
    String _detail{};
};

// Public result type: no exception crosses the library boundary for a data error.
template <class T>
using Result = std::expected<T, Error>;

using Status = Result<void>;

} // namespace binjson2

// Programmer error (the C# InvalidOperationException / ArgumentException family) is a
// contract violation, not a data error: it never produces an Error and is never reported
// through a Result. Debug builds assert; release builds rely on the documented precondition.
// See docs/decisions/0005-cpp-error-model.md.
#ifndef BINJSON2_ASSERT
#define BINJSON2_ASSERT(condition) assert((condition))
#endif
