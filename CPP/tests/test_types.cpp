#include <binjson2/core/types.hpp>

#include <iostream>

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

    writable[1] = binjson2::Byte{0x42};
    if (readOnly[1] != binjson2::Byte{0x42})
    {
        std::cerr << "mutable byte span did not update the buffer\n";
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
