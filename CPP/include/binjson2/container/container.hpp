#pragma once

// Writes and opens BinJson 2 files: the 32-byte header, optional HMAC, optional Deflate and
// optional sections around the body (spec/FORMAT.md, section 9). The C# reference is
// BJContainer.
//
// Opening checks everything in the order of section 9.4 before any value is read, and by
// default validates every value too, so a returned Document is known good. Data failures are
// `Result` values (ADR 0005); out-of-order use and invalid encoder arguments are caller errors
// and assert in debug builds.
//
// The decoder is zero-copy for a verbatim body: the Document views the caller's file, which
// must stay alive while the Document (or a reader/view from it) is used. A decompressed body is
// owned by the Document.

#include <binjson2/container/document.hpp>
#include <binjson2/container/encode_options.hpp>
#include <binjson2/container/header.hpp>
#include <binjson2/container/integrity_key.hpp>
#include <binjson2/core/errors.hpp>
#include <binjson2/core/format_kind.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/io/read_limits.hpp>

#include <span>

namespace binjson2 {

class TypeRegistry;

// What `head` looks like from its first bytes: a container ("BJ2\0"), a legacy v1 document
// (first byte 0x00..0x10) or neither. `head` may be empty or shorter than four bytes, so a
// caller can pass the bytes it has. Never fails; the C# BJContainer.Detect.
[[nodiscard]] FormatKind detectFormat(Bytes head) noexcept;

// One named section of encodeSections. `value` is one complete bare value; the caller keeps it
// alive for the encode call.
struct Section final {
    String name{};
    UInt32 version = 0;
    Bytes value{};
};

// A file whose body is the complete value in `body`. Preconditions, asserted in debug builds:
// body is not empty (it holds one bare value), and the decoded length is at most 2 GiB - 64.
// The body is not validated here; readers validate it.
[[nodiscard]] ByteVector encodeRaw(Bytes body, const EncodeOptions& options);

// A file whose decoded body is the section list of `sections` (spec/FORMAT.md, section 9.3).
// Preconditions, asserted in debug builds: every name has 1..32 bytes from [a-z0-9._-], names
// are unique, values are not empty, and the decoded length is at most 2 GiB - 64.
[[nodiscard]] ByteVector encodeSections(std::span<const Section> sections,
                                        const EncodeOptions& options);

// Steps 1 to 6 of section 9.4 (header, kind, lengths, hash, MAC) without decompressing or
// reading values. `key` is non-owning and must stay alive for the call; nullptr means the file
// must not be signed. `expectedKind` is optional.
[[nodiscard]] Result<Header> verifyContainer(Bytes file, ReadLimits limits = {},
                                             const IntegrityKey* key = nullptr,
                                             const FourCC* expectedKind = nullptr);

// Steps 1 to 7 plus section indexing and optional value validation. `validateValues` (the
// default) reads every value once, so later reads cannot fail. `types` is optional and only
// tightens raw struct/block size checks; the Document keeps the pointer for its readers, so it
// must outlive the Document. `key` and `expectedKind` behave as in verifyContainer.
[[nodiscard]] Result<Document> decodeContainer(Bytes file, ReadLimits limits = {},
                                               const IntegrityKey* key = nullptr,
                                               const FourCC* expectedKind = nullptr,
                                               bool validateValues = true,
                                               const TypeRegistry* types = nullptr);

} // namespace binjson2
