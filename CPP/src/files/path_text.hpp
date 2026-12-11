#pragma once

// Implementation-only path rendering for messages (docs/decisions/0011-file-system-seam.md).
//
// Deliberately not path::string(): on Windows that converts to the active code page and throws
// std::filesystem::filesystem_error for a character the code page cannot represent, which would
// turn an I/O failure into an exception at the boundary. Deliberately not path::u8string()
// either: MSVC's implementation throws filesystem_error for an unpaired surrogate (measured on
// MSVC 14.52), so it is not a total function. `pathText` converts by hand and cannot fail
// except for allocation, so every FileError message can be built.
//
// ASCII paths produce exactly the bytes path::string() produced, so messages stay byte-identical
// for the paths the C#/C++ differential compares.

#include <binjson2/core/types.hpp>

#include <filesystem>

namespace binjson2::detail {

// The path as UTF-8 (Windows: UTF-16 decoded, unpaired surrogates as U+FFFD; elsewhere the
// native bytes, which are UTF-8 on every platform the port targets). Never throws for a
// character it cannot encode.
[[nodiscard]] String pathText(const std::filesystem::path& path);

} // namespace binjson2::detail
