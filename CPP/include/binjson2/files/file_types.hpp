#pragma once

// Values of the file layer (the C# BJBackupPolicy, BJFileSource, BJFileAttempt and
// BJFileReadResult): how a write protects a file, which copy a read came from, and what a read
// found (docs/decisions/0011-file-system-seam.md).
//
// `FileDocument` exists because a Document with a verbatim body views the caller's bytes
// (container/document.hpp). The file layer owns those bytes, so a file read returns both and
// keeps the view valid for the Document's lifetime. The C# BJDocument owns its pooled array
// instead, which is why the C# result can be a document alone.

#include <binjson2/container/document.hpp>
#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace binjson2 {

// How writeAtomic protects a file (the C# BJBackupPolicy). Every field has the safe default,
// so `BackupPolicy{}` equals `BackupPolicy::Default`.
class BackupPolicy final {
public:
    // Highest accepted generation count: .bak1 and .bak2.
    static constexpr UInt8 MaxGenerations = 2;

    constexpr BackupPolicy() noexcept = default;

    // Precondition, asserted in debug builds: generations <= MaxGenerations (the C#
    // ArgumentOutOfRangeException). Callers validate untrusted configuration with
    // isValidGenerations() first.
    constexpr explicit BackupPolicy(UInt8 generations, bool verifyAfterWrite = true,
                                    bool flushToDisk = true) noexcept
        : _generations{generations}, _verifyAfterWrite{verifyAfterWrite},
          _flushToDisk{flushToDisk}
    {
        BINJSON2_ASSERT(isValidGenerations(generations));
    }

    BackupPolicy(const BackupPolicy&) = default;
    BackupPolicy& operator=(const BackupPolicy&) = default;
    BackupPolicy(BackupPolicy&&) noexcept = default;
    BackupPolicy& operator=(BackupPolicy&&) noexcept = default;
    ~BackupPolicy() = default;

    // 2 backups, verified, flushed to disk: the same values as `BackupPolicy{}`.
    static const BackupPolicy Default;
    // No backups, no verification, no flush: for caches and other files that can be rebuilt.
    static const BackupPolicy Fast;

    // Older versions kept: 0 (none), 1 (.bak1) or 2 (.bak1 and .bak2).
    [[nodiscard]] constexpr UInt8 generations() const noexcept { return _generations; }
    // Read the temporary file back and compare it before it replaces the old one.
    [[nodiscard]] constexpr bool verifyAfterWrite() const noexcept { return _verifyAfterWrite; }
    // Force the temporary file through the operating system's cache before renaming it.
    [[nodiscard]] constexpr bool flushToDisk() const noexcept { return _flushToDisk; }

    [[nodiscard]] static constexpr bool isValidGenerations(UInt8 generations) noexcept
    {
        return generations <= MaxGenerations;
    }

    friend bool operator==(const BackupPolicy&, const BackupPolicy&) = default;

private:
    UInt8 _generations = MaxGenerations;
    bool _verifyAfterWrite = true;
    bool _flushToDisk = true;
};

// Which copy of a file a read came from (the C# BJFileSource). `None` means no copy was read.
enum class FileSource : UInt8 {
    None = 0,
    Main,
    Backup1,
    Backup2,
    // The temporary file of a write that was interrupted before it replaced the main file.
    Temp,
};

// One attempt of readWithFallback (the C# BJFileAttempt).
struct FileAttempt final {
    FileSource source = FileSource::None;
    std::filesystem::path path{};
    bool exists = false;
    // Code of the data error; empty when the copy was read, did not exist, or failed with an
    // I/O error (see `message`).
    std::optional<ErrorCode> dataCode{};
    // Why it failed; empty when it was read.
    String message{};

    [[nodiscard]] bool succeeded() const noexcept { return exists && message.empty(); }

    // The C# BJFileAttempt.ToString shape: "Source Path: missing | ok | Code: message".
    [[nodiscard]] String to_string() const;
};

// A Document together with the file bytes it views. Move-only: the Document holds spans into
// `fileBytes()`, and moving the owned buffer transfers its allocation, so the view stays valid.
class FileDocument final {
public:
    // Precondition: `document` was decoded from `file` (it views those bytes when the body is
    // not compressed). `file` is empty when the Document owns its decompressed body.
    FileDocument(ByteVector file, Document document);

    FileDocument(const FileDocument&) = delete;
    FileDocument& operator=(const FileDocument&) = delete;
    FileDocument(FileDocument&&) noexcept = default;
    FileDocument& operator=(FileDocument&&) noexcept = default;
    ~FileDocument() = default;

    [[nodiscard]] const Document& document() const noexcept { return _document; }
    [[nodiscard]] Document& document() noexcept { return _document; }
    // The bytes the Document views when its body is verbatim; empty for a compressed body.
    [[nodiscard]] Bytes fileBytes() const noexcept { return Bytes{_file.data(), _file.size()}; }

private:
    ByteVector _file{};
    Document _document;
};

// What readWithFallback found: the first good copy (if any) and why the other copies failed,
// for quarantining damaged files and telling the player. Move-only (it owns the document); no
// Dispose is needed, a Document owns its bytes.
class FileReadResult final {
public:
    FileReadResult(std::optional<FileDocument> document, FileSource source,
                   std::vector<FileAttempt> attempts);

    FileReadResult(const FileReadResult&) = delete;
    FileReadResult& operator=(const FileReadResult&) = delete;
    FileReadResult(FileReadResult&&) noexcept = default;
    FileReadResult& operator=(FileReadResult&&) noexcept = default;
    ~FileReadResult() = default;

    [[nodiscard]] bool found() const noexcept { return _document.has_value(); }

    // True when a copy other than the main file had to be used.
    [[nodiscard]] bool usedFallback() const noexcept
    {
        return _document.has_value() && _source != FileSource::Main;
    }

    // True when no copy exists at all (a new player, not a damaged save).
    [[nodiscard]] bool noneExists() const noexcept;

    // The document, or nullptr when nothing was read. Valid while this result is alive.
    [[nodiscard]] const FileDocument* document() const noexcept
    {
        return _document.has_value() ? &*_document : nullptr;
    }
    [[nodiscard]] FileDocument* document() noexcept
    {
        return _document.has_value() ? &*_document : nullptr;
    }

    [[nodiscard]] FileSource source() const noexcept { return _source; }

    // The copies tried, in order, up to and including the one that was read.
    [[nodiscard]] std::span<const FileAttempt> attempts() const noexcept
    {
        return std::span<const FileAttempt>{_attempts.data(), _attempts.size()};
    }

private:
    std::optional<FileDocument> _document{};
    FileSource _source = FileSource::None;
    std::vector<FileAttempt> _attempts{};
};

// The companion paths of `path`, the same suffixes as BJFile.TempPath/Backup1Path/Backup2Path:
// "save.bj2.tmp", "save.bj2.bak1", "save.bj2.bak2".
[[nodiscard]] std::filesystem::path tempPath(const std::filesystem::path& path);
[[nodiscard]] std::filesystem::path backup1Path(const std::filesystem::path& path);
[[nodiscard]] std::filesystem::path backup2Path(const std::filesystem::path& path);

} // namespace binjson2
