#pragma once

// Reading and writing BinJson 2 files (the C# BJFile, docs/decisions/0011-file-system-seam.md).
//
// A write is atomic: the new bytes go to x.tmp, are optionally flushed and verified, and only
// then replace x, whose previous versions rotate to x.bak1 and x.bak2. If the process or the
// machine stops at any point, at least one good copy remains among x, x.bak1, x.bak2 and
// x.tmp, and readWithFallback finds it. The library does not serialize writers: one file must
// have one writer at a time (the game's save writer).
//
// A read checks the header before the body is loaded, so a damaged or foreign file costs 32
// bytes and never a large allocation, and it reports the same data Error (code, limit, offset,
// path) as the container layer. I/O failures are FileError values; a failure that can be
// either is a FileReadError variant, so callers branch on the category without parsing
// messages.
//
// API shape: the C# ReadAsync/ReadWithFallbackAsync/WriteAtomicAsync methods have no C++
// counterpart, because there is no standard portable asynchronous file I/O. Run the synchronous
// functions on a thread pool; the byte and fallback contracts are identical (ADR 0004).
// `path` is a std::filesystem::path and `fs` is optional: nullptr means the process-wide
// physical file system. Every entry point has the reference's path precondition, asserted in
// debug builds: `path` is not empty (the C# BJFile.CheckPath ArgumentException).

#include <binjson2/container/document.hpp>
#include <binjson2/container/integrity_key.hpp>
#include <binjson2/core/errors.hpp>
#include <binjson2/core/format_kind.hpp>
#include <binjson2/core/types.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/files/file_error.hpp>
#include <binjson2/files/file_system.hpp>
#include <binjson2/files/file_types.hpp>
#include <binjson2/io/read_limits.hpp>

#include <expected>
#include <filesystem>
#include <variant>

namespace binjson2 {

class TypeRegistry;

// A read failure: a data Error (code, limit, offset, path) or an I/O FileError. Use
// std::get_if<Error> / std::get_if<FileError> to branch without parsing a message.
using FileReadError = std::variant<Error, FileError>;

template <class T>
using FileReadExpected = std::expected<T, FileReadError>;

using FileReadOutcome = FileReadExpected<FileDocument>;
using FileValueOutcome = FileReadExpected<Value>;

// What the file looks like from its first bytes: a container, a legacy v1 document, or neither.
// Reads at most four bytes. FileError::NotFound when the file does not exist.
[[nodiscard]] FileResult<FormatKind> detect(const std::filesystem::path& path,
                                            const FileSystem* fs = nullptr);

// Opens a BinJson 2 file (decodeContainer documents `key`, `expectedKind` and
// `validateValues`). The header is checked before the body is allocated, so a damaged or
// foreign file never causes a large allocation. The returned FileDocument owns the file bytes
// its Document views.
[[nodiscard]] FileReadOutcome read(const std::filesystem::path& path, ReadLimits limits = {},
                                   const IntegrityKey* key = nullptr,
                                   const FourCC* expectedKind = nullptr,
                                   bool validateValues = true,
                                   const TypeRegistry* types = nullptr,
                                   const FileSystem* fs = nullptr);

// Tries x, x.bak1, x.bak2 and x.tmp in that order and returns the first good one, with the
// reason each earlier copy failed. Data errors and I/O errors are recorded in the attempts,
// never returned as a failure. `key` and `expectedKind` apply to every copy.
[[nodiscard]] FileReadResult readWithFallback(const std::filesystem::path& path,
                                              ReadLimits limits = {},
                                              const IntegrityKey* key = nullptr,
                                              const FourCC* expectedKind = nullptr,
                                              const TypeRegistry* types = nullptr,
                                              const FileSystem* fs = nullptr);

// Replaces `path` with `data` (usually a file from encodeRaw/encodeSections), keeping the
// previous versions `policy` asks for. A failure never deletes the last good copy.
[[nodiscard]] FileStatus writeAtomic(const std::filesystem::path& path, Bytes data,
                                     const BackupPolicy& policy = BackupPolicy::Default,
                                     const FileSystem* fs = nullptr);

// The root of a file as a tree, whether it is a BinJson 2 container without sections or a
// legacy BinJson v1 document (imported with legacy::import and the same limits). A v1 file is
// size-checked before it is loaded and reports LimitExceeded/DecodedBytes at 0 with path `$`,
// like the reference; anything that is neither format is a BadMagic data Error. Precondition,
// asserted in debug builds: a container file has no sections (the C# ReadRoot on a sectioned
// document is an InvalidOperationException).
[[nodiscard]] FileValueOutcome readAny(const std::filesystem::path& path,
                                       ReadLimits limits = {},
                                       const FileSystem* fs = nullptr);

} // namespace binjson2
