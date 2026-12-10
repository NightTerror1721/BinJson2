#pragma once

// Strict JSON reader for the shared vector files (spec/vectors/*.json).
//
// This is test-support code, not the library's text-JSON feature: it exists so the C++
// tests consume the generator's output instead of pasting expected values. Its contract:
//
//   * object key order is preserved;
//   * integers are kept as their exact lexeme and parsed with std::from_chars, never
//     through double, so 18446744073709551615 survives;
//   * fractional/exponent numbers are exposed as double;
//   * \uXXXX escapes, including surrogate pairs, decode to UTF-8;
//   * trailing garbage is rejected;
//   * syntax errors carry a 1-based line and column.
//
// Only the subset the vectors use is supported: no comments, no trailing commas, no NaN.

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace test_support {

class JsonError final : public std::runtime_error {
public:
    JsonError(std::string message, std::size_t line, std::size_t column);
    JsonError(const JsonError&) = default;
    JsonError& operator=(const JsonError&) = default;
    JsonError(JsonError&&) noexcept = default;
    JsonError& operator=(JsonError&&) noexcept = default;
    ~JsonError() override = default;

    [[nodiscard]] std::size_t line() const noexcept { return _line; }
    [[nodiscard]] std::size_t column() const noexcept { return _column; }

private:
    std::size_t _line;
    std::size_t _column;
};

class JsonValue final {
public:
    enum class Kind {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object,
    };

    JsonValue() = default;
    JsonValue(const JsonValue&) = default;
    JsonValue& operator=(const JsonValue&) = default;
    JsonValue(JsonValue&&) noexcept = default;
    JsonValue& operator=(JsonValue&&) noexcept = default;
    ~JsonValue() = default;

    static JsonValue makeBool(bool value);
    static JsonValue makeNumber(std::string lexeme, bool integer);
    static JsonValue makeString(std::string value);
    static JsonValue makeArray(std::vector<JsonValue> items);
    static JsonValue makeObject(std::vector<std::pair<std::string, JsonValue>> fields);

    [[nodiscard]] Kind kind() const noexcept { return _kind; }
    [[nodiscard]] bool isNull() const noexcept { return _kind == Kind::Null; }
    [[nodiscard]] bool isBool() const noexcept { return _kind == Kind::Bool; }
    [[nodiscard]] bool isNumber() const noexcept { return _kind == Kind::Number; }
    [[nodiscard]] bool isString() const noexcept { return _kind == Kind::String; }
    [[nodiscard]] bool isArray() const noexcept { return _kind == Kind::Array; }
    [[nodiscard]] bool isObject() const noexcept { return _kind == Kind::Object; }

    // True for a number written without '.', 'e' or 'E'.
    [[nodiscard]] bool isInteger() const noexcept { return _kind == Kind::Number && _integer; }

    [[nodiscard]] bool asBool() const;
    [[nodiscard]] std::int64_t asInt64() const;
    [[nodiscard]] std::uint64_t asUInt64() const;
    [[nodiscard]] double asDouble() const;
    [[nodiscard]] std::string_view asString() const;
    [[nodiscard]] const std::vector<JsonValue>& items() const;
    [[nodiscard]] const std::vector<std::pair<std::string, JsonValue>>& fields() const;

    // Object lookup by exact key; null when the key is absent (or the value is not an object).
    [[nodiscard]] const JsonValue* find(std::string_view key) const noexcept;
    // Same, but throws std::out_of_range with the key in the message when absent.
    [[nodiscard]] const JsonValue& at(std::string_view key) const;

private:
    Kind _kind = Kind::Null;
    bool _integer = false;
    bool _bool = false;
    std::string _text;
    std::vector<JsonValue> _items;
    std::vector<std::pair<std::string, JsonValue>> _fields;
};

// Parses a complete JSON document. source is only used in error messages.
[[nodiscard]] JsonValue parseJson(std::string_view text, std::string_view source = {});

} // namespace test_support
