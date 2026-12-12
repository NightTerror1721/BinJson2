#include <binjson2/files/file.hpp>

#include <binjson2/container/container.hpp>
#include <binjson2/legacy/v1.hpp>

#include <container/header_check.hpp>
#include <files/path_text.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace binjson2 {

namespace {

// 64 KiB, the C# VerifyWritten compare chunk.
constexpr Size VerifyChunkBytes = 64 * 1024;
// BJFile.Detect and BJLegacyV1.IsLegacy never look past the first byte for "is this legacy";
// the container magic needs four.
constexpr Size DetectBytes = 4;
// The four copies readWithFallback tries, in order.
constexpr Size FallbackSources = 4;

[[nodiscard]] const FileSystem& fileSystemOf(const FileSystem* fs) noexcept
{
    return fs != nullptr ? *fs : physicalFileSystem();
}

[[nodiscard]] std::unexpected<FileReadError> dataFailure(Error error)
{
    return std::unexpected(FileReadError{std::move(error)});
}

[[nodiscard]] std::unexpected<FileReadError> ioFailure(FileError error)
{
    return std::unexpected(FileReadError{std::move(error)});
}

// The read path of BJFile.Load: size, header before body, then the whole file.
[[nodiscard]] FileReadExpected<ByteVector> loadFile(const FileSystem& fs,
                                                    const std::filesystem::path& path,
                                                    const ReadLimits& limits,
                                                    const FourCC* expectedKind)
{
    const auto reported = fs.size(path);
    if (!reported)
    {
        return ioFailure(reported.error());
    }
    const UInt64 fileLength = *reported;

    // No header can declare a file this large, and the reference cannot address it either.
    // Compile-time so a 64-bit build does not compare against an unreachable maximum.
    if constexpr (sizeof(Size) < sizeof(UInt64))
    {
        if (fileLength > static_cast<UInt64>(std::numeric_limits<Size>::max()))
        {
            return ioFailure(FileError{
                FileError::Kind::TooLarge, 0,
                "A file of " + std::to_string(fileLength) + " bytes is larger than this build " +
                    "can address."});
        }
    }

    std::array<Byte, Header::Size> head{};
    const Size headLength = static_cast<Size>(std::min<UInt64>(fileLength, Header::Size));
    if (headLength != 0)
    {
        if (auto status = fs.readAt(path, 0, MutableBytes{head.data(), headLength}); !status)
        {
            return ioFailure(status.error());
        }
    }

    // Header first: a damaged or foreign file is rejected after 32 bytes, before the body
    // allocation below. The declared lengths are checked against the size and the read limits
    // here, exactly like the C# CheckHeader.
    if (auto header = detail::checkFileHeader(Bytes{head.data(), headLength}, fileLength, limits,
                                              expectedKind);
        !header)
    {
        return dataFailure(header.error());
    }

    ByteVector file(static_cast<Size>(fileLength));
    if (headLength != 0)
    {
        std::copy_n(head.begin(), headLength, file.begin());
    }
    if (fileLength > headLength)
    {
        const Size bodyLength = static_cast<Size>(fileLength) - headLength;
        if (auto status = fs.readAt(path, headLength,
                                    MutableBytes{file.data() + headLength, bodyLength});
            !status)
        {
            return ioFailure(status.error());
        }
    }
    return file;
}

// Steps 2 and 3 of BJFile.WriteAtomic: read the temporary file back in bounded chunks and
// compare it. A mismatch removes the temporary file and reports VerifyFailed, leaving the
// original untouched.
[[nodiscard]] FileStatus verifyWritten(const FileSystem& fs, const std::filesystem::path& tmp,
                                       Bytes expected)
{
    const auto reported = fs.size(tmp);
    if (!reported)
    {
        return std::unexpected(reported.error());
    }

    bool same = *reported == static_cast<UInt64>(expected.size());
    ByteVector buffer(std::min<Size>(expected.size(), VerifyChunkBytes));
    Size position = 0;
    while (same && position < expected.size())
    {
        const Size count = std::min(buffer.size(), expected.size() - position);
        const MutableBytes chunk{buffer.data(), count};
        const auto read = fs.readAt(tmp, position, chunk);
        if (!read)
        {
            return std::unexpected(read.error());
        }
        if (!std::equal(chunk.begin(), chunk.end(), expected.begin() + position))
        {
            same = false;
        }
        position += count;
    }

    if (!same)
    {
        if (auto removed = fs.remove(tmp); !removed)
        {
            return std::unexpected(removed.error());
        }
        return std::unexpected(FileError{
            FileError::Kind::VerifyFailed, 0,
            "The written file does not read back the same; the original was left untouched: " +
                detail::pathText(tmp)});
    }
    return {};
}

// The portable commit of BJFile.ReplaceWithMoves. A stop between the two moves leaves the old
// file as the backup and the new one as x.tmp, both readable.
[[nodiscard]] FileStatus replaceWithMoves(const FileSystem& fs, const std::filesystem::path& tmp,
                                          const std::filesystem::path& path,
                                          const std::filesystem::path* backup)
{
    if (!fs.exists(tmp))
    {
        if (fs.exists(path))
        {
            return {}; // The replace finished its work before reporting a failure.
        }
        return std::unexpected(FileError{
            FileError::Kind::NotFound, 0,
            "The temporary file disappeared before it replaced the original: " +
                detail::pathText(tmp)});
    }

    if (fs.exists(path))
    {
        if (backup != nullptr)
        {
            if (auto status = fs.remove(*backup); !status)
            {
                return status;
            }
            if (auto status = fs.move(path, *backup); !status)
            {
                return status;
            }
        }
        else if (auto status = fs.remove(path); !status)
        {
            return status;
        }
    }
    return fs.move(tmp, path);
}

// Steps 4 and 5 of BJFile.WriteAtomic: rotate the backups and move the temporary file into
// place.
[[nodiscard]] FileStatus commit(const FileSystem& fs, const std::filesystem::path& path,
                                const std::filesystem::path& tmp, const BackupPolicy& policy)
{
    if (!fs.exists(path))
    {
        return fs.move(tmp, path);
    }

    const UInt8 generations = policy.generations();
    const std::filesystem::path bak1 = backup1Path(path);
    if (generations == 2 && fs.exists(bak1))
    {
        const std::filesystem::path bak2 = backup2Path(path);
        if (auto status = fs.remove(bak2); !status)
        {
            return status;
        }
        if (auto status = fs.move(bak1, bak2); !status)
        {
            return status;
        }
    }

    const std::filesystem::path* backup = generations > 0 ? &bak1 : nullptr;
    const auto replaced = fs.replace(tmp, path, backup);
    if (replaced)
    {
        return {};
    }

    // The C# catch filter: no File.Replace here, or it failed the way a locked or unavailable
    // destination fails. A simulated cut and any other kind are reported as they are, so a
    // cut inside Replace stops where the process would have stopped.
    switch (replaced.error().kind)
    {
        case FileError::Kind::Unsupported:
        case FileError::Kind::Io:
        case FileError::Kind::AccessDenied:
            return replaceWithMoves(fs, tmp, path, backup);
        case FileError::Kind::NotFound:
        case FileError::Kind::TooLarge:
        case FileError::Kind::VerifyFailed:
        case FileError::Kind::Other:
            break;
    }
    return replaced;
}

[[nodiscard]] FileSource sourceAt(Size index) noexcept
{
    switch (index)
    {
        case 1:
            return FileSource::Backup1;
        case 2:
            return FileSource::Backup2;
        case 3:
            return FileSource::Temp;
        default:
            return FileSource::Main;
    }
}

[[nodiscard]] std::filesystem::path pathOf(const std::filesystem::path& path,
                                           FileSource source)
{
    switch (source)
    {
        case FileSource::Backup1:
            return backup1Path(path);
        case FileSource::Backup2:
            return backup2Path(path);
        case FileSource::Temp:
            return tempPath(path);
        case FileSource::None:
        case FileSource::Main:
            break;
    }
    return path;
}

} // namespace

