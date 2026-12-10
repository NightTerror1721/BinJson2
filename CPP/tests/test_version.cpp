#include <binjson2/version.hpp>

#include <iostream>

int main()
{
    if (binjson2::libraryName() != binjson2::StringView{"BinJson2"})
    {
        std::cerr << "unexpected library name\n";
        return 1;
    }

    if (binjson2::LibraryVersion.empty())
    {
        std::cerr << "empty library version\n";
        return 1;
    }

    if (binjson2::FormatVersion == 0)
    {
        std::cerr << "invalid format version\n";
        return 1;
    }

    std::cout << binjson2::libraryName() << ' ' << binjson2::LibraryVersion << '\n';
    return 0;
}
