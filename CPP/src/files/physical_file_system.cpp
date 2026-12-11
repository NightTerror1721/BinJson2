#include <binjson2/files/file_system.hpp>

#include <files/path_text.hpp>

#include <cerrno>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>

#if defined(_WIN32)
// The two platform operations of the backend: an atomic replace that keeps a backup
// (ReplaceFileW) and a disk flush (_commit). Nothing else is platform-specific.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#include <share.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace binjson2 {

namespace {

[[nodiscard]] FileError makeError(FileError::Kind kind, Int64 nativeCode, String message)
{
    FileError error{};
    error.kind = kind;
    error.nativeCode = nativeCode;
    error.message = std::move(message);
    return error;
}

// The C# exception families of IBJFileSystem: FileNotFoundException/DirectoryNotFound is
// NotFound; UnauthorizedAccessException (permissions, a lock, or a directory where a file is
// expected) is AccessDenied; anything else is Io.
[[nodiscard]] FileError::Kind kindOfErrorCode(const std::error_code& code) noexcept
{
    if (code == std::errc::no_such_file_or_directory)
    {
        return FileError::Kind::NotFound;
    }
    if (code == std::errc::permission_denied || code == std::errc::operation_not_permitted ||
        code == std::errc::is_a_directory || code == std::errc::not_a_directory)
    {
        return FileError::Kind::AccessDenied;
    }
    return FileError::Kind::Io;
}

[[nodiscard]] FileError errorFromCode(const std::error_code& code, String what)
{
    return makeError(kindOfErrorCode(code), static_cast<Int64>(code.value()),
                     std::move(what) + ": " + code.message());
}

[[nodiscard]] FileError::Kind kindOfErrno(int code) noexcept
{
    if (code == ENOENT)
    {
        return FileError::Kind::NotFound;
    }
    if (code == EACCES || code == EPERM || code == EISDIR || code == ENOTDIR)
    {
        return FileError::Kind::AccessDenied;
    }
    return FileError::Kind::Io;
}

#if defined(_WIN32)

[[nodiscard]] FileError errorFromErrno(int code, String what)
{
    return makeError(kindOfErrno(code), code, std::move(what) + ": error " + std::to_string(code));
}

[[nodiscard]] FileError errorFromWin32(DWORD code, String what)
{
    FileError::Kind kind = FileError::Kind::Io;
    switch (code)
    {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
            kind = FileError::Kind::NotFound;
            break;
        case ERROR_ACCESS_DENIED:
        case ERROR_DIRECTORY:
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
            kind = FileError::Kind::AccessDenied;
            break;
        default:
            break;
    }
    return makeError(kind, static_cast<Int64>(code),
                     std::move(what) + ": error " + std::to_string(code));
}

#else

[[nodiscard]] FileError errorFromErrno(int code, String what)
{
    return makeError(kindOfErrno(code), code, std::move(what) + ": error " + std::to_string(code));
}

#endif

// Why an existing path could not be opened for reading or writing. A directory "exists" for
// std::filesystem::exists but cannot be opened as a file, which is the C#
// UnauthorizedAccessException.
[[nodiscard]] FileError openError(const std::filesystem::path& path)
{
    std::error_code code;
    const bool present = std::filesystem::exists(path, code);
    if (!present && !code)
    {
        return makeError(FileError::Kind::NotFound, 0, "Not found: " + detail::pathText(path));
    }
    return makeError(FileError::Kind::AccessDenied, 0, "Cannot open: " + detail::pathText(path));
}

[[nodiscard]] FileStatus shortRead(const std::filesystem::path& path)
{
    return std::unexpected(makeError(FileError::Kind::Io, 0,
                                     "The file ended before the requested bytes: " +
                                         detail::pathText(path)));
}

} // namespace

bool PhysicalFileSystem::exists(const std::filesystem::path& path) const
{
    // The C# File.Exists contract: true only for a regular file (symlinks followed), false for
    // a directory, a special file, or any error. readWithFallback relies on it to report a
    // directory as a missing copy, exactly like the reference.
    std::error_code code;
    const bool regular = std::filesystem::is_regular_file(path, code);
    return !code && regular;
}

FileResult<UInt64> PhysicalFileSystem::size(const std::filesystem::path& path) const
{
    // status() first: MSVC reports file_size() of a directory as 0 with no error, so the type
    // check is what keeps a directory from being read as an empty file. status() follows
    // symlinks, like File.Exists.
    std::error_code code;
    const std::filesystem::file_status status = std::filesystem::status(path, code);
    if (status.type() == std::filesystem::file_type::not_found)
    {
        return std::unexpected(makeError(FileError::Kind::NotFound, 0,
                                         "Not found: " + detail::pathText(path)));
    }
    if (code)
    {
        return std::unexpected(
            errorFromCode(code, "Cannot read the size of " + detail::pathText(path)));
    }
    if (!std::filesystem::is_regular_file(status))
    {
        // A directory (or another special file) is present but is not a file this layer may
        // read: the C# UnauthorizedAccessException family.
        return std::unexpected(makeError(FileError::Kind::AccessDenied, 0,
                                         "Not a regular file: " + detail::pathText(path)));
    }

    const std::uintmax_t bytes = std::filesystem::file_size(path, code);
    if (code)
    {
        return std::unexpected(
            errorFromCode(code, "Cannot read the size of " + detail::pathText(path)));
    }
    return static_cast<UInt64>(bytes);
}

