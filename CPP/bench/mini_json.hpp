#pragma once

// Minimal JSON reader for spec/benchmarks/corpus.json (PERF-001).
//
// This is benchmark-only support code, not the library's text-JSON feature: it exists so the
// harness reads the tracked corpus file instead of pasting its bytes or metadata. It supports
// the subset the corpus needs (objects, arrays, strings with the standard escapes, numbers,
// booleans and null) and reports problems as BenchError, never as a library Result.
//
// Object key order is preserved; a duplicate key keeps both entries and find() returns the
// first one. Numbers are kept as their exact lexeme and converted by the caller where needed.

#include <binjson2/core/types.hpp>

#include <stdexcept>
#include <utility>
#include <vector>

namespace binjson2::bench {

// A corpus or harness-configuration failure. main() reports it and exits non-zero: the corpus
// is a fixture, so a missing or malformed field is a tool error, not a format error.
class BenchError final : public std::runtime_error {
public:
    explicit BenchError(const String& message);

    BenchError(const BenchError&) = default;
    BenchError& operator=(const BenchError&) = default;
    BenchError(BenchError&&) noexcept = default;
    BenchError& operator=(BenchError&&) noexcept = default;
    ~BenchError() override = default;
};

// One parsed JSON value. A passive value type: the parser builds it and the corpus loader reads
// it; the Kind selects which payload member is meaningful.
class JsonValue final {
public:
    enum class Kind : UInt8 {
        Null = 0,
        Bool,
        Number,
        String,
        Array,
        Object,
    };

    using Array = std::vector<JsonValue>;
    using Object = std::vector<std::pair<String, JsonValue>>;

    JsonValue() = default;
    JsonValue(const JsonValue&) = default;
    JsonValue& operator=(const JsonValue&) = default;
    JsonValue(JsonValue&&) noexcept = default;
    JsonValue& operator=(JsonValue&&) noexcept = default;
    ~JsonValue() = default;

    [[nodiscard]] static JsonValue boolean(bool value);
    [[nodiscard]] static JsonValue number(String lexeme);
    [[nodiscard]] static JsonValue string(String value);
    [[nodiscard]] static JsonValue array(Array items);
    [[nodiscard]] static JsonValue object(Object fields);

    [[nodiscard]] Kind kind() const noexcept { return _kind; }
    [[nodiscard]] bool isBool() const noexcept { return _kind == Kind::Bool; }
    [[nodiscard]] bool isNumber() const noexcept { return _kind == Kind::Number; }
    [[nodiscard]] bool isString() const noexcept { return _kind == Kind::String; }
    [[nodiscard]] bool isArray() const noexcept { return _kind == Kind::Array; }
    [[nodiscard]] bool isObject() const noexcept { return _kind == Kind::Object; }

    // Precondition, checked with BenchError: the value has the matching kind.
    [[nodiscard]] bool asBool() const;
    [[nodiscard]] StringView asString() const;
    // The number's exact lexeme, e.g. "1" or "-0.5".
    [[nodiscard]] StringView asNumber() const;
    [[nodiscard]] const Array& items() const;
    [[nodiscard]] const Object& fields() const;

    // Object lookup by exact key; nullptr when absent or when this is not an object.
    [[nodiscard]] const JsonValue* find(StringView key) const noexcept;
    // Same, but throws BenchError naming the missing key.
    [[nodiscard]] const JsonValue& at(StringView key) const;

private:
    Kind _kind = Kind::Null;
    bool _bool = false;
    String _text{};
    Array _items{};
    Object _fields{};
};

// Parses one complete JSON document (no trailing bytes). Throws BenchError with a 1-based line
// and column on a syntax error.
[[nodiscard]] JsonValue parseJsonDocument(StringView text);

} // namespace binjson2::bench
