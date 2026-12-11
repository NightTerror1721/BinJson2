#pragma once

// Raw Deflate (RFC 1951) for the container codec (spec/FORMAT.md, sections 9.1 and 9.4),
// backed by the vendored miniz (docs/decisions/0007-deflate-backend.md).
//
// This is implementation detail, not public API: only the container codec (PORT-010) may use
// it, and no miniz declaration appears here or in any public header.
//
// Contract:
//   * deflateRaw emits raw Deflate with no zlib header or footer (miniz window bits
//     -MZ_DEFAULT_WINDOW_BITS), exactly like the C# DeflateStream the reference uses. The
//     compressed bytes are NOT canonical: two encoders may differ, and conformance compares
//     the decompressed document (AGENTS.md, "Format and parity").
//   * inflateRaw decodes raw Deflate only. The output is bounded by the decoded length the
//     header declares: the caller has already checked that length against the
//     DecodedBytes limit and against the file size, so this function never allocates more
//     than decodedLength + 1 bytes. Invalid data, fewer bytes than declared and more bytes
//     than declared are all ErrorCode::DecompressionFailed at the supplied body offset, the
//     same decision and offset as BJContainer.Inflate for every covered case. One uncovered
//     case is deliberately stricter: a raw stream that ends without a final block but happens
//     to produce the declared length is rejected here (spec §9.4 step 7), while the C#
//     reference accepts it (SPEC-001). Trailing compressed bytes after the final block are
//     ignored, as System.IO.Compression.DeflateStream ignores them.
//
// Allocation failures are the one non-data failure: deflateRaw and inflateRaw may throw
// std::bad_alloc (ADR 0005 keeps exceptions for resource exhaustion, not for data errors).

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/detail/compression_level.hpp>

namespace binjson2::detail {

// Raw Deflate of input at level. Preconditions: level is one of the four enumerators and
// input.size() is below 4 GiB (the container caps a body at 2 GiB before calling). Empty
// input produces a valid empty stream (two bytes at the Huffman levels, five at None).
[[nodiscard]] ByteVector deflateRaw(Bytes input, CompressionLevel level);

// Raw Deflate of exactly decodedLength bytes. Empty input is accepted when decodedLength is
// zero (the C# DeflateStream also returns an empty document without touching the data), and
// an empty input with a non-zero decodedLength is DecompressionFailed. A zero decodedLength
// with non-empty input must inflate to nothing, otherwise the data is rejected.
[[nodiscard]] Result<ByteVector> inflateRaw(Bytes input, Size decodedLength, Int64 bodyOffset);

} // namespace binjson2::detail
