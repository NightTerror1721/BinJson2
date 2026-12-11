#pragma once

// The file-system seam of the file layer (the C# IBJFileSystem, docs/decisions/0011-file-system-seam.md).
//
// The atomic write and the fallback read are proved against a test double that can cut at any
// step, which requires an injectable seam. Every operation is `const`: the object is a handle
// to storage that is logically mutable, like std::pmr::memory_resource, so the entry points of
// files/file.hpp take a `const FileSystem*` and the process-wide physical instance can be a
// `const` object that no caller can replace.
//
// `readAt` is positional and must fill the whole destination or fail: a short read is an
// I/O FileError, never a partial success. That is what lets the reader fetch the header,
// check it, and size the body allocation afterwards without a stream object.

#include <binjson2/core/types.hpp>
#include <binjson2/files/file_error.hpp>

#include <filesystem>

namespace binjson2 {

class FileSystem {
public:
    FileSystem() = default;
    FileSystem(const FileSystem&) = delete;
    FileSystem& operator=(const FileSystem&) = delete;
    FileSystem(FileSystem&&) = delete;
    FileSystem& operator=(FileSystem&&) = delete;
    virtual ~FileSystem() = default;

    [[nodiscard]] virtual bool exists(const std::filesystem::path& path) const = 0;

    // Size in bytes; NotFound for a missing path.
    [[nodiscard]] virtual FileResult<UInt64> size(const std::filesystem::path& path) const = 0;

    // Exactly destination.size() bytes starting at `offset`; a short read is Io.
    [[nodiscard]] virtual FileStatus readAt(const std::filesystem::path& path, UInt64 offset,
                                            MutableBytes destination) const = 0;

    // Creates or truncates the file and writes every byte.
    [[nodiscard]] virtual FileStatus writeAll(const std::filesystem::path& path,
                                              Bytes data) const = 0;

    // Writes buffered data through to the disk (the C# FileStream.Flush(true)).
    [[nodiscard]] virtual FileStatus flushToDisk(const std::filesystem::path& path) const = 0;

    // The C# File.Replace: `source` becomes `destination`, whose old content moves to `backup`
    // (deleted when nullptr). Reports Unsupported when the platform has no atomic replace.
    [[nodiscard]] virtual FileStatus replace(const std::filesystem::path& source,
                                             const std::filesystem::path& destination,
                                             const std::filesystem::path* backup) const = 0;

    // Fails when `destination` exists.
    [[nodiscard]] virtual FileStatus move(const std::filesystem::path& source,
                                         const std::filesystem::path& destination) const = 0;

    // Does nothing when the file does not exist (the C# File.Delete).
    [[nodiscard]] virtual FileStatus remove(const std::filesystem::path& path) const = 0;

    [[nodiscard]] virtual FileStatus copy(const std::filesystem::path& source,
                                          const std::filesystem::path& destination,
                                          bool overwrite) const = 0;
};

// The real file system (std::filesystem, plus one platform call for replace and flush). A
// process-wide immutable instance; the public entry points use it when no file system is
// passed.
class PhysicalFileSystem final : public FileSystem {
public:
    PhysicalFileSystem() = default;
    PhysicalFileSystem(const PhysicalFileSystem&) = delete;
    PhysicalFileSystem& operator=(const PhysicalFileSystem&) = delete;
    PhysicalFileSystem(PhysicalFileSystem&&) = delete;
    PhysicalFileSystem& operator=(PhysicalFileSystem&&) = delete;
    ~PhysicalFileSystem() override = default;

    [[nodiscard]] bool exists(const std::filesystem::path& path) const override;
    [[nodiscard]] FileResult<UInt64> size(const std::filesystem::path& path) const override;
    [[nodiscard]] FileStatus readAt(const std::filesystem::path& path, UInt64 offset,
                                    MutableBytes destination) const override;
    [[nodiscard]] FileStatus writeAll(const std::filesystem::path& path,
                                      Bytes data) const override;
    [[nodiscard]] FileStatus flushToDisk(const std::filesystem::path& path) const override;
    [[nodiscard]] FileStatus replace(const std::filesystem::path& source,
                                     const std::filesystem::path& destination,
                                     const std::filesystem::path* backup) const override;
    [[nodiscard]] FileStatus move(const std::filesystem::path& source,
                                  const std::filesystem::path& destination) const override;
    [[nodiscard]] FileStatus remove(const std::filesystem::path& path) const override;
    [[nodiscard]] FileStatus copy(const std::filesystem::path& source,
                                  const std::filesystem::path& destination,
                                  bool overwrite) const override;
};

// The default file system. Stateless and constant-initialized on first use, so the reference is
// safe to share between threads; the library still does not lock a file (one writer at a time,
// exactly like the reference).
[[nodiscard]] const FileSystem& physicalFileSystem() noexcept;

} // namespace binjson2
