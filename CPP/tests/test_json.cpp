#include "support/json.hpp"

#include "support/test_support.hpp"

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using test_support::JsonError;
using test_support::JsonValue;
using test_support::parseJson;

void checkJsonError(std::string_view text, std::size_t expectedLine, std::size_t expectedColumn)
{
    try
    {
        static_cast<void>(parseJson(text, "inline"));
        BINJSON2_CHECK_MSG(false, "expected a JsonError for: " + std::string{text});
    }
    catch (const JsonError& error)
    {
        BINJSON2_CHECK_MSG(error.line() == expectedLine,
                           "line " + std::to_string(error.line()) + " instead of " + std::to_string(expectedLine));
        BINJSON2_CHECK_MSG(error.column() == expectedColumn,
                           "column " + std::to_string(error.column()) + " instead of " + std::to_string(expectedColumn));
        BINJSON2_CHECK(error.what() != nullptr);
    }
    catch (const std::exception& unexpected)
    {
        BINJSON2_CHECK_MSG(false, std::string{"wrong exception type: "} + unexpected.what());
    }
}

} // namespace

BINJSON2_TEST(json_preserves_object_key_order)
{
    const JsonValue document = parseJson(R"({"b": 1, "a": 2, "c": 3})");
    BINJSON2_REQUIRE(document.isObject());

    const auto& fields = document.fields();
    BINJSON2_REQUIRE(fields.size() == 3);
    BINJSON2_CHECK(fields[0].first == "b");
    BINJSON2_CHECK(fields[1].first == "a");
    BINJSON2_CHECK(fields[2].first == "c");
    BINJSON2_CHECK(document.at("a").asInt64() == 2);
    BINJSON2_CHECK(document.find("missing") == nullptr);
}

BINJSON2_TEST(json_parses_integers_exactly_up_to_uint64_max)
{
    const JsonValue document = parseJson(R"([18446744073709551615, -9223372036854775808, 0, 127])");
    BINJSON2_REQUIRE(document.isArray());
    BINJSON2_REQUIRE(document.items().size() == 4);

    BINJSON2_CHECK(document.items()[0].isInteger());
    BINJSON2_CHECK(document.items()[0].asUInt64() == std::numeric_limits<std::uint64_t>::max());
    BINJSON2_CHECK(document.items()[1].asInt64() == std::numeric_limits<std::int64_t>::min());
    BINJSON2_CHECK(document.items()[2].asInt64() == 0);
    BINJSON2_CHECK(document.items()[3].asUInt64() == 127);

    bool threw = false;
    try
    {
        static_cast<void>(document.items()[0].asInt64());
    }
    catch (const std::out_of_range&)
    {
        threw = true;
    }
    BINJSON2_CHECK(threw);

    threw = false;
    try
    {
        static_cast<void>(document.items()[1].asUInt64());
    }
    catch (const std::out_of_range&)
    {
        threw = true;
    }
    BINJSON2_CHECK(threw);
}

BINJSON2_TEST(json_distinguishes_integers_from_fractions)
{
    const JsonValue document = parseJson(R"([0.1, 1e3, -2.5E-2, 3.0, 4])");
    BINJSON2_REQUIRE(document.items().size() == 5);

    BINJSON2_CHECK(!document.items()[0].isInteger());
    BINJSON2_CHECK(document.items()[0].asDouble() == 0.1);
    BINJSON2_CHECK(!document.items()[1].isInteger());
    BINJSON2_CHECK(document.items()[1].asDouble() == 1000.0);
    BINJSON2_CHECK(document.items()[2].asDouble() == -0.025);
    BINJSON2_CHECK(!document.items()[3].isInteger());
    BINJSON2_CHECK(document.items()[3].asDouble() == 3.0);
    BINJSON2_CHECK(document.items()[4].isInteger());
    BINJSON2_CHECK(document.items()[4].asInt64() == 4);
}

BINJSON2_TEST(json_decodes_escapes_and_surrogate_pairs)
{
    const JsonValue document = parseJson(R"(["a\nb", "\u00e9", "\ud83d\ude00", "\u0000", "\"\\\/"])");
    BINJSON2_REQUIRE(document.items().size() == 5);

    BINJSON2_CHECK(document.items()[0].asString() == "a\nb");
    BINJSON2_CHECK(document.items()[1].asString() == "\xC3\xA9");
    BINJSON2_CHECK(document.items()[2].asString() == "\xF0\x9F\x98\x80");
    BINJSON2_CHECK(document.items()[3].asString().size() == 1);
    BINJSON2_CHECK(document.items()[3].asString()[0] == '\0');
    BINJSON2_CHECK(document.items()[4].asString() == "\"\\/");
}

BINJSON2_TEST(json_reports_line_and_column_on_syntax_errors)
{
    checkJsonError(R"({} trailing)", 1, 4);
    checkJsonError("{\n  \"a\": 1,\n}", 3, 1);
    checkJsonError("[\n  1,\n]\n", 3, 1);
    checkJsonError("{\"a\" 1}", 1, 6);
    checkJsonError("", 1, 1);
}

BINJSON2_TEST(json_is_strict)
{
    // Leading zeroes, trailing commas, raw control characters and lone surrogates are not JSON.
    checkJsonError(R"([01])", 1, 3);
    checkJsonError(R"([1,])", 1, 4);
    checkJsonError("[\"a\nb\"]", 1, 4);
    checkJsonError(R"(["\ud83d"])", 1, 9);
    checkJsonError(R"(["\ude00"])", 1, 9);
    checkJsonError(R"(["\ud83dXX"])", 1, 9);
    checkJsonError(R"({"a": tru})", 1, 10);

    bool threw = false;
    try
    {
        static_cast<void>(parseJson(R"([1] x)"));
    }
    catch (const JsonError&)
    {
        threw = true;
    }
    BINJSON2_CHECK(threw);
}

BINJSON2_TEST(json_wrong_access_throws_logic_error)
{
    const JsonValue document = parseJson(R"({"a": 1})");

    bool threw = false;
    try
    {
        static_cast<void>(document.asString());
    }
    catch (const std::logic_error&)
    {
        threw = true;
    }
    BINJSON2_CHECK(threw);

    threw = false;
    try
    {
        static_cast<void>(document.at("missing"));
    }
    catch (const std::out_of_range&)
    {
        threw = true;
    }
    BINJSON2_CHECK(threw);
}

int main()
{
    return test_support::runAll();
}