#pragma once

// The typed-notation value model of spec/vectors/README.md, for the conformance tests only.
//
// The vector files describe every value as an explicit JSON array so integer/float and
// 32/64-bit distinctions are never ambiguous. This header turns that notation into a typed
// model that a future writer/reader conformance runner can compare against, and a formatter
// for failure messages.
//
// Design notes:
//   * integers keep the sign and the exact magnitude instead of a double or a signed 64-bit
//     value, because the format's range is -2^63 .. 2^64-1;
//   * f32/f64 keep their bits, not their numeric value, so NaN payloads and -0 survive;
//   * objects keep key order and reject duplicate keys;
//   * structs and blocks are validated against the vector registry, and extensions against
//     the vector extension list, so a typo in the generator is a test failure and not a
//     silent mismatch;
//   * guids are stored in .NET Guid.TryWriteBytes order, the order the format uses.
//
// This is test support: it may use std types directly, like json.hpp and vectors.hpp, and it
// is deliberately not the library's DOM value type.

#include "json.hpp"
#include "vectors.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace test_support {

// Malformed typed notation (or an unregistered type id) in a vector file. A test-support
// error, never a format error: the vectors are test data. The message names the case and the
// notation tag so a failure points at the exact entry.
class TypedValueError final : public std::runtime_error {
public:
    TypedValueError(std::string caseName, std::string tag, std::string detail);
    TypedValueError(const TypedValueError&) = default;
    TypedValueError& operator=(const TypedValueError&) = default;
    TypedValueError(TypedValueError&&) noexcept = default;
    TypedValueError& operator=(TypedValueError&&) noexcept = default;
    ~TypedValueError() override = default;

    [[nodiscard]] const std::string& caseName() const noexcept { return _caseName; }
    [[nodiscard]] const std::string& tag() const noexcept { return _tag; }

private:
    std::string _caseName;
    std::string _tag;
};

class TypedValue final {
public:
    enum class Kind : std::uint8_t {
        Null,
        Bool,
        Int,
        Float32,
        Float64,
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

    TypedValue() = default;
    TypedValue(const TypedValue&) = default;
    TypedValue& operator=(const TypedValue&) = default;
    TypedValue(TypedValue&&) noexcept = default;
    TypedValue& operator=(TypedValue&&) noexcept = default;
    ~TypedValue() = default;

    [[nodiscard]] static TypedValue null();
    [[nodiscard]] static TypedValue boolean(bool value);
    // negative is ignored for a zero magnitude so that -0 and 0 are the same integer.
    [[nodiscard]] static TypedValue integer(bool negative, std::uint64_t magnitude);
    [[nodiscard]] static TypedValue float32(std::uint32_t bits);
    [[nodiscard]] static TypedValue float64(std::uint64_t bits);
    [[nodiscard]] static TypedValue string(std::string text);
    [[nodiscard]] static TypedValue binary(std::vector<std::uint8_t> bytes);
    [[nodiscard]] static TypedValue array(std::vector<TypedValue> elements);
    [[nodiscard]] static TypedValue object(std::vector<std::string> keys,
                                           std::vector<TypedValue> values);
    [[nodiscard]] static TypedValue typedArray(std::string elementType,
                                               std::vector<TypedValue> elements);
    [[nodiscard]] static TypedValue structValue(std::uint32_t typeId,
                                                std::vector<std::string> fieldNames,
                                                std::vector<TypedValue> fieldValues);
    [[nodiscard]] static TypedValue block(std::uint32_t typeId, std::vector<TypedValue> records);
    [[nodiscard]] static TypedValue extension(std::uint32_t typeId,
                                              std::vector<std::uint8_t> payload);
    [[nodiscard]] static TypedValue guid(std::vector<std::uint8_t> bytes);
    [[nodiscard]] static TypedValue timestamp(bool negative, std::uint64_t magnitude);

    [[nodiscard]] Kind kind() const noexcept { return _kind; }

