#pragma once

// Many records of one registered struct (tag 0F, spec/FORMAT.md, section 7.2). The C# reference
// is BJBlock.
//
// Immutable. The records are owned, one after another, each packed little-endian without
// padding. When the reader knew the type (its record size was checked), `type()` returns the
// registered type; otherwise the block is opaque and is written back unchanged.
//
// The registered type is not owned: the TypeRegistry must outlive every DOM value that
// references it. Typed record conversion is PORT-012b.

#include <binjson2/core/types.hpp>

#include <memory>
#include <vector>

namespace binjson2 {

class RegisteredType;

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

    [[nodiscard]] UInt32 typeId() const noexcept { return _typeId; }
    [[nodiscard]] UInt32 recordSize() const noexcept { return _recordSize; }
    [[nodiscard]] Size count() const noexcept { return _count; }
    // The registered type, or nullptr when the block is opaque.
    [[nodiscard]] const RegisteredType* type() const noexcept { return _type; }
    // All records, one after another.
    [[nodiscard]] Bytes data() const noexcept { return Bytes{_data.data(), _data.size()}; }

    // The bytes of record `index`. Precondition: index < count().
    [[nodiscard]] Bytes record(Size index) const noexcept;

    [[nodiscard]] bool equals(const Block& other) const noexcept;
    [[nodiscard]] UInt64 hash() const noexcept;

    friend bool operator==(const Block& left, const Block& right) noexcept
    {
        return left.equals(right);
    }

private:
    Block(UInt32 typeId, UInt32 recordSize, Size count, ByteVector data,
          const RegisteredType* type) noexcept;

    UInt32 _typeId = 0;
    UInt32 _recordSize = 0;
    Size _count = 0;
    ByteVector _data{};
    const RegisteredType* _type = nullptr;
};

} // namespace binjson2
