#pragma once

// One record of a registered struct (tag 10, spec/FORMAT.md, section 7.2). The C# reference is
// BJStruct (with BJStructType<T> for the typed view).
//
// Immutable. The record bytes are owned and packed little-endian without padding. When the
// reader knew the type (its size was checked against the layout), `type()` returns the
// registered type and the record can be read field by field; otherwise the struct is opaque
// and is written back unchanged.
//
// The registered type is not owned: the TypeRegistry must outlive every DOM value that
// references it.
//
// Typed access (ADR 0010): fromTyped<T> copies the bytes of a trivially copyable T whose memory
// layout is exactly the record; as<T>() reads them back when this value was read with the type
// registered; as<T>(registry) additionally resolves T by type and checks the id and size. The
// caller promises field order and padding, exactly like the C# BJStructType<T>; a wrong size is
// StructSizeMismatch or a registration precondition, never a reinterpret_cast.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/types/registry.hpp>

#include <cstring>
#include <type_traits>
#include <utility>

namespace binjson2 {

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

    // Copies sizeof(T) bytes of `value`. Preconditions, asserted in debug builds: `type` is a
    // registered struct bound to T with the same record size (the C# BJStruct.Create<T>).
    template <class T>
    [[nodiscard]] static StructValue fromTyped(const RegisteredType& type, const T& value)
    {
        static_assert(std::is_trivially_copyable_v<T>,
                      "A typed struct must be trivially copyable (the C# unmanaged rule).");
        BINJSON2_ASSERT(type.kind() == RegisteredKind::Struct);
        BINJSON2_ASSERT(type.isType<T>());
        BINJSON2_ASSERT(type.size() == sizeof(T));

        ByteVector data(sizeof(T), Byte{0});
        std::memcpy(data.data(), &value, sizeof(T));
        return StructValue{type.id(), std::move(data), &type};
    }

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

    // The record as T. UnknownType when this value was read without a registry; CustomTypeMismatch
    // when the registered type is bound to another C++ type (the C# BJStruct.As<T>).
    template <class T>
    [[nodiscard]] Result<T> as() const
    {
        static_assert(std::is_trivially_copyable_v<T>,
                      "A typed struct must be trivially copyable (the C# unmanaged rule).");
        if (_type == nullptr)
        {
            return std::unexpected(unknownTypeError());
        }
        if (!_type->isType<T>())
        {
            return std::unexpected(typeMismatchError());
        }
        return readRecord<T>();
    }

    // The record as T, resolved through `types` by the C++ type. Precondition, asserted in debug
    // builds: T is registered as a struct. CustomTypeMismatch for another id, StructSizeMismatch
    // for another record size (the C# BJStruct.As<T>(registry)).
    template <class T>
    [[nodiscard]] Result<T> as(const TypeRegistry& types) const
    {
        static_assert(std::is_trivially_copyable_v<T>,
                      "A typed struct must be trivially copyable (the C# unmanaged rule).");
        const RegisteredType& type = types.getStruct<T>();
        if (type.id() != _typeId)
        {
            return std::unexpected(registryMismatchError(type));
        }
        if (type.size() != _data.size())
        {
            return std::unexpected(recordSizeMismatchError(type));
        }
        return readRecord<T>();
    }

    [[nodiscard]] bool equals(const StructValue& other) const noexcept;
    [[nodiscard]] UInt64 hash() const noexcept;

    friend bool operator==(const StructValue& left, const StructValue& right) noexcept
    {
        return left.equals(right);
    }

private:
    StructValue(UInt32 typeId, ByteVector data, const RegisteredType* type) noexcept;

    [[nodiscard]] Error unknownTypeError() const;
    [[nodiscard]] Error typeMismatchError() const;
    [[nodiscard]] Error registryMismatchError(const RegisteredType& type) const;
    [[nodiscard]] Error recordSizeMismatchError(const RegisteredType& type) const;

    // Precondition, asserted: this record has at least sizeof(T) bytes.
    template <class T>
    [[nodiscard]] Result<T> readRecord() const
    {
        BINJSON2_ASSERT(_data.size() >= sizeof(T));
        T value{};
        std::memcpy(&value, _data.data(), sizeof(T));
        return value;
    }

    UInt32 _typeId = 0;
    ByteVector _data{};
    const RegisteredType* _type = nullptr;
};

} // namespace binjson2