FileResult<FormatKind> detect(const std::filesystem::path& path, const FileSystem* fs)
{
    BINJSON2_ASSERT(!path.empty());
    const FileSystem& system = fileSystemOf(fs);
    const auto reported = system.size(path);
    if (!reported)
    {
        return std::unexpected(reported.error());
    }

    std::array<Byte, DetectBytes> head{};
    const Size count = static_cast<Size>(std::min<UInt64>(*reported, DetectBytes));
    if (count != 0)
    {
        if (auto status = system.readAt(path, 0, MutableBytes{head.data(), count}); !status)
        {
            return std::unexpected(status.error());
        }
    }
    return detectFormat(Bytes{head.data(), count});
}

FileReadOutcome read(const std::filesystem::path& path, ReadLimits limits,
                     const IntegrityKey* key, const FourCC* expectedKind, bool validateValues,
                     const TypeRegistry* types, const FileSystem* fs)
{
    BINJSON2_ASSERT(!path.empty());
    const FileSystem& system = fileSystemOf(fs);
    auto loaded = loadFile(system, path, limits, expectedKind);
    if (!loaded)
    {
        // Moved, not copied: GCC 15 reports a false -Wmaybe-uninitialized for the copied
        // string inside a variant on the copy path.
        return std::unexpected(std::move(loaded.error()));
    }

    ByteVector file = std::move(*loaded);
    auto decoded = decodeContainer(Bytes{file.data(), file.size()}, limits, key, expectedKind,
                                   validateValues, types);
    if (!decoded)
    {
        return dataFailure(decoded.error());
    }
    return FileDocument{std::move(file), std::move(*decoded)};
}

