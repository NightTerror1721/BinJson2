#pragma once

// One record of a registered struct (tag 10, spec/FORMAT.md, section 7.2). The C# reference is
// BJStruct.
//
// Immutable. The record bytes are owned and packed little-endian without padding. When the
// reader knew the type (its size was checked against the layout), `type()` returns the
// registered type and the record can be read field by field; otherwise the struct is opaque
// and is written back unchanged.
//
// The registered type is not owned: the TypeRegistry must outlive every DOM value that
// references it. Typed conversion to a C++ struct is PORT-012b.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/value.hpp>

#include <memory>
#include <vector>

namespace binjson2 {

class RegisteredType;

class StructValue final {
public:
    StructValue() = delete;
    StructValue(const StructValue&) = default;
    StructValue& operator=(const StructValue&) = default;
    StructValue(StructValue&&) noexcept = default;
    StructValue& operator=(StructValue&&) noexcept = default;
    ~StructValue() = default;

    // Copies the record. Preconditions, asserted in debug builds: typeId is 1..2^31-1; when
    // `type` is given it is a struct with the same id and record size.
    [[nodiscard]] static StructValue fromRaw(UInt32 typeId, Bytes record,
                                             const RegisteredType* type = nullptr);

    [[nodiscard]] UInt32 typeId() const noexcept { return _typeId; }
    // The registered type, or nullptr when the struct is opaque.
    [[nodiscard]] const RegisteredType* type() const noexcept { return _type; }
    [[nodiscard]] Size size() const noexcept { return _data.size(); }
    [[nodiscard]] Bytes data() const noexcept { return Bytes{_data.data(), _data.size()}; }

    // Field `name` as a DOM value: UnknownType when the type is unknown. Precondition,
    // asserted in debug builds: the known layout has that field.
    [[nodiscard]] Result<Value> field(StringView name) const;
    // The fields as an object with one field per layout field, in order. UnknownType when the
    // type is unknown.
    [[nodiscard]] Result<Object> toObject() const;

    [[nodiscard]] bool equals(const StructValue& other) const noexcept;
    [[nodiscard]] UInt64 hash() const noexcept;

    friend bool operator==(const StructValue& left, const StructValue& right) noexcept
    {
        return left.equals(right);
    }

private:
    StructValue(UInt32 typeId, ByteVector data, const RegisteredType* type) noexcept;

    UInt32 _typeId = 0;
    ByteVector _data{};
    const RegisteredType* _type = nullptr;
};

} // namespace binjson2
