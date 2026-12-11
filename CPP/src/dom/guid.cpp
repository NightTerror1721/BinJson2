#include <binjson2/dom/guid.hpp>

#include <binjson2/core/errors.hpp>

namespace binjson2 {

namespace {

constexpr UInt64 GuidHashSeed = 1469598103934665603ULL;
constexpr UInt64 GuidHashPrime = 1099511628211ULL;

} // namespace

Guid::Guid(std::array<Byte, ByteCount> bytes) noexcept : _bytes{bytes} {}

Guid Guid::fromBytes(Bytes bytes) noexcept
{
    BINJSON2_ASSERT(bytes.size() == ByteCount);

    std::array<Byte, ByteCount> copy{};
    for (Size index = 0; index < ByteCount && index < bytes.size(); ++index)
    {
        copy[index] = bytes[index];
    }
    return Guid{copy};
}

std::span<const Byte, Guid::ByteCount> Guid::bytes() const noexcept
{
    return std::span<const Byte, ByteCount>{_bytes.data(), ByteCount};
}

bool Guid::isZero() const noexcept
{
    for (const Byte value : _bytes)
    {
        if (value != 0)
        {
            return false;
        }
    }
    return true;
}

UInt64 Guid::hash() const noexcept
{
    // FNV-1a over the 16 bytes; equality-consistent and independent of std::hash.
    UInt64 value = GuidHashSeed;
    for (const Byte byte : _bytes)
    {
        value ^= static_cast<UInt64>(byte);
        value *= GuidHashPrime;
    }
    return value;
}

} // namespace binjson2