FileReadResult readWithFallback(const std::filesystem::path& path, ReadLimits limits,
                                const IntegrityKey* key, const FourCC* expectedKind,
                                const TypeRegistry* types, const FileSystem* fs)
{
    BINJSON2_ASSERT(!path.empty());
    const FileSystem& system = fileSystemOf(fs);

    std::vector<FileAttempt> attempts;
    attempts.reserve(FallbackSources);
    for (Size index = 0; index < FallbackSources; ++index)
    {
        const FileSource source = sourceAt(index);
        const std::filesystem::path candidate = pathOf(path, source);
        if (!system.exists(candidate))
        {
            attempts.push_back(
                FileAttempt{source, candidate, false, std::nullopt, "File not found."});
            continue;
        }

        FileReadOutcome outcome = read(candidate, limits, key, expectedKind, true, types, &system);
        if (outcome)
        {
            attempts.push_back(FileAttempt{source, candidate, true, std::nullopt, String{}});
            return FileReadResult{std::optional<FileDocument>{std::move(*outcome)}, source,
                                  std::move(attempts)};
        }

        const FileReadError& failure = outcome.error();
        if (const Error* data = std::get_if<Error>(&failure); data != nullptr)
        {
            attempts.push_back(
                FileAttempt{source, candidate, true, data->code(), data->to_string()});
        }
        else
        {
            const FileError& io = std::get<FileError>(failure);
            attempts.push_back(FileAttempt{source, candidate,
                                           io.kind != FileError::Kind::NotFound, std::nullopt,
                                           io.message});
        }
    }
    return FileReadResult{std::nullopt, FileSource::None, std::move(attempts)};
}

