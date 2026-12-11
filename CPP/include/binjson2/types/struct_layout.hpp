#pragma once

// Ordered fields of a registered struct (spec/FORMAT.md, section 7.1): little-endian, packed
// without padding. The C# reference is BJStructLayout plus BJField.
//
// A layout is immutable. `create` validates it; an invalid layout is a caller error and asserts
// in debug builds (ADR 0005, section 7), never an ErrorCode. `getField`/`setField` are the
// tools/JSON path: they read and write one field of a record without knowing the C++ type and
// report TypeMismatch/NumberOutOfRange exactly where the C# BJStructLayout.SetField throws
// those codes. A record shorter than the layout is a caller error (asserted).
//
// The empty layout (`StructLayout{}`) has no fields and size 0. It exists only as the placeholder
// of an extension in a TypeRegistry; a registered struct needs `create`.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/types/field_type.hpp>

#include <initializer_list>
#include <span>
#include <vector>

namespace binjson2 {

// One field of a layout. A passive aggregate: the layout factory owns the invariant.
struct Field final {
    String name{};
    FieldType type = FieldType::Int8;

    // Byte offset inside the record (fields are packed, without padding).
    Size offset = 0;

    [[nodiscard]] Size size() const noexcept { return fieldTypeSize(type); }
};

// Input of StructLayout::create: a name and a type; the offset follows from the order.
struct FieldSpec final {
    StringView name{};
    FieldType type = FieldType::Int8;
};

// One field value for the type-erased record tools: a bool, an integer (-2^63 .. 2^64-1), or
// IEEE float bits. It mirrors the C# BJValue kinds SetField accepts.
class FieldValue final {
public:
    enum class Kind : UInt8 {
        Bool = 1,
        Int64,
        UInt64,
        Float32,
        Float64,
    };

    // The boolean false. Every other value comes from a factory.
    FieldValue() = default;

    FieldValue(const FieldValue&) = default;
    FieldValue& operator=(const FieldValue&) = default;
    FieldValue(FieldValue&&) noexcept = default;
    FieldValue& operator=(FieldValue&&) noexcept = default;
    ~FieldValue() = default;

    [[nodiscard]] static FieldValue boolean(bool value) noexcept;
    [[nodiscard]] static FieldValue int64(Int64 value) noexcept;
    // Int64 kind when the value fits, UInt64 otherwise (like the C# FromUInt64).
    [[nodiscard]] static FieldValue uint64(UInt64 value) noexcept;
    [[nodiscard]] static FieldValue float32(Float32 value) noexcept;
    // Stores the bits unchanged, so NaN payloads and -0 survive.
    [[nodiscard]] static FieldValue float32Bits(UInt32 bits) noexcept;
    [[nodiscard]] static FieldValue float64(Float64 value) noexcept;
    [[nodiscard]] static FieldValue float64Bits(UInt64 bits) noexcept;

    [[nodiscard]] Kind kind() const noexcept { return _kind; }
    [[nodiscard]] bool isBool() const noexcept { return _kind == Kind::Bool; }
    // True for the Int64 and UInt64 kinds; false for bools and floats.
    [[nodiscard]] bool isInteger() const noexcept
    {
        return _kind == Kind::Int64 || _kind == Kind::UInt64;
    }
    [[nodiscard]] bool isNumber() const noexcept
    {
        return isInteger() || _kind == Kind::Float32 || _kind == Kind::Float64;
    }
    // Precondition: isBool().
    [[nodiscard]] bool asBool() const noexcept;

    // The C# TryGet* rules: int64 only for the Int64 kind, uint64 also for a non-negative
    // Int64, and floats for any number. A failed conversion leaves the out value untouched.
    [[nodiscard]] bool tryGetInt64(Int64& value) const noexcept;
    [[nodiscard]] bool tryGetUInt64(UInt64& value) const noexcept;
    [[nodiscard]] bool tryGetFloat32(Float32& value) const noexcept;
    [[nodiscard]] bool tryGetFloat64(Float64& value) const noexcept;
    // The stored IEEE bits, without a float round trip; false for any other kind.
    [[nodiscard]] bool tryGetFloat32Bits(UInt32& bits) const noexcept;
    [[nodiscard]] bool tryGetFloat64Bits(UInt64& bits) const noexcept;

private:
    FieldValue(UInt64 bits, Kind kind) noexcept : _bits{bits}, _kind{kind} {}

    UInt64 _bits = 0;
    Kind _kind = Kind::Bool;
};

class StructLayout final {
public:
    // Most fields a layout may have, and the longest field name.
    static constexpr Size MaxFields = 256;
    static constexpr Size MaxFieldNameLength = 64;
    // indexOf result for a name the layout does not have (the C# -1).
    static constexpr Size Npos = static_cast<Size>(-1);

    // Empty layout: no fields, size 0. Only an extension's registry entry uses it.
    StructLayout() = default;

    StructLayout(const StructLayout&) = default;
    StructLayout& operator=(const StructLayout&) = default;
    StructLayout(StructLayout&&) noexcept = default;
    StructLayout& operator=(StructLayout&&) noexcept = default;
    ~StructLayout() = default;

    // 1 to 64 characters of [A-Za-z0-9_], not starting with a digit.
    [[nodiscard]] static bool isValidFieldName(StringView name) noexcept;

    // The whole factory precondition: 1..MaxFields fields, valid names and types, no duplicate.
    [[nodiscard]] static bool isValid(std::span<const FieldSpec> fields) noexcept;

    // A layout with these fields in this order. Invalid input is a caller error (asserted).
    [[nodiscard]] static StructLayout create(std::span<const FieldSpec> fields);
    [[nodiscard]] static StructLayout create(std::initializer_list<FieldSpec> fields);

    // Record size in bytes: the sum of the field sizes.
    [[nodiscard]] Size size() const noexcept { return _size; }
    [[nodiscard]] Size fieldCount() const noexcept { return _fields.size(); }
    // Precondition: index < fieldCount().
    [[nodiscard]] const Field& field(Size index) const noexcept;
    [[nodiscard]] std::span<const Field> fields() const noexcept
    {
        return std::span<const Field>{_fields.data(), _fields.size()};
    }
    // Number of the field, or Npos.
    [[nodiscard]] Size indexOf(StringView name) const noexcept;

    // Field `index` of `record` as a value. Precondition: record.size() >= size().
    [[nodiscard]] FieldValue getField(Bytes record, Size index) const;
    // Stores `value` in field `index`. TypeMismatch or NumberOutOfRange exactly where the C#
    // SetField reports them. Precondition: record.size() >= size().
    [[nodiscard]] Status setField(MutableBytes record, Size index, const FieldValue& value) const;

private:
    std::vector<Field> _fields{};
    Size _size = 0;
};

} // namespace binjson2
