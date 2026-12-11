#pragma once

// Many records of one registered struct (tag 0F, spec/FORMAT.md, section 7.2). The C# reference
// is BJBlock.
//
// Immutable. The records are owned, one after another, each packed little-endian without
// padding. When the reader knew the type (its record size was checked), `type()` returns the
// registered type; otherwise the block is opaque and is written back unchanged.
//
// The registered type is not owned: the TypeRegistry must outlive every DOM value that
// references it.
//
// Typed access (ADR 0010): fromTyped<T> copies records of a trivially copyable T whose memory
// layout is exactly one record; get<T>/toArray<T>/copyTo<T> read them back when the block was
// read with the type registered; the registry overloads resolve T by type and check the id and
// record size. Records are copied with memcpy, never reinterpret_cast.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/array.hpp>
#include <binjson2/types/registry.hpp>

#include <cstring>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace binjson2 {

class Block final {
public:
    Block() = delete;
    Block(const Block&) = default;
    Block& operator=(const Block&) = default;
    Block(Block&&) noexcept = default;
    Block& operator=(Block&&) noexcept = default;
    ~Block() = default;

    // Copies the records. Preconditions, asserted in debug builds: typeId is 1..2^31-1,
    // recordSize * count == data.size(), and when `type` is given it is a struct with the same
    // id and record size.
    [[nodiscard]] static Block fromRaw(UInt32 typeId, UInt32 recordSize, Size count, Bytes data,
                                       const RegisteredType* type = nullptr);

    // Copies `records` as one block. Preconditions, asserted in debug builds: `type` is a
    // registered struct bound to T with the same record size (the C# BJBlock.Create<T>).
    template <class T>
    [[nodiscard]] static Block fromTyped(const RegisteredType& type, std::span<const T> records)
    {
        static_assert(std::is_trivially_copyable_v<T>,
                      "A typed struct must be trivially copyable (the C# unmanaged rule).");
        BINJSON2_ASSERT(type.kind() == RegisteredKind::Struct);
        BINJSON2_ASSERT(type.isType<T>());
        BINJSON2_ASSERT(type.size() == sizeof(T));

        ByteVector data(records.size() * sizeof(T), Byte{0});
        if (!data.empty())
        {
            std::memcpy(data.data(), records.data(), data.size());
        }
        return Block{type.id(), static_cast<UInt32>(type.size()), records.size(), std::move(data),
                     &type};
    }

    [[nodiscard]] UInt32 typeId() const noexcept { return _typeId; }
    [[nodiscard]] UInt32 recordSize() const noexcept { return _recordSize; }
    [[nodiscard]] Size count() const noexcept { return _count; }
    // The registered type, or nullptr when the block is opaque.
    [[nodiscard]] const RegisteredType* type() const noexcept { return _type; }
    // All records, one after another.
    [[nodiscard]] Bytes data() const noexcept { return Bytes{_data.data(), _data.size()}; }

    // The bytes of record `index`. Precondition: index < count().
    [[nodiscard]] Bytes record(Size index) const noexcept;

    // Record `index` as T. UnknownType when the block was read without a registry;
    // CustomTypeMismatch when the registered type is bound to another C++ type. Precondition,
    // asserted in debug builds: index < count() (checked after the type, like the C#
    // BJBlock.Get<T>).
    template <class T>
    [[nodiscard]] Result<T> get(Size index) const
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
        BINJSON2_ASSERT(index < _count);
        return readRecord<T>(index);
    }

    // A copy of the records as T. UnknownType when the block was read without a registry;
    // CustomTypeMismatch when the registered type is bound to another C++ type.
    template <class T>
    [[nodiscard]] Result<std::vector<T>> toArray() const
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
        return copyRecords<T>();
    }

    // A copy of the records as T, resolved through `types` by the C++ type. Precondition,
    // asserted in debug builds: T is registered as a struct. CustomTypeMismatch for another id,
    // StructSizeMismatch for another record size (the C# BJBlock.ToArray<T>(registry)).
    template <class T>
    [[nodiscard]] Result<std::vector<T>> toArray(const TypeRegistry& types) const
    {
        static_assert(std::is_trivially_copyable_v<T>,
                      "A typed struct must be trivially copyable (the C# unmanaged rule).");
        const RegisteredType& type = types.getStruct<T>();
        if (type.id() != _typeId)
        {
            return std::unexpected(registryMismatchError(type));
        }
        if (type.size() != _recordSize)
        {
            return std::unexpected(recordSizeMismatchError(type));
        }
        return copyRecords<T>();
    }

    // Copies every record into `destination` and returns the record count; it must have room for
    // count() entries (the C# BJBlock.CopyTo<T>, a precondition asserted in debug builds).
    // UnknownType / CustomTypeMismatch are the type errors of get<T>/toArray<T>.
    template <class T>
    [[nodiscard]] Status copyTo(std::span<T> destination) const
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
        BINJSON2_ASSERT(destination.size() >= _count);
        if (!_data.empty())
        {
            std::memcpy(destination.data(), _data.data(), _data.size());
        }
        return {};
    }

    // The records as an array of objects (the type must be known): UnknownType when the block is
    // opaque.
    [[nodiscard]] Result<Array> toObjects() const;

    [[nodiscard]] bool equals(const Block& other) const noexcept;
    [[nodiscard]] UInt64 hash() const noexcept;

    friend bool operator==(const Block& left, const Block& right) noexcept
    {
        return left.equals(right);
    }

private:
    Block(UInt32 typeId, UInt32 recordSize, Size count, ByteVector data,
          const RegisteredType* type) noexcept;

    [[nodiscard]] Error unknownTypeError() const;
    [[nodiscard]] Error typeMismatchError() const;
    [[nodiscard]] Error registryMismatchError(const RegisteredType& type) const;
    [[nodiscard]] Error recordSizeMismatchError(const RegisteredType& type) const;

    // Preconditions, asserted: index < count() and the record is at least sizeof(T) bytes.
    template <class T>
    [[nodiscard]] Result<T> readRecord(Size index) const
    {
        BINJSON2_ASSERT(index < _count);
        BINJSON2_ASSERT(_recordSize >= sizeof(T));
        T value{};
        std::memcpy(&value, _data.data() + index * static_cast<Size>(_recordSize), sizeof(T));
        return value;
    }

    // Precondition, asserted: the data is exactly count() records of sizeof(T) bytes.
    template <class T>
    [[nodiscard]] Result<std::vector<T>> copyRecords() const
    {
        BINJSON2_ASSERT(_data.size() == _count * sizeof(T));
        std::vector<T> values(_count);
        if (!_data.empty())
        {
            std::memcpy(values.data(), _data.data(), _data.size());
        }
        return values;
    }

    UInt32 _typeId = 0;
    UInt32 _recordSize = 0;
    Size _count = 0;
    ByteVector _data{};
    const RegisteredType* _type = nullptr;
};

} // namespace binjson2
