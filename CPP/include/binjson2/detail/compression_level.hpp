#pragma once

// Deflate levels the container encoder exposes (spec/FORMAT.md, section 9.1;
// docs/decisions/0007-deflate-backend.md). The enumerators are the zlib/miniz levels, so they
// are passed through unchanged to the compressor.
//
// This lives under `include/binjson2/detail/` because `container/encode_options.hpp` embeds a
// value of it: the public header must be able to see the definition (cpp-style.md, section 2).
// It is implementation detail, not documented API; consumers must not include it directly.

#include <binjson2/core/types.hpp>

namespace binjson2::detail {

// The four modes System.IO.Compression.CompressionLevel exposes in the C# reference.
enum class CompressionLevel : UInt8 {
    None = 0,
    Fastest = 1,
    Optimal = 6,
    SmallestSize = 9,
};

} // namespace binjson2::detail
