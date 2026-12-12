#include "support/memory_file_system.hpp"

#include <files/path_text.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

namespace test_support {

namespace {

using binjson2::Byte;
using binjson2::ByteVector;
using binjson2::Bytes;
using binjson2::FileError;
using binjson2::FileStatus;
using binjson2::MutableBytes;
using binjson2::Size;
using binjson2::UInt64;

[[nodiscard]] std::unexpected<FileError> failure(FileError::Kind kind, std::string message)
{
    return std::unexpected(FileError{kind, 0, std::move(message)});
}

} // namespace

bool MemoryFileSystem::has(const std::filesystem::path& path) const
{
    return _files.find(path) != _files.end();
}

bool MemoryFileSystem::advanceStep() const
{
    ++_steps;
    return _crashAtStep != 0 && _steps == _crashAtStep;
}

FileError MemoryFileSystem::crashError() const
{
    return FileError{FileError::Kind::Other, 0,
                     "Simulated crash at step " + std::to_string(_steps) + "."};
}

bool MemoryFileSystem::exists(const std::filesystem::path& path) const
{
    return has(path);
}

binjson2::FileResult<UInt64> MemoryFileSystem::size(const std::filesystem::path& path) const
{
    const auto found = _files.find(path);
    if (found == _files.end())
    {
        return failure(FileError::Kind::NotFound, "Not found: " + binjson2::detail::pathText(path));
    }
    return static_cast<UInt64>(found->second.size());
}

FileStatus MemoryFileSystem::readAt(const std::filesystem::path& path, UInt64 offset,
                                    MutableBytes destination) const
{
    ++_reads;
    _readBytes += static_cast<UInt64>(destination.size());
    const auto found = _files.find(path);
    if (found == _files.end())
    {
        return failure(FileError::Kind::NotFound, "Not found: " + binjson2::detail::pathText(path));
    }

    const ByteVector& stored = found->second;
    if (offset > static_cast<UInt64>(stored.size()))
    {
        return failure(FileError::Kind::Io,
                       "The file ended before the requested bytes: " +
                           binjson2::detail::pathText(path));
    }
    const Size available = stored.size() - static_cast<Size>(offset);
    if (available < destination.size())
    {
        return failure(FileError::Kind::Io,
                       "The file ended before the requested bytes: " +
                           binjson2::detail::pathText(path));
    }
    std::copy_n(stored.begin() + static_cast<std::ptrdiff_t>(offset), destination.size(),
                destination.begin());
    return {};
}

FileStatus MemoryFileSystem::writeAll(const std::filesystem::path& path, Bytes data) const
{
    ByteVector& stored = _files[path];
    stored.clear();
    const Size half = data.size() / 2;

    // The first half is on the disk before the first step, so a cut here leaves a torn file.
    stored.assign(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(half));
    if (advanceStep())
    {
        return std::unexpected(crashError());
    }

    stored.insert(stored.end(), data.begin() + static_cast<std::ptrdiff_t>(half), data.end());
    if (_corruptWrites && !stored.empty())
    {
        stored.back() = static_cast<Byte>(stored.back() ^ 0x5A);
    }
    if (advanceStep())
    {
        return std::unexpected(crashError());
    }
    return {};
}

FileStatus MemoryFileSystem::flushToDisk(const std::filesystem::path&) const
{
    if (advanceStep())
    {
        return std::unexpected(crashError());
    }
    ++_flushes;
    return {};
}

FileStatus MemoryFileSystem::replace(const std::filesystem::path& source,
                                     const std::filesystem::path& destination,
                                     const std::filesystem::path* backup) const
{
    if (_replaceUnsupported)
    {
        return failure(FileError::Kind::Unsupported, "No File.Replace here.");
    }
    if (!has(source) || !has(destination))
    {
        return failure(FileError::Kind::NotFound, "Replace needs both files.");
    }
    if (advanceStep())
    {
        return std::unexpected(crashError());
    }

    if (backup != nullptr)
    {
        _files[*backup] = _files[destination];
    }
    _files[destination] = _files[source];
    _files.erase(source);
    return {};
}

FileStatus MemoryFileSystem::move(const std::filesystem::path& source,
                                  const std::filesystem::path& destination) const
{
    if (!has(source))
    {
        return failure(FileError::Kind::NotFound, "Not found: " + binjson2::detail::pathText(source));
    }
    if (has(destination))
    {
        return failure(FileError::Kind::Io, "Destination exists: " + binjson2::detail::pathText(destination));
    }
    if (advanceStep())
    {
        return std::unexpected(crashError());
    }

    _files[destination] = std::move(_files[source]);
    _files.erase(source);
    return {};
}

FileStatus MemoryFileSystem::remove(const std::filesystem::path& path) const
{
    if (!has(path))
    {
        return {};
    }
    if (advanceStep())
    {
        return std::unexpected(crashError());
    }
    _files.erase(path);
    return {};
}

FileStatus MemoryFileSystem::copy(const std::filesystem::path& source,
                                  const std::filesystem::path& destination,
                                  bool overwrite) const
{
    if (!has(source))
    {
        return failure(FileError::Kind::NotFound, "Not found: " + binjson2::detail::pathText(source));
    }
    if (!overwrite && has(destination))
    {
        return failure(FileError::Kind::Io, "Destination exists: " + binjson2::detail::pathText(destination));
    }
    if (advanceStep())
    {
        return std::unexpected(crashError());
    }

    _files[destination] = _files[source];
    return {};
}

void MemoryFileSystem::set(const std::filesystem::path& path, Bytes data)
{
    _files[path].assign(data.begin(), data.end());
}

void MemoryFileSystem::set(const std::filesystem::path& path, const ByteVector& data)
{
    _files[path] = data;
}

ByteVector MemoryFileSystem::file(const std::filesystem::path& path) const
{
    const auto found = _files.find(path);
    return found == _files.end() ? ByteVector{} : found->second;
}

bool MemoryFileSystem::contains(const std::filesystem::path& path) const
{
    return has(path);
}

void MemoryFileSystem::erase(const std::filesystem::path& path)
{
    _files.erase(path);
}

std::vector<std::filesystem::path> MemoryFileSystem::paths() const
{
    std::vector<std::filesystem::path> result;
    result.reserve(_files.size());
    for (const auto& entry : _files)
    {
        result.push_back(entry.first);
    }
    return result;
}

} // namespace test_support
