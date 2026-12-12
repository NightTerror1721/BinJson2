#pragma once

// The .NET guid text form (spec/FORMAT.md, section 8) shared by the modules that need it: text
// JSON writes and parses guids (section 13) and the legacy v1 exporter writes a guid as its
// "D" string (section 14). One formatter keeps that spelling single-sourced.
//
// Internal header: not part of the documented API.

#include <binjson2/core/types.hpp>
#include <binjson2/dom/guid.hpp>

namespace binjson2::detail {

// Lower-case D form: 00112233-4455-6677-8899-aabbccddeeff, from the Guid.TryWriteBytes bytes.
[[nodiscard]] String formatGuid(const Guid& value);

} // namespace binjson2::detail