    // Kind-specific accessors. They read the member that kind defines; the parser only builds
    // well-formed values, so they carry no failure channel.
    [[nodiscard]] bool boolValue() const noexcept { return _bool; }
    // Int and Timestamp: sign plus magnitude in 0 .. 2^63 (Int can reach 2^64-1).
    [[nodiscard]] bool integerIsNegative() const noexcept { return _integerNegative; }
    [[nodiscard]] std::uint64_t integerMagnitude() const noexcept { return _integerMagnitude; }
    [[nodiscard]] std::uint32_t float32Bits() const noexcept { return _float32Bits; }
    [[nodiscard]] std::uint64_t float64Bits() const noexcept { return _float64Bits; }
    // String value, or the element type of a typed array.
    [[nodiscard]] const std::string& text() const noexcept { return _text; }
    // Binary, Guid and Extension payloads.
    [[nodiscard]] const std::vector<std::uint8_t>& bytes() const noexcept { return _bytes; }
    // Array elements, typed-array elements, block records, or object/struct member values.
    [[nodiscard]] const std::vector<TypedValue>& elements() const noexcept { return _values; }
    // Object keys or struct field names, in encoding order.
    [[nodiscard]] const std::vector<std::string>& memberNames() const noexcept { return _names; }
    // Registered-type ids are std::uint32_t: the C# id space is a positive `int` and no vector
    // or registry id exceeds 40. The binary format encodes ids as varints (up to 64 bits), but
    // the test model deliberately keeps the C#-compatible bound instead of widening the id.
    [[nodiscard]] std::uint32_t typeId() const noexcept { return _typeId; }

    friend bool operator==(const TypedValue&, const TypedValue&) = default;

private:
    Kind _kind = Kind::Null;
    bool _bool = false;
    bool _integerNegative = false;
    std::uint32_t _typeId = 0;
    std::uint32_t _float32Bits = 0;
    std::uint64_t _float64Bits = 0;
    std::uint64_t _integerMagnitude = 0;
    std::string _text{};
    std::vector<std::uint8_t> _bytes{};
    std::vector<std::string> _names{};
    std::vector<TypedValue> _values{};
};

// Canonical, compact, valid JSON in the typed notation. Formatting then parsing must produce
// an equal model; f32/f64 use the little-endian hex string so every bit pattern survives.
[[nodiscard]] std::string formatTypedValue(const TypedValue& value);

// The canonical text (the C# BJCanonical.Dump / tools/gen_selftest.py notation) of a
// typed-notation value, written from this model rather than from the library: the independent
// oracle of the diagnostics and vector tests. `set` supplies the registry layout, so a struct's
// and a block's record bytes are packed here (not read back from an encoder).
[[nodiscard]] std::string formatCanonicalText(const TypedValue& value, const VectorSet& set);

// The registry entry of `typeId`, or std::runtime_error (`role` names the caller). The vector
// files always list the types a value refers to, so a missing id is a vector-support error.
[[nodiscard]] const VectorType& requireVectorType(const VectorSet& set, std::uint32_t typeId,
                                                  std::string_view role);

// Bytes of one registry field type (spec/FORMAT.md, section 7.1): int8/uint8/bool8 are 1,
// int16/uint16 2, int32/uint32/float32 4, int64/uint64/float64 8. Shared by the writer and
// reader bridges. Throws std::runtime_error for an unknown type name.
[[nodiscard]] std::size_t fieldSize(std::string_view type);

// Byte size of one record of `type`: the sum of its field sizes, little-endian, no padding.
[[nodiscard]] std::size_t recordSize(const VectorType& type);

// The signed 64-bit value of an Int or Timestamp model value (the vector notation's
// sign + magnitude). Throws std::runtime_error when the magnitude does not fit; `role` names the
// value in the message.
[[nodiscard]] std::int64_t typedInt64(const TypedValue& value, std::string_view role);

// The packed record of a struct value against its registry layout. Throws std::runtime_error
// (or TypedValueError from the notation parser) when the model does not match the layout.
[[nodiscard]] std::vector<std::uint8_t> packRecord(const TypedValue& record,
                                                   const VectorType& type);

// Parses one typed-notation node. `set` supplies the registry and extension ids; `caseName`
// appears in TypedValueError so a malformed vector names the case and the tag.
[[nodiscard]] TypedValue parseTypedValue(const JsonValue& node, const VectorSet& set,
                                         std::string_view caseName);

} // namespace test_support
