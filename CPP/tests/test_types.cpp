#include <binjson2/core/types.hpp>

#include <iostream>
#include <type_traits>

// ADR 0006 chooses a numeric byte so the codec can mask and compare without conversion
// helpers.
static_assert(std::is_same_v<binjson2::Byte, binjson2::UInt8>);
static_assert(sizeof(binjson2::Byte) == 1);

int main()
{
    binjson2::ByteVector buffer{
        binjson2::Byte{0x00},
        binjson2::Byte{0x7f},
        binjson2::Byte{0xff},
    };

    const binjson2::Bytes readOnly{buffer};
    binjson2::MutableBytes writable{buffer};

    if (readOnly.size() != 3 || writable.size() != 3)
    {
        std::cerr << "byte span size mismatch\n";
        return 1;
    }

    if (readOnly[0] != 0x00 || readOnly[1] != 0x7f || readOnly[2] != 0xff)
    {
        std::cerr << "constructed byte values differ\n";
        return 1;
    }

    writable[1] = binjson2::Byte{0x42};
    if (readOnly[1] != binjson2::Byte{0x42})
    {
        std::cerr << "mutable byte span did not update the buffer\n";
        return 1;
    }

    // The aliased span observes the same storage, so mutation is visible through both.
    if (buffer[1] != 0x42 || readOnly.data() != writable.data())
    {
        std::cerr << "byte spans do not alias the buffer\n";
        return 1;
    }

    // A byte is a number: no conversion helper is needed for masks or ranges.
    if ((readOnly[2] & 0x7f) != 0x7f || (readOnly[0] + 1) != 1)
    {
        std::cerr << "byte arithmetic is not numeric\n";
        return 1;
    }

    const binjson2::StringView name{"BinJson2"};
    if (name.size() != 8)
    {
        std::cerr << "unexpected string view size\n";
        return 1;
    }

    std::cout << "common types OK\n";
    return 0;
}
