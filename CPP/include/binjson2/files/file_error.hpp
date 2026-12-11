#pragma once

// I/O failures of the file layer (docs/decisions/0011-file-system-seam.md). The C# reference
// reports them with IOException, FileNotFoundException, UnauthorizedAccessException and
// PlatformNotSupportedException; ADR 0005 forbids an exception channel at the C++ boundary,
// and ErrorCode mirrors the format's BJErrorCode (asserted by the vectors), so I/O has its own
// value type instead of a new error code.
//
// `kind` is what an application branches on. `nativeCode` is the platform code (errno or
// GetLastError) when one is available, 0 otherwise. `message` is English, for logs only; it
// is never compared across implementations.

#include <binjson2/core/types.hpp>

#include <expected>
#include <string>
#include <string_view>

namespace binjson2 {

// A passive value: no invariant beyond "the fields describe one failure".
struct FileError final {
    enum class Kind : UInt8 {
        // The path does not exist (the C# FileNotFoundException).
        NotFound,
        // Permissions, a lock, or a file that is open by another process (UnauthorizedAccess).
        AccessDenied,
        // Any other I/O failure: a short read, a file that vanished mid-read, media errors.
        Io,
        // A file whose size no header can declare; the reference cannot address it either.
        TooLarge,
        // The temporary file did not read back the same. Nothing was committed.
        VerifyFailed,
        // The operation does not exist here; the caller takes its portable path.
        Unsupported,
        // Anything else, including a simulated cut in a test file system.
        Other,
    };

    Kind kind = Kind::Other;
    Int64 nativeCode = 0;
    String message{};

    // "Kind[(native)]: message", for logs and test messages.
    [[nodiscard]] String to_string() const;

    friend bool operator==(const FileError&, const FileError&) = default;
};

// The enumerator name (the C# exception-type equivalent): "NotFound", "Io", ...
[[nodiscard]] StringView kindName(FileError::Kind kind) noexcept;

// A value or an I/O failure. Data failures keep using Result/Error (ADR 0005).
template <class T>
using FileResult = std::expected<T, FileError>;

using FileStatus = std::expected<void, FileError>;

} // namespace binjson2
