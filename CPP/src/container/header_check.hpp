#pragma once

// Implementation-only: steps 1 to 4 of spec/FORMAT.md section 9.4 (header, kind, lengths,
// limits) for the first bytes of a file whose full length is already known.
//
// Declared privately so the container layer and the file layer check a header with one
// implementation instead of two: container.cpp uses it for a complete buffer, and
// src/files/file.cpp uses it to verify the header of a file before the body is allocated.
// It is not part of the public API and mirrors the C# BJContainer.CheckHeader overload that
// takes the file length separately.

#include <binjson2/container/header.hpp>
#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/io/read_limits.hpp>

namespace binjson2::detail {

// `head` is the start of a file of `fileLength` bytes: at least its first 32 bytes, or all of
// it when it is shorter. Reports the same ErrorCode, limit and offset as
// BJContainer.CheckHeader: magic/version/flags/reserved at 0/4/5/6, Truncated at the file
// length, KindMismatch at 8, LengthMismatch at 16 and 20, LimitExceeded at 20.
[[nodiscard]] Result<Header> checkFileHeader(Bytes head, UInt64 fileLength,
                                             const ReadLimits& limits,
                                             const FourCC* expectedKind);

} // namespace binjson2::detail
