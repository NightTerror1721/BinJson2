#pragma once

// A typed array (spec/FORMAT.md, section 6): many values of one element type, stored compactly.
// The C# reference is BJTypedArray.
//
// Immutable after construction. Integers are stored as Int64; floats keep their bits; bools
// are stored one byte per element (the wire form packs them into bits, and the writer does the
// packing). Equality compares the element type and the elements, floats by their bits, so the
// same NaN payload is equal and 0 != -0. A Value shares the typed array; there is no mutation.
//
// The typed views (`boolValues`, `int64Values`, ...) are the C# As*Span methods: requesting a
// view of another element type is `TypeMismatch`. Precondition, asserted in debug builds: the
// index of `at` is smaller than size().

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/guid.hpp>
#include <binjson2/io/element_type.hpp>

#include <memory>
#include <span>
#include <variant>
#include <vector>

namespace binjson2 {

class Array;
class Value;

class TypedArray final {
public:
    // A typed array always has an element type; there is no empty default.
    TypedArray() = delete;
    TypedArray(const TypedArray&) = default;
    TypedArray& operator=(const TypedArray&) = default;
    TypedArray(TypedArray&&) noexcept = default;
    TypedArray& operator=(TypedArray&&) noexcept = default;
    ~TypedArray() = default;

    // ------------------------------------------------------------------ construction (copies)

    [[nodiscard]] static TypedArray fromBools(std::span<const bool> values);
    [[nodiscard]] static TypedArray fromInt32(std::span<const Int32> values);
    [[nodiscard]] static TypedArray fromInt64(std::span<const Int64> values);
    [[nodiscard]] static TypedArray fromFloat32(std::span<const Float32> values);
    [[nodiscard]] static TypedArray fromFloat64(std::span<const Float64> values);
    // None of the strings may contain invalid UTF-8 when it is written; the format requires
    // valid UTF-8 (section 6 and 10).
    [[nodiscard]] static TypedArray fromStrings(std::span<const StringView> values);
    [[nodiscard]] static TypedArray fromGuids(std::span<const Guid> values);

    // Take ownership of an already-typed element vector (the DOM reader and large builders).
    // Precondition for bools, asserted in debug builds: every byte is 0 or 1.
    [[nodiscard]] static TypedArray fromBools(std::vector<UInt8> values);
    [[nodiscard]] static TypedArray fromInt64(std::vector<Int64> values);
    [[nodiscard]] static TypedArray fromFloat32(std::vector<Float32> values);
    [[nodiscard]] static TypedArray fromFloat64(std::vector<Float64> values);
    [[nodiscard]] static TypedArray fromStrings(std::vector<String> values);
    [[nodiscard]] static TypedArray fromGuids(std::vector<Guid> values);

    // ------------------------------------------------------------------ access

    [[nodiscard]] ElementType elementType() const noexcept { return _elementType; }
    [[nodiscard]] Size size() const noexcept;

    // Element `index` as a value. Precondition: index < size().
    [[nodiscard]] Value at(Size index) const;

    // A normal array with the same elements.
    [[nodiscard]] std::shared_ptr<Array> toArray() const;

    // The elements, when this array has that element type; TypeMismatch otherwise.
    [[nodiscard]] Result<std::span<const UInt8>> boolValues() const;
    [[nodiscard]] Result<std::span<const Int64>> int64Values() const;
    [[nodiscard]] Result<std::span<const Float32>> float32Values() const;
    [[nodiscard]] Result<std::span<const Float64>> float64Values() const;
    [[nodiscard]] Result<std::span<const String>> stringValues() const;
    [[nodiscard]] Result<std::span<const Guid>> guidValues() const;

    // ------------------------------------------------------------------ equality

    [[nodiscard]] bool equals(const TypedArray& other) const noexcept;
    // Equality-consistent hash of the element type, the count and the first 16 elements.
    [[nodiscard]] UInt64 hash() const noexcept;

    friend bool operator==(const TypedArray& left, const TypedArray& right) noexcept
    {
        return left.equals(right);
    }

private:
    using BoolStorage = std::vector<UInt8>;
    using IntStorage = std::vector<Int64>;
    using Float32Storage = std::vector<Float32>;
    using Float64Storage = std::vector<Float64>;
    using StringStorage = std::vector<String>;
    using GuidStorage = std::vector<Guid>;
    using Storage = std::variant<BoolStorage, IntStorage, Float32Storage, Float64Storage,
                                 StringStorage, GuidStorage>;

    TypedArray(ElementType elementType, Storage data) noexcept;

    ElementType _elementType = ElementType::Bool;
    Storage _data{};
};

} // namespace binjson2
