#pragma once

// 32-byte key of the container HMAC (spec/FORMAT.md, section 9.2). Where it is kept is the
// application's business; the library only uses it. The C# reference is BJIntegrityKey.
//
// The destructor overwrites the bytes with zeros. `unverified()` is not a key: it tells the
// reader to accept a file whether it is signed or not, checking only its xxHash64, for
// recovering files signed with a key that was lost. It can never encode (the container
// encoder asserts !skipsVerification()).

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>

#include <array>

namespace binjson2 {

class IntegrityKey final {
public:
    static constexpr binjson2::Size Size = 32;

    // A real key of 32 zero bytes. `fromBytes` or `unverified()` are the normal entries.
    IntegrityKey() noexcept = default;

    IntegrityKey(const IntegrityKey&) = default;
    IntegrityKey& operator=(const IntegrityKey&) = default;
    IntegrityKey(IntegrityKey&&) noexcept = default;
    IntegrityKey& operator=(IntegrityKey&&) noexcept = default;
    ~IntegrityKey();

    // Precondition, asserted in debug builds: key.size() == Size (a key of another length is
    // caller error, like the C# ArgumentException).
    [[nodiscard]] static IntegrityKey fromBytes(Bytes key) noexcept;

    // The read-only "I lost the key" key: the MAC is not checked, the xxHash64 still is.
    [[nodiscard]] static IntegrityKey unverified() noexcept;

    // True for unverified(). The container encoder requires this to be false.
    [[nodiscard]] bool skipsVerification() const noexcept { return _skipsVerification; }

    // A view of the 32 key bytes, valid while this object is alive.
    [[nodiscard]] Bytes bytes() const noexcept { return Bytes{_bytes}; }

private:
    explicit IntegrityKey(bool skipsVerification) noexcept
        : _skipsVerification{skipsVerification}
    {
    }

    void zero() noexcept;

    std::array<Byte, Size> _bytes{};
    bool _skipsVerification = false;
};

inline IntegrityKey::~IntegrityKey()
{
    zero();
}

inline IntegrityKey IntegrityKey::fromBytes(Bytes key) noexcept
{
    BINJSON2_ASSERT(key.size() == Size);
    IntegrityKey result;
    // The size is a caller precondition, but release builds must not read past a short span:
    // copy what exists and leave the rest zero.
    const binjson2::Size count = key.size() < Size ? key.size() : Size;
    for (binjson2::Size index = 0; index < count; ++index)
    {
        result._bytes[index] = key[index];
    }
    return result;
}

inline IntegrityKey IntegrityKey::unverified() noexcept
{
    return IntegrityKey{true};
}

inline void IntegrityKey::zero() noexcept
{
    // A volatile store keeps the wipe observable to the optimizer (there is no std::memset_s).
    volatile Byte* bytes = _bytes.data();
    for (binjson2::Size index = 0; index < Size; ++index)
    {
        bytes[index] = 0;
    }
}

} // namespace binjson2