FileStatus writeAtomic(const std::filesystem::path& path, Bytes data,
                       const BackupPolicy& policy, const FileSystem* fs)
{
    BINJSON2_ASSERT(!path.empty());
    const FileSystem& system = fileSystemOf(fs);
    const std::filesystem::path tmp = tempPath(path);

    if (auto status = system.writeAll(tmp, data); !status)
    {
        return status;
    }
    if (policy.flushToDisk())
    {
        if (auto status = system.flushToDisk(tmp); !status)
        {
            return status;
        }
    }
    if (policy.verifyAfterWrite())
    {
        if (auto status = verifyWritten(system, tmp, data); !status)
        {
            return status;
        }
    }
    return commit(system, path, tmp, policy);
}

FileValueOutcome readAny(const std::filesystem::path& path, ReadLimits limits,
                         const FileSystem* fs)
{
    BINJSON2_ASSERT(!path.empty());
    const FileSystem& system = fileSystemOf(fs);
    const auto reported = system.size(path);
    if (!reported)
    {
        return ioFailure(reported.error());
    }
    const UInt64 fileLength = *reported;

    if constexpr (sizeof(Size) < sizeof(UInt64))
    {
        if (fileLength > static_cast<UInt64>(std::numeric_limits<Size>::max()))
        {
            return ioFailure(FileError{
                FileError::Kind::TooLarge, 0,
                "A file of " + std::to_string(fileLength) + " bytes is larger than this build " +
                    "can address."});
        }
    }

    std::array<Byte, Header::Size> head{};
    const Size headLength = static_cast<Size>(std::min<UInt64>(fileLength, Header::Size));
    if (headLength != 0)
    {
        if (auto status = system.readAt(path, 0, MutableBytes{head.data(), headLength}); !status)
        {
            return ioFailure(status.error());
        }
    }

    const FormatKind kind = detectFormat(Bytes{head.data(), headLength});
    if (kind == FormatKind::Container)
    {
        if (auto header = detail::checkFileHeader(Bytes{head.data(), headLength}, fileLength,
                                                  limits, nullptr);
            !header)
        {
            return dataFailure(header.error());
        }
    }
    else if (kind == FormatKind::LegacyV1)
    {
        // The reference checks the size before reading the body (BJFile.ReadAny): a v1 file is
        // also addressable by an Int32 length. The import re-checks the same limit below.
        const UInt64 legacyLimit =
            static_cast<UInt64>(std::numeric_limits<Int32>::max() - 64);
        if (fileLength > limits.maxDecodedBytes() || fileLength > legacyLimit)
        {
            return dataFailure(Error{
                ErrorCode::LimitExceeded,
                "Legacy file of " + std::to_string(fileLength) + " bytes over the limit of " +
                    std::to_string(limits.maxDecodedBytes()) + ".",
                0, "$", LimitKind::DecodedBytes});
        }
    }
    else
    {
        return dataFailure(Error{ErrorCode::BadMagic,
                                 "Neither a BinJson 2 nor a legacy BinJson file.", 0, "$"});
    }

    ByteVector file(static_cast<Size>(fileLength));
    if (headLength != 0)
    {
        std::copy_n(head.begin(), headLength, file.begin());
    }
    if (fileLength > headLength)
    {
        const Size bodyLength = static_cast<Size>(fileLength) - headLength;
        if (auto status = system.readAt(path, headLength,
                                       MutableBytes{file.data() + headLength, bodyLength});
            !status)
        {
            return ioFailure(status.error());
        }
    }

    if (kind == FormatKind::LegacyV1)
    {
        auto imported = legacy::import(Bytes{file.data(), file.size()}, limits);
        if (!imported)
        {
            return dataFailure(std::move(imported.error()));
        }
        return std::move(*imported);
    }

    auto decoded = decodeContainer(Bytes{file.data(), file.size()}, limits, nullptr, nullptr,
                                   false, nullptr);
    if (!decoded)
    {
        return dataFailure(decoded.error());
    }
    auto root = decoded->readRoot();
    if (!root)
    {
        return dataFailure(root.error());
    }
    return std::move(*root);
}

} // namespace binjson2
