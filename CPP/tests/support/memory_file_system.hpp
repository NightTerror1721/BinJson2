#pragma once

// In-memory FileSystem for the file-layer tests (the C# MemoryFileSystem). It proves the
// atomic-write contract: every operation that changes the storage is a numbered step, and
// setCrashAtStep() makes that step fail with Kind::Other, modelling a process or machine stop
// at that point. Reads consume no steps, exactly like the C# test double, so the interruption
// matrix counts only the steps a real write performs.
//
// `writeAll` stores the file in two halves with one step between them, so a cut leaves a torn
// file (part of the bytes) the way a power cut does, like the two steps of the C# WriteStream.

#include <binjson2/files/file_system.hpp>

#include <filesystem>
#include <map>
#include <vector>

namespace test_support {

class MemoryFileSystem final : public binjson2::FileSystem {
public:
    MemoryFileSystem() = default;
    MemoryFileSystem(const MemoryFileSystem&) = delete;
    MemoryFileSystem& operator=(const MemoryFileSystem&) = delete;
    MemoryFileSystem(MemoryFileSystem&&) = delete;
    MemoryFileSystem& operator=(MemoryFileSystem&&) = delete;
    ~MemoryFileSystem() override = default;

    // ---------------------------------------------------------------- FileSystem

    [[nodiscard]] bool exists(const std::filesystem::path& path) const override;
    [[nodiscard]] binjson2::FileResult<binjson2::UInt64> size(
        const std::filesystem::path& path) const override;
    [[nodiscard]] binjson2::FileStatus readAt(const std::filesystem::path& path,
                                              binjson2::UInt64 offset,
                                              binjson2::MutableBytes destination) const override;
    [[nodiscard]] binjson2::FileStatus writeAll(const std::filesystem::path& path,
                                                binjson2::Bytes data) const override;
    [[nodiscard]] binjson2::FileStatus flushToDisk(
        const std::filesystem::path& path) const override;
    [[nodiscard]] binjson2::FileStatus replace(
        const std::filesystem::path& source, const std::filesystem::path& destination,
        const std::filesystem::path* backup) const override;
    [[nodiscard]] binjson2::FileStatus move(
        const std::filesystem::path& source,
        const std::filesystem::path& destination) const override;
    [[nodiscard]] binjson2::FileStatus remove(const std::filesystem::path& path) const override;
    [[nodiscard]] binjson2::FileStatus copy(const std::filesystem::path& source,
                                            const std::filesystem::path& destination,
                                            bool overwrite) const override;

    // ---------------------------------------------------------------- failure injection

    // Step that fails; 0 never.
    void setCrashAtStep(binjson2::UInt64 step) noexcept { _crashAtStep = step; }
    // Steps done so far.
    [[nodiscard]] binjson2::UInt64 steps() const noexcept { return _steps; }
    // readAt calls made so far (the size probe is separate): proves the header is the only read
    // before a file is rejected.
    [[nodiscard]] binjson2::UInt64 readCalls() const noexcept { return _reads; }
    // Bytes requested through readAt so far: a body load would add its whole length, so a
    // rejection may account for at most the header bytes.
    [[nodiscard]] binjson2::UInt64 readBytes() const noexcept { return _readBytes; }
    // When true, replace reports Unsupported (the two-move fallback runs).
    void setReplaceUnsupported(bool value) noexcept { _replaceUnsupported = value; }
    // When true, every write stores the last byte changed (a bad disk or driver).
    void setCorruptWrites(bool value) noexcept { _corruptWrites = value; }
    [[nodiscard]] binjson2::UInt64 flushes() const noexcept { return _flushes; }

    // ---------------------------------------------------------------- direct access

    void set(const std::filesystem::path& path, binjson2::Bytes data);
    void set(const std::filesystem::path& path, const binjson2::ByteVector& data);
    // A copy of the stored bytes.
    [[nodiscard]] binjson2::ByteVector file(const std::filesystem::path& path) const;
    [[nodiscard]] bool contains(const std::filesystem::path& path) const;
    void erase(const std::filesystem::path& path);
    // Every stored path, in the map's ordered order.
    [[nodiscard]] std::vector<std::filesystem::path> paths() const;

private:
    // Counts one mutating step; true when this is the injected cut.
    [[nodiscard]] bool advanceStep() const;
    [[nodiscard]] binjson2::FileError crashError() const;
    [[nodiscard]] bool has(const std::filesystem::path& path) const;

    // mutable: the seam is a handle to logically mutable storage (see file_system.hpp).
    mutable std::map<std::filesystem::path, binjson2::ByteVector> _files{};
    mutable binjson2::UInt64 _steps = 0;
    mutable binjson2::UInt64 _reads = 0;
    mutable binjson2::UInt64 _readBytes = 0;
    mutable binjson2::UInt64 _flushes = 0;
    binjson2::UInt64 _crashAtStep = 0;
    bool _replaceUnsupported = false;
    bool _corruptWrites = false;
};

} // namespace test_support