FileStatus PhysicalFileSystem::readAt(const std::filesystem::path& path, UInt64 offset,
                                      MutableBytes destination) const
{
    if (destination.empty())
    {
        return {};
    }

    std::ifstream stream{path, std::ios::binary};
    if (!stream)
    {
        return std::unexpected(openError(path));
    }

    stream.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!stream)
    {
        return std::unexpected(
            makeError(FileError::Kind::Io, 0, "Cannot seek in " + detail::pathText(path)));
    }

    stream.read(reinterpret_cast<char*>(destination.data()),
                static_cast<std::streamsize>(destination.size()));
    if (stream.gcount() != static_cast<std::streamsize>(destination.size()) || stream.bad())
    {
        return shortRead(path);
    }
    return {};
}

FileStatus PhysicalFileSystem::writeAll(const std::filesystem::path& path, Bytes data) const
{
    std::ofstream stream{path, std::ios::binary | std::ios::trunc};
    if (!stream)
    {
        return std::unexpected(openError(path));
    }

    if (!data.empty())
    {
        stream.write(reinterpret_cast<const char*>(data.data()),
                     static_cast<std::streamsize>(data.size()));
    }
    stream.close();
    if (!stream)
    {
        return std::unexpected(
            makeError(FileError::Kind::Io, 0, "Cannot write " + detail::pathText(path)));
    }
    return {};
}

FileStatus PhysicalFileSystem::flushToDisk(const std::filesystem::path& path) const
{
#if defined(_WIN32)
    int handle = -1;
    const errno_t opened =
        _wsopen_s(&handle, path.c_str(), _O_RDWR | _O_BINARY, _SH_DENYNO, 0);
    if (opened != 0)
    {
        return std::unexpected(
            errorFromErrno(opened, "Cannot open to flush " + detail::pathText(path)));
    }
    const int result = _commit(handle);
    const int code = errno;
    _close(handle);
    if (result != 0)
    {
        return std::unexpected(errorFromErrno(code, "Cannot flush " + detail::pathText(path)));
    }
    return {};
#else
    const int handle = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (handle < 0)
    {
        return std::unexpected(
            errorFromErrno(errno, "Cannot open to flush " + detail::pathText(path)));
    }
    const int result = ::fsync(handle);
    const int code = errno;
    ::close(handle);
    if (result != 0)
    {
        return std::unexpected(errorFromErrno(code, "Cannot flush " + detail::pathText(path)));
    }
    return {};
#endif
}

FileStatus PhysicalFileSystem::replace(const std::filesystem::path& source,
                                       const std::filesystem::path& destination,
                                       const std::filesystem::path* backup) const
{
#if defined(_WIN32)
    const wchar_t* backupName = backup != nullptr ? backup->c_str() : nullptr;
    if (::ReplaceFileW(destination.c_str(), source.c_str(), backupName,
                       REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr) == 0)
    {
        return std::unexpected(
            errorFromWin32(::GetLastError(), "Cannot replace " + detail::pathText(destination)));
    }
    return {};
#else
    // POSIX rename is atomic but has no backup: copy the old destination to the backup first so
    // the main file is never missing, then rename. The pair is not atomic; the fallback read
    // accepts path, bak1, bak2 or tmp, which is the contract.
    std::error_code code;
    if (backup != nullptr)
    {
        std::filesystem::copy_file(destination, *backup,
                                   std::filesystem::copy_options::overwrite_existing, code);
        if (code)
        {
            return std::unexpected(
                errorFromCode(code, "Cannot back up " + detail::pathText(destination)));
        }
    }
    std::filesystem::rename(source, destination, code);
    if (code)
    {
        return std::unexpected(
            errorFromCode(code, "Cannot replace " + detail::pathText(destination)));
    }
    return {};
#endif
}

FileStatus PhysicalFileSystem::move(const std::filesystem::path& source,
                                    const std::filesystem::path& destination) const
{
    // The C# File.Move fails when the destination exists; std::filesystem::rename overwrites on
    // POSIX, so check first to keep one behaviour on every platform.
    if (exists(destination))
    {
        return std::unexpected(makeError(FileError::Kind::Io, 0,
                                         "Destination exists: " +
                                             detail::pathText(destination)));
    }
    std::error_code code;
    std::filesystem::rename(source, destination, code);
    if (code)
    {
        return std::unexpected(
            errorFromCode(code, "Cannot move " + detail::pathText(source)));
    }
    return {};
}

FileStatus PhysicalFileSystem::remove(const std::filesystem::path& path) const
{
    // The C# File.Delete contract: nothing happens when the file is missing; a directory is
    // UnauthorizedAccessException, never removed.
    std::error_code code;
    const std::filesystem::file_status status = std::filesystem::status(path, code);
    if (status.type() == std::filesystem::file_type::not_found)
    {
        return {}; // File.Delete does nothing when the file is missing.
    }
    if (code)
    {
        return std::unexpected(
            errorFromCode(code, "Cannot delete " + detail::pathText(path)));
    }
    if (!std::filesystem::is_regular_file(status))
    {
        return std::unexpected(makeError(FileError::Kind::AccessDenied, 0,
                                         "Not a regular file: " + detail::pathText(path)));
    }
    std::filesystem::remove(path, code);
    if (code)
    {
        return std::unexpected(
            errorFromCode(code, "Cannot delete " + detail::pathText(path)));
    }
    return {};
}

FileStatus PhysicalFileSystem::copy(const std::filesystem::path& source,
                                    const std::filesystem::path& destination,
                                    bool overwrite) const
{
    std::error_code code;
    std::filesystem::copy_file(
        source, destination,
        overwrite ? std::filesystem::copy_options::overwrite_existing
                  : std::filesystem::copy_options::none,
        code);
    if (code)
    {
        return std::unexpected(
            errorFromCode(code, "Cannot copy " + detail::pathText(source)));
    }
    return {};
}

const FileSystem& physicalFileSystem() noexcept
{
    static const PhysicalFileSystem instance;
    return instance;
}

} // namespace binjson2
