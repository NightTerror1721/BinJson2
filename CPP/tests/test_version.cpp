#include <binjson2/version.hpp>

#include <iostream>
#include <string_view>

int main()
{
    if (binjson2::library_name() != std::string_view{"BinJson2"})
    {
        std::cerr << "unexpected library name\n";
        return 1;
    }

    if (binjson2::library_version.empty())
    {
        std::cerr << "empty library version\n";
        return 1;
    }

    std::cout << binjson2::library_name() << ' ' << binjson2::library_version << '\n';
    return 0;
}
