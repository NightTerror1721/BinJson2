#pragma once

// A guid value: the 16 bytes of .NET `Guid.TryWriteBytes` order (spec/FORMAT.md, section 8).
// The first three groups are little-endian, so a textual guid is not the byte order.
//
// The type is an immutable value: two guids are equal when their 16 bytes are equal. Text
// parsing/formatting is the text-JSON layer (PORT-009); this header only holds the bytes.
//
// Canonical example: 00112233-4455-6677-8899-aabbccddeeff is
// 33 22 11 00 55 44 77 66 88 99 AA BB CC DD EE FF.

#include <binjson2/core/types.hpp>

#include <array>
#include <span>

namespace binjson2 {

class Guid final {
public:
    static constexpr Size ByteCount = 16;

    // The all-zero guid (the C# default(Guid)).
    Guid() = default;
    explicit Guid(std::array<Byte, ByteCount> bytes) noexcept;
    Guid(const Guid&) = default;
    Guid& operator=(const Guid&) = default;
    Guid(Guid&&) noexcept = default;
    Guid& operator=(Guid&&) noexcept = default;
    ~Guid() = default;

    // Copies the 16 bytes. Precondition, asserted in debug builds: bytes.size() == ByteCount.
    [[nodiscard]] static Guid fromBytes(Bytes bytes) noexcept;

    // The 16 bytes in .NET Guid.TryWriteBytes order.
    [[nodiscard]] std::span<const Byte, ByteCount> bytes() const noexcept;

    [[nodiscard]] bool isZero() const noexcept;

    // A stable hash of the 16 bytes (equality-consistent; not a format value).
    [[nodiscard]] UInt64 hash() const noexcept;

    friend bool operator==(const Guid& left, const Guid& right) noexcept = default;

private:
    std::array<Byte, ByteCount> _bytes{};
};

} // namespace binjson2
