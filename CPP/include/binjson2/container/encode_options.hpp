#pragma once

// What to write in the container around a body (spec/FORMAT.md, section 9). The C# reference
// is BJEncodeOptions and BJCompression. Defaults match BJEncodeOptions: `Auto` compression at
// the `Optimal` level and no key.
//
// `key` is a non-owning observer: the caller keeps the IntegrityKey alive for the whole
// encode call. A key with skipsVerification() is a precondition violation (the encoder asserts
// it); `Unverified` may only read.

#include <binjson2/container/integrity_key.hpp>
#include <binjson2/core/fourcc.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/detail/compression_level.hpp>

namespace binjson2 {

// Whether the container encoder compresses the body.
enum class Compression : UInt8 {
    // Never compress.
    None = 0,
    // Always store raw Deflate.
    Deflate = 1,
    // Compress bodies over AutoMinBytes (4096), and keep the result only when it saves at
    // least 10 %.
    Auto = 2,
};

// Bodies up to this size are never compressed by Compression::Auto.
inline constexpr UInt32 AutoMinBytes = 4096;

// A passive option bundle: no invariant, every field is public by design.
struct EncodeOptions final {
    FourCC kind{};
    UInt32 contentVersion = 0;
    Compression compression = Compression::Auto;
    detail::CompressionLevel level = detail::CompressionLevel::Optimal;
    // Non-owning; nullptr means the file is not signed. Never `Unverified` when encoding.
    const IntegrityKey* key = nullptr;
};

} // namespace binjson2
