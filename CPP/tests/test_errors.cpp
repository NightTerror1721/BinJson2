#include <binjson2/core/errors.hpp>

#include "support/test_support.hpp"

#include <array>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

using binjson2::Error;
using binjson2::ErrorCode;
using binjson2::LimitKind;
using binjson2::Result;
using binjson2::Status;

// The C# enumerator order is part of the public contract; the numeric values are stable.
constexpr std::array<std::string_view, binjson2::ErrorCodeCount> ExpectedCodeNames{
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

constexpr std::array<std::string_view, binjson2::LimitKindCount> ExpectedLimitNames{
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

} // namespace

BINJSON2_TEST(error_code_values_mirror_the_csharp_enum)
{
    static_assert(std::is_enum_v<ErrorCode>);
    static_assert(std::is_same_v<std::underlying_type_t<ErrorCode>, binjson2::UInt8>);
    static_assert(static_cast<int>(ErrorCode::None) == 0);
    static_assert(static_cast<int>(ErrorCode::Truncated) == 1);
    static_assert(static_cast<int>(ErrorCode::VarintOverflow) == 14);
    static_assert(static_cast<int>(ErrorCode::LimitExceeded) == 26);
    static_assert(static_cast<int>(ErrorCode::LegacyFormat) == 31);
    static_assert(static_cast<int>(ErrorCode::LegacyFormat) + 1 == static_cast<int>(binjson2::ErrorCodeCount));

    static_assert(std::is_enum_v<LimitKind>);
    static_assert(static_cast<int>(LimitKind::None) == 0);
    static_assert(static_cast<int>(LimitKind::DecodedBytes) == 1);
    static_assert(static_cast<int>(LimitKind::Sections) == 9);
    static_assert(static_cast<int>(LimitKind::Sections) + 1 == static_cast<int>(binjson2::LimitKindCount));

    BINJSON2_CHECK(binjson2::codeName(ErrorCode::None) == "None");
}

BINJSON2_TEST(code_and_limit_names_are_exact_and_unique)
{
    for (binjson2::Size index = 0; index < ExpectedCodeNames.size(); ++index)
    {
        const std::string_view actual = binjson2::codeName(static_cast<ErrorCode>(index));
        BINJSON2_CHECK_MSG(actual == ExpectedCodeNames[index],
                           std::string{"index "} + std::to_string(index) + " is " + std::string{actual});
        for (binjson2::Size other = index + 1; other < ExpectedCodeNames.size(); ++other)
        {
            BINJSON2_CHECK(actual != binjson2::codeName(static_cast<ErrorCode>(other)));
        }
    }

    for (binjson2::Size index = 0; index < ExpectedLimitNames.size(); ++index)
    {
        const std::string_view actual = binjson2::limitName(static_cast<LimitKind>(index));
        BINJSON2_CHECK_MSG(actual == ExpectedLimitNames[index],
                           std::string{"index "} + std::to_string(index) + " is " + std::string{actual});
    }

    BINJSON2_CHECK(binjson2::codeName(static_cast<ErrorCode>(binjson2::ErrorCodeCount)).empty());
    BINJSON2_CHECK(binjson2::limitName(static_cast<LimitKind>(binjson2::LimitKindCount)).empty());
}

BINJSON2_TEST(error_default_is_none_without_context)
{
    const Error error;
    BINJSON2_CHECK(error.code() == ErrorCode::None);
    BINJSON2_CHECK(error.limit() == LimitKind::None);
    BINJSON2_CHECK(error.offset() == Error::NoOffset);
    BINJSON2_CHECK(!error.hasOffset());
    BINJSON2_CHECK(error.path().empty());
    BINJSON2_CHECK(error.detail().empty());
    BINJSON2_CHECK(error.line() == 0);
    BINJSON2_CHECK(error.column() == 0);
    BINJSON2_CHECK(error.to_string() == "None: ");
}

BINJSON2_TEST(error_carries_code_limit_offset_path_and_detail)
{
    const Error error{ErrorCode::LimitExceeded, "Depth 65 is over the limit of 64.", 7, "$.levels[3]", LimitKind::Depth};

    BINJSON2_CHECK(error.code() == ErrorCode::LimitExceeded);
    BINJSON2_CHECK(error.limit() == LimitKind::Depth);
    BINJSON2_CHECK(error.offset() == 7);
    BINJSON2_CHECK(error.hasOffset());
    BINJSON2_CHECK(error.path() == "$.levels[3]");
    BINJSON2_CHECK(error.detail() == "Depth 65 is over the limit of 64.");
    BINJSON2_CHECK(error.to_string() ==
                   "LimitExceeded/Depth at offset 7 ($.levels[3]): Depth 65 is over the limit of 64.");
}

BINJSON2_TEST(error_without_offset_or_path_formats_like_csharp)
{
    BINJSON2_CHECK(Error{ErrorCode::Truncated, "boom"}.to_string() == "Truncated: boom");
    BINJSON2_CHECK(Error{ErrorCode::BadTag, "reserved", -1, "", LimitKind::None}.to_string() == "BadTag: reserved");
}

BINJSON2_TEST(error_keeps_json_line_and_column_out_of_the_message)
{
    const Error error{ErrorCode::JsonSyntax, "Unexpected '}'", -1, {}, LimitKind::None, 3, 17};
    BINJSON2_CHECK(error.line() == 3);
    BINJSON2_CHECK(error.column() == 17);
    BINJSON2_CHECK(error.to_string() == "JsonSyntax: Unexpected '}'");
}

BINJSON2_TEST(error_supports_long_paths_and_details)
{
    const std::string path = "$." + std::string(200, 'a');
    const std::string detail = std::string(300, 'b');
    const Error error{ErrorCode::InvalidUtf8, detail, 1234567, path};

    BINJSON2_CHECK(error.path() == path);
    BINJSON2_CHECK(error.detail() == detail);
    const std::string text = error.to_string();
    BINJSON2_CHECK(text.find(path) != std::string::npos);
    BINJSON2_CHECK(text.find(detail) != std::string::npos);
    BINJSON2_CHECK(text.rfind("InvalidUtf8 at offset 1234567 (", 0) == 0);
}

BINJSON2_TEST(error_value_semantics)
{
    const Error error{ErrorCode::DuplicateKey, "two fields named x", 12, "$"};
    Error copy = error;
    BINJSON2_CHECK(copy == error);

    copy = Error{ErrorCode::DuplicateKey, "two fields named x", 12, "$"};
    BINJSON2_CHECK(copy == error);

    Error moved = std::move(copy);
    BINJSON2_CHECK(moved == error);

    BINJSON2_CHECK(error != Error{ErrorCode::DuplicateKey, "two fields named y", 12, "$"});
    BINJSON2_CHECK(error != Error{ErrorCode::DuplicateKey, "two fields named x", 13, "$"});
}

BINJSON2_TEST(result_carries_success_and_error)
{
    Result<int> success = 42;
    BINJSON2_REQUIRE(success.has_value());
    BINJSON2_CHECK(*success == 42);

    Result<int> failure = std::unexpected(Error{ErrorCode::BadTag, "reserved tag 0x14", 5, "$"});
    BINJSON2_REQUIRE(!failure.has_value());
    BINJSON2_CHECK(failure.error().code() == ErrorCode::BadTag);
    BINJSON2_CHECK(failure.error().offset() == 5);
    BINJSON2_CHECK(failure.error().to_string() == "BadTag at offset 5 ($): reserved tag 0x14");

    Status ok;
    BINJSON2_CHECK(ok.has_value());

    Status bad = std::unexpected(Error{ErrorCode::TrailingBytes, "1 byte left", 9});
    BINJSON2_REQUIRE(!bad.has_value());
    BINJSON2_CHECK(bad.error().code() == ErrorCode::TrailingBytes);
}

int main()
{
    return test_support::runAll();
}