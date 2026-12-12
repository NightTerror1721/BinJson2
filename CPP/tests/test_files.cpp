#include <binjson2/container/container.hpp>
#include <binjson2/container/document.hpp>
#include <binjson2/container/encode_options.hpp>
#include <binjson2/container/integrity_key.hpp>
#include <binjson2/core/errors.hpp>
#include <binjson2/core/format_kind.hpp>
#include <binjson2/dom/dom_writer.hpp>
#include <binjson2/dom/object.hpp>
#include <binjson2/dom/value.hpp>
#include <binjson2/files/file.hpp>
#include <binjson2/files/file_error.hpp>
#include <binjson2/files/file_system.hpp>
#include <binjson2/files/file_types.hpp>

#include <files/path_text.hpp>

#include "support/memory_file_system.hpp"
#include "support/test_support.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace {

using binjson2::BackupPolicy;
using binjson2::Byte;
using binjson2::Bytes;
using binjson2::ByteVector;
using binjson2::Compression;
using binjson2::Document;
using binjson2::EncodeOptions;
using binjson2::Error;
using binjson2::ErrorCode;
using binjson2::FileAttempt;
using binjson2::FileError;
using binjson2::FileReadResult;
using binjson2::FileSource;
using binjson2::FileStatus;
using binjson2::FormatKind;
using binjson2::FourCC;
using binjson2::Header;
using binjson2::IntegrityKey;
using binjson2::LimitKind;
using binjson2::MutableBytes;
using binjson2::Object;
using binjson2::PhysicalFileSystem;
using binjson2::ReadLimits;
using binjson2::Section;
using binjson2::Size;
using binjson2::String;
using binjson2::StringView;
using binjson2::UInt8;
using binjson2::UInt32;
using binjson2::UInt64;
using binjson2::Value;
using binjson2::backup1Path;
using binjson2::backup2Path;
using binjson2::detect;
using binjson2::detectFormat;
using binjson2::physicalFileSystem;
using binjson2::read;
using binjson2::readAny;
using binjson2::readWithFallback;
using binjson2::tempPath;
using binjson2::writeAtomic;
using test_support::MemoryFileSystem;

// The C# FileTests path and kind.
constexpr const char* SavePathText = "save/slot1.rqsav";

[[nodiscard]] std::filesystem::path savePath()
{
    return std::filesystem::path{SavePathText};
}

[[nodiscard]] FourCC saveKind()
{
    return FourCC::fromString("TSAV");
}

[[nodiscard]] Bytes bytesOf(const ByteVector& data) noexcept
{
    return Bytes{data.data(), data.size()};
}

// A v1 string document: tag 0x0D, little-endian Int32 length, UTF-8 bytes (spec/FORMAT.md,
// section 14). The v1 readAny tests need a document longer than the 32-byte detection head.
[[nodiscard]] ByteVector v1String(StringView text)
{
    ByteVector data(5 + text.size(), Byte{0});
    data[0] = 0x0D;
    const auto length = static_cast<UInt32>(text.size());
    for (Size index = 0; index < 4; ++index)
    {
        data[1 + index] = static_cast<Byte>(length >> (8 * index));
    }
    if (!text.empty())
    {
        const auto* bytes = reinterpret_cast<const Byte*>(text.data());
        std::copy(bytes, bytes + text.size(), data.begin() + 5);
    }
    return data;
}

[[nodiscard]] MutableBytes mutableBytesOf(ByteVector& data) noexcept
{
    return MutableBytes{data.data(), data.size()};
}

// The bytes of a real file, read through the seam (empty when it cannot be read).
[[nodiscard]] ByteVector fileContents(const std::filesystem::path& path)
{
    const auto size = physicalFileSystem().size(path);
    if (!size)
    {
        return {};
    }
    ByteVector data(static_cast<Size>(*size));
    if (!data.empty() && !physicalFileSystem().readAt(path, 0, mutableBytesOf(data)).has_value())
    {
        return {};
    }
    return data;
}

// A path whose name no single-byte code page can represent: U+1F44B (waving hand), the CJK
// U+4FDD U+5B58 and U+00E9. Built from universal character names, and a u8 literal is UTF-8 on
// every compiler, so the source encoding does not matter.
[[nodiscard]] std::filesystem::path nonAcpName()
{
    return std::filesystem::path{u8"\U0001F44B \u4FDD\u5B58 caf\u00E9.bj2"};
}

[[nodiscard]] Bytes bytesOf(const std::string& text) noexcept
{
    return Bytes{reinterpret_cast<const Byte*>(text.data()), text.size()};
}

[[nodiscard]] String statusText(const FileStatus& status)
{
    return status ? String{"ok"} : status.error().to_string();
}

// {"version": n, "text": 50+n 'v's}, the C# FileTests Version() payload.
[[nodiscard]] Value makeVersion(int number)
{
    auto object = std::make_shared<Object>();
    object->set("version", Value::int64(number));
    object->set("text", Value::string(String(static_cast<Size>(50 + number), 'v')));
    return Value::object(std::move(object));
}

[[nodiscard]] ByteVector encodeVersion(int number, const IntegrityKey* key = nullptr)
{
    const ByteVector body = binjson2::encodeValue(makeVersion(number));
    EncodeOptions options{};
    options.kind = saveKind();
    options.contentVersion = static_cast<UInt32>(number);
    options.compression = Compression::None;
    options.key = key;
    return binjson2::encodeRaw(bytesOf(body), options);
}

[[nodiscard]] ByteVector encodeOptionsFile(const Value& value, Compression compression)
{
    const ByteVector body = binjson2::encodeValue(value);
    EncodeOptions options{};
    options.kind = saveKind();
    options.contentVersion = 1;
    options.compression = compression;
    return binjson2::encodeRaw(bytesOf(body), options);
}

// The root's "version" field, or -1 when the document does not read as that object.
[[nodiscard]] int versionIn(const Document& document)
{
    const auto root = document.readRoot();
    if (!root)
    {
        return -1;
    }
    const auto object = root->asObject();
    if (!object || *object == nullptr)
    {
        return -1;
    }
    const auto version = (*object)->at("version").asInt32();
    return version ? *version : -1;
}

[[nodiscard]] int versionIn(const FileReadResult& result)
{
    return result.document() != nullptr ? versionIn(result.document()->document()) : -1;
}

// The error of a failed read, or nullptr when it failed with an I/O FileError.
template <class T>
[[nodiscard]] const Error* dataError(const std::expected<T, binjson2::FileReadError>& outcome)
{
    return outcome.has_value() ? nullptr : std::get_if<Error>(&outcome.error());
}

template <class T>
[[nodiscard]] const FileError* ioError(const std::expected<T, binjson2::FileReadError>& outcome)
{
    return outcome.has_value() ? nullptr : std::get_if<FileError>(&outcome.error());
}

[[nodiscard]] bool sameSet(std::vector<std::filesystem::path> left,
                           std::vector<std::filesystem::path> right)
{
    std::sort(left.begin(), left.end());
    std::sort(right.begin(), right.end());
    return left == right;
}

[[nodiscard]] bool allAttemptsReadableOrMissing(const FileReadResult& result)
{
    return std::all_of(result.attempts().begin(), result.attempts().end(),
                       [](const FileAttempt& attempt) {
                           return !attempt.exists || attempt.dataCode.has_value();
                       });
}

[[nodiscard]] String attemptsText(const FileReadResult& result)
{
    String text;
    for (const FileAttempt& attempt : result.attempts())
    {
        if (!text.empty())
        {
            text += "; ";
        }
        text += attempt.to_string();
    }
    return text;
}

// The C# PrepareState: fill the memory file system with `existing` versions, then switch
// Replace support for the write under test.
void prepareState(MemoryFileSystem& fs, int existing, bool replaceUnsupported,
                  const BackupPolicy& policy)
{
    for (int number = 1; number <= existing; ++number)
    {
        const ByteVector data = encodeVersion(number);
        const auto status = writeAtomic(savePath(), bytesOf(data), policy, &fs);
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }
    fs.setReplaceUnsupported(replaceUnsupported);
}

// EveryInterruptionLeavesAGoodCopy: cut an uninterrupted write at each of its steps and prove a
// readable copy (the old version or the new one) survives, and that the next save works.
void interruptionMatrix(bool replaceUnsupported, int generations)
{
    const BackupPolicy policy{static_cast<UInt8>(generations)};
    for (int existing = 0; existing <= 3; ++existing)
    {
        MemoryFileSystem baseline;
        prepareState(baseline, existing, replaceUnsupported, policy);
        const UInt64 start = baseline.steps();
        const ByteVector next = encodeVersion(existing + 1);
        const auto intact = writeAtomic(savePath(), bytesOf(next), policy, &baseline);
        BINJSON2_REQUIRE_MSG(intact.has_value(), statusText(intact));
        const UInt64 steps = baseline.steps() - start;
        BINJSON2_REQUIRE_MSG(steps > 3, "an uninterrupted write must take more than 3 steps");

        for (UInt64 crash = 1; crash <= steps; ++crash)
        {
            const String where = "state " + std::to_string(existing) + ", crash " +
                                 std::to_string(crash) + "/" + std::to_string(steps);

            MemoryFileSystem fs;
            prepareState(fs, existing, replaceUnsupported, policy);
            fs.setCrashAtStep(fs.steps() + crash);
            const auto crashed = writeAtomic(savePath(), bytesOf(next), policy, &fs);
            BINJSON2_CHECK_MSG(!crashed.has_value(), where + ": the injected cut did not fail");
            fs.setCrashAtStep(0);

            {
                FileReadResult result =
                    readWithFallback(savePath(), {}, nullptr, nullptr, nullptr, &fs);
                if (existing == 0 && !result.found())
                {
                    // Nothing was there before; a cut write may leave nothing readable, but
                    // never something readable and wrong.
                    BINJSON2_CHECK_MSG(allAttemptsReadableOrMissing(result),
                                       where + ": " + attemptsText(result));
                }
                else
                {
                    BINJSON2_REQUIRE_MSG(result.found(), where + ": " + attemptsText(result));
                    const int version = versionIn(result);
                    BINJSON2_CHECK_MSG(version == existing || version == existing + 1,
                                       where + ": version " + std::to_string(version));
                }
            }

            // The next save after a restart works and is the one read.
            const ByteVector saved = encodeVersion(100);
            const auto recovered = writeAtomic(savePath(), bytesOf(saved), policy, &fs);
            BINJSON2_REQUIRE_MSG(recovered.has_value(), where + ": " + statusText(recovered));
            auto document = read(savePath(), {}, nullptr, nullptr, true, nullptr, &fs);
            BINJSON2_REQUIRE_MSG(document.has_value(), where + ": the recovered save does not read");
            BINJSON2_CHECK_MSG(versionIn(document->document()) == 100, where);
            BINJSON2_CHECK_MSG(!fs.contains(tempPath(savePath())), where + ": .tmp survived");
        }
    }
}

[[nodiscard]] std::filesystem::path makeTempDirectory()
{
    std::error_code code;
    const std::filesystem::path base = std::filesystem::temp_directory_path(code);
    if (code)
    {
        return {};
    }
    static std::atomic<unsigned> counter{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path directory =
        base / ("binjson2-files-" + std::to_string(stamp) + "-" +
                std::to_string(counter.fetch_add(1)));
    std::filesystem::create_directories(directory, code);
    return code ? std::filesystem::path{} : directory;
}

// Owns a directory so the smoke test cleans up even when a check returns early.
class TempDirectory final {
public:
    explicit TempDirectory(std::filesystem::path directory) : _path{std::move(directory)} {}

    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;
    TempDirectory(TempDirectory&&) = delete;
    TempDirectory& operator=(TempDirectory&&) = delete;
    ~TempDirectory()
    {
        std::error_code code;
        std::filesystem::remove_all(_path, code);
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return _path; }

private:
    std::filesystem::path _path;
};// ------------------------------------------------------------------ normal use

BINJSON2_TEST(writesRotateTwoBackups)
{
    MemoryFileSystem fs;
    for (int number = 1; number <= 4; ++number)
    {
        const ByteVector data = encodeVersion(number);
        const auto status = writeAtomic(savePath(), bytesOf(data), BackupPolicy{}, &fs);
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }

    BINJSON2_CHECK_MSG(sameSet(fs.paths(), {savePath(), backup1Path(savePath()),
                                            backup2Path(savePath())}),
                       "unexpected files after four writes");
    BINJSON2_CHECK(fs.flushes() == 4);

    const FourCC kind = saveKind();
    auto main = read(savePath(), {}, nullptr, &kind, true, nullptr, &fs);
    BINJSON2_REQUIRE(main.has_value());
    BINJSON2_CHECK(versionIn(main->document()) == 4);

    auto first = read(backup1Path(savePath()), {}, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(first.has_value());
    BINJSON2_CHECK(versionIn(first->document()) == 3);

    auto second = read(backup2Path(savePath()), {}, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(second.has_value());
    BINJSON2_CHECK(versionIn(second->document()) == 2);
}

BINJSON2_TEST(generationsAndFastPolicy)
{
    {
        MemoryFileSystem fs;
        for (int number = 1; number <= 3; ++number)
        {
            const ByteVector data = encodeVersion(number);
            const auto status = writeAtomic(savePath(), bytesOf(data), BackupPolicy{1}, &fs);
            BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
        }
        BINJSON2_CHECK_MSG(
            sameSet(fs.paths(), {savePath(), backup1Path(savePath())}),
            "one generation keeps the main file and .bak1 only");
        auto first = read(backup1Path(savePath()), {}, nullptr, nullptr, true, nullptr, &fs);
        BINJSON2_REQUIRE(first.has_value());
        BINJSON2_CHECK(versionIn(first->document()) == 2);
    }

    {
        MemoryFileSystem fs;
        for (int number = 1; number <= 3; ++number)
        {
            const ByteVector data = encodeVersion(number);
            const auto status = writeAtomic(savePath(), bytesOf(data), BackupPolicy::Fast, &fs);
            BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
        }
        BINJSON2_CHECK_MSG(sameSet(fs.paths(), {savePath()}), "the fast policy keeps no backup");
        BINJSON2_CHECK(fs.flushes() == 0);
    }

    BINJSON2_CHECK(BackupPolicy::Default.generations() == 2);
    BINJSON2_CHECK(BackupPolicy::Default.verifyAfterWrite());
    BINJSON2_CHECK(BackupPolicy::Default.flushToDisk());
    BINJSON2_CHECK(BackupPolicy::Fast.generations() == 0);
    BINJSON2_CHECK(!BackupPolicy::Fast.verifyAfterWrite());
    BINJSON2_CHECK(!BackupPolicy::Fast.flushToDisk());
    BINJSON2_CHECK(BackupPolicy{}.generations() == 2);
    BINJSON2_CHECK(!BackupPolicy::isValidGenerations(3));
}

BINJSON2_TEST(replaceFallbackWithTwoMoves)
{
    MemoryFileSystem fs;
    fs.setReplaceUnsupported(true);
    for (int number = 1; number <= 3; ++number)
    {
        const ByteVector data = encodeVersion(number);
        const auto status = writeAtomic(savePath(), bytesOf(data), BackupPolicy{}, &fs);
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }

    auto main = read(savePath(), {}, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(main.has_value());
    BINJSON2_CHECK(versionIn(main->document()) == 3);

    auto first = read(backup1Path(savePath()), {}, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(first.has_value());
    BINJSON2_CHECK(versionIn(first->document()) == 2);

    auto second = read(backup2Path(savePath()), {}, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(second.has_value());
    BINJSON2_CHECK(versionIn(second->document()) == 1);

    BINJSON2_CHECK(!fs.contains(tempPath(savePath())));
}

BINJSON2_TEST(verificationCatchesBadWrites)
{
    MemoryFileSystem fs;
    {
        const ByteVector first = encodeVersion(1);
        const auto status = writeAtomic(savePath(), bytesOf(first), BackupPolicy{}, &fs);
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }

    fs.setCorruptWrites(true);
    const ByteVector second = encodeVersion(2);
    const auto status = writeAtomic(savePath(), bytesOf(second), BackupPolicy{}, &fs);
    BINJSON2_REQUIRE_MSG(!status.has_value(), "a corrupted write must fail verification");
    BINJSON2_CHECK(status.error().kind == FileError::Kind::VerifyFailed);
    fs.setCorruptWrites(false);

    BINJSON2_CHECK(!fs.contains(tempPath(savePath())));
    auto document = read(savePath(), {}, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE_MSG(document.has_value(), "the original must be untouched");
    BINJSON2_CHECK(versionIn(document->document()) == 1);
}

BINJSON2_TEST(fallbackReportsEveryAttempt)
{
    MemoryFileSystem fs;
    for (int number = 1; number <= 3; ++number)
    {
        const ByteVector data = encodeVersion(number);
        const auto status = writeAtomic(savePath(), bytesOf(data), BackupPolicy{}, &fs);
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }

    ByteVector damaged = fs.file(savePath());
    BINJSON2_REQUIRE(!damaged.empty());
    damaged.back() = static_cast<Byte>(damaged.back() ^ 1);
    fs.set(savePath(), damaged);

    {
        const FourCC kind = saveKind();
        FileReadResult result = readWithFallback(savePath(), {}, nullptr, &kind, nullptr, &fs);
        BINJSON2_REQUIRE_MSG(result.found(), attemptsText(result));
        BINJSON2_CHECK(result.usedFallback());
        BINJSON2_CHECK(result.source() == FileSource::Backup1);
        BINJSON2_CHECK(versionIn(result) == 2);
        BINJSON2_REQUIRE(result.attempts().size() == 2);
        BINJSON2_CHECK(result.attempts()[0].dataCode == ErrorCode::HashMismatch);
        BINJSON2_CHECK(!result.attempts()[0].succeeded());
        BINJSON2_CHECK(result.attempts()[1].succeeded());
    }

    const std::array<Byte, 5> junk{1, 2, 3, 4, 5};
    fs.set(backup1Path(savePath()), Bytes{junk.data(), junk.size()});
    {
        FileReadResult result = readWithFallback(savePath(), {}, nullptr, nullptr, nullptr, &fs);
        BINJSON2_REQUIRE_MSG(result.found(), attemptsText(result));
        BINJSON2_CHECK(result.source() == FileSource::Backup2);
        BINJSON2_CHECK(versionIn(result) == 1);
        BINJSON2_REQUIRE(result.attempts().size() == 3);
        BINJSON2_CHECK(result.attempts()[1].dataCode == ErrorCode::BadMagic);
    }

    fs.erase(backup2Path(savePath()));
    {
        FileReadResult result = readWithFallback(savePath(), {}, nullptr, nullptr, nullptr, &fs);
        BINJSON2_CHECK(!result.found());
        BINJSON2_CHECK(!result.noneExists());
        BINJSON2_REQUIRE(result.attempts().size() == 4);
        BINJSON2_CHECK(!result.attempts()[2].exists);
        BINJSON2_CHECK(!result.attempts()[3].exists);
        BINJSON2_CHECK(result.attempts()[2].message == "File not found.");
        BINJSON2_CHECK(result.source() == FileSource::None);
    }

    {
        MemoryFileSystem empty;
        FileReadResult result = readWithFallback(savePath(), {}, nullptr, nullptr, nullptr, &empty);
        BINJSON2_CHECK(!result.found());
        BINJSON2_CHECK_MSG(result.noneExists(), "a new player, not a damaged save");
        BINJSON2_REQUIRE(result.attempts().size() == 4);
        BINJSON2_CHECK(result.attempts()[0].message == "File not found.");
    }
}

BINJSON2_TEST(kindAndKeyApplyToFallback)
{
    std::array<Byte, IntegrityKey::Size> keyBytes{};
    for (Size index = 0; index < keyBytes.size(); ++index)
    {
        keyBytes[index] = static_cast<Byte>(index + 1);
    }
    const IntegrityKey key = IntegrityKey::fromBytes(Bytes{keyBytes});

    MemoryFileSystem fs;
    {
        const ByteVector signedVersion = encodeVersion(1, &key);
        const auto status = writeAtomic(savePath(), bytesOf(signedVersion), BackupPolicy{}, &fs);
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }
    {
        const ByteVector unsignedVersion = encodeVersion(2);
        const auto status = writeAtomic(savePath(), bytesOf(unsignedVersion), BackupPolicy{}, &fs);
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }

    const FourCC kind = saveKind();
    FileReadResult result = readWithFallback(savePath(), {}, &key, &kind, nullptr, &fs);
    BINJSON2_REQUIRE_MSG(result.found(), attemptsText(result));
    BINJSON2_CHECK(result.source() == FileSource::Backup1);
    BINJSON2_REQUIRE(result.attempts().size() == 2);
    BINJSON2_CHECK(result.attempts()[0].dataCode == ErrorCode::HmacKeyRequired);
    BINJSON2_CHECK(versionIn(result) == 1);

    const FourCC other = FourCC::fromString("OTHR");
    auto wrongKind = read(savePath(), {}, nullptr, &other, true, nullptr, &fs);
    BINJSON2_REQUIRE(!wrongKind.has_value());
    const Error* error = dataError(wrongKind);
    BINJSON2_REQUIRE(error != nullptr);
    BINJSON2_CHECK(error->code() == ErrorCode::KindMismatch);
}

// ------------------------------------------------------------------ interrupted writes

BINJSON2_TEST(everyInterruptionLeavesAGoodCopy_supportedTwoGenerations)
{
    interruptionMatrix(false, 2);
}

BINJSON2_TEST(everyInterruptionLeavesAGoodCopy_unsupportedTwoGenerations)
{
    interruptionMatrix(true, 2);
}

BINJSON2_TEST(everyInterruptionLeavesAGoodCopy_supportedOneGeneration)
{
    interruptionMatrix(false, 1);
}

BINJSON2_TEST(everyInterruptionLeavesAGoodCopy_supportedNoGenerations)
{
    interruptionMatrix(false, 0);
}

BINJSON2_TEST(everyInterruptionLeavesAGoodCopy_unsupportedOneGeneration)
{
    interruptionMatrix(true, 1);
}

BINJSON2_TEST(everyInterruptionLeavesAGoodCopy_unsupportedNoGenerations)
{
    interruptionMatrix(true, 0);
}

// with generations 0 and no atomic replace, the commit removes the main file and then moves
// .tmp into place (the C# BJFile.ReplaceWithMoves). A cut between the two must still leave the
// new version readable, from .tmp.
BINJSON2_TEST(twoMoveCommitSurvivesACutAfterRemovingTheMainFile)
{
    const BackupPolicy policy{0};
    const int existing = 2;

    MemoryFileSystem baseline;
    prepareState(baseline, existing, true, policy);
    const UInt64 start = baseline.steps();
    const ByteVector next = encodeVersion(existing + 1);
    const auto intact = writeAtomic(savePath(), bytesOf(next), policy, &baseline);
    BINJSON2_REQUIRE_MSG(intact.has_value(), statusText(intact));
    const UInt64 steps = baseline.steps() - start;
    BINJSON2_REQUIRE(steps > 3);

    bool sawRemoval = false;
    for (UInt64 crash = 1; crash <= steps; ++crash)
    {
        const String where = "crash " + std::to_string(crash) + "/" + std::to_string(steps);

        MemoryFileSystem fs;
        prepareState(fs, existing, true, policy);
        fs.setCrashAtStep(fs.steps() + crash);
        const auto crashed = writeAtomic(savePath(), bytesOf(next), policy, &fs);
        BINJSON2_CHECK_MSG(!crashed.has_value(), where + ": the injected cut did not fail");
        fs.setCrashAtStep(0);
        if (fs.contains(savePath()))
        {
            continue; // the main file is still the old version
        }

        // The cut left no main file, so the only readable copy must be the temporary file,
        // holding the new version (never the old one, never a torn one).
        sawRemoval = true;
        BINJSON2_REQUIRE_MSG(fs.contains(tempPath(savePath())),
                             where + ": a failed two-move commit must keep .tmp");
        FileReadResult result = readWithFallback(savePath(), {}, nullptr, nullptr, nullptr, &fs);
        BINJSON2_REQUIRE_MSG(result.found(), where + ": " + attemptsText(result));
        BINJSON2_CHECK_MSG(result.source() == FileSource::Temp, where);
        BINJSON2_CHECK_MSG(versionIn(result) == existing + 1,
                           where + ": version " + std::to_string(versionIn(result)));

        const ByteVector repaired = encodeVersion(100);
        const auto repairedStatus = writeAtomic(savePath(), bytesOf(repaired), policy, &fs);
        BINJSON2_REQUIRE_MSG(repairedStatus.has_value(), where + ": " + statusText(repairedStatus));
        auto document = read(savePath(), {}, nullptr, nullptr, true, nullptr, &fs);
        BINJSON2_REQUIRE_MSG(document.has_value(), where + ": the repaired save does not read");
        BINJSON2_CHECK_MSG(versionIn(document->document()) == 100, where);
    }
    BINJSON2_CHECK_MSG(sawRemoval, "the two-move commit must remove the main file at some step");
}

// ------------------------------------------------------------------ other reads

BINJSON2_TEST(readAnyOpensBothFormats)
{
    MemoryFileSystem fs;

    const Value tree = makeVersion(1);
    fs.set("a.bj2", encodeOptionsFile(tree, Compression::Deflate));

    // A v1 string (spec/FORMAT.md, section 14). readAny imports it (PORT-014).
    const ByteVector legacy = v1String("legacy");
    fs.set("b.bjson", legacy);
    fs.set("c.txt", bytesOf(std::string{"hello"}));
    fs.set("d.empty", ByteVector{});

    auto container = readAny("a.bj2", {}, &fs);
    BINJSON2_REQUIRE(container.has_value());
    BINJSON2_CHECK(container->equals(tree));

    auto legacyFile = readAny("b.bjson", {}, &fs);
    BINJSON2_REQUIRE_MSG(legacyFile.has_value(), "the v1 file must import");
    BINJSON2_CHECK(legacyFile->asString() == StringView{"legacy"});

    auto text = readAny("c.txt", {}, &fs);
    BINJSON2_REQUIRE(!text.has_value());
    const Error* badMagic = dataError(text);
    BINJSON2_REQUIRE(badMagic != nullptr);
    BINJSON2_CHECK(badMagic->code() == ErrorCode::BadMagic);
    BINJSON2_CHECK(badMagic->offset() == 0);

    auto empty = readAny("d.empty", {}, &fs);
    BINJSON2_REQUIRE(!empty.has_value());
    const Error* emptyError = dataError(empty);
    BINJSON2_REQUIRE(emptyError != nullptr);
    BINJSON2_CHECK(emptyError->code() == ErrorCode::BadMagic);

    const auto aKind = detect("a.bj2", &fs);
    BINJSON2_REQUIRE(aKind.has_value());
    BINJSON2_CHECK(*aKind == FormatKind::Container);
    const auto bKind = detect("b.bjson", &fs);
    BINJSON2_REQUIRE(bKind.has_value());
    BINJSON2_CHECK(*bKind == FormatKind::LegacyV1);
    const auto cKind = detect("c.txt", &fs);
    BINJSON2_REQUIRE(cKind.has_value());
    BINJSON2_CHECK(*cKind == FormatKind::Unknown);
    const auto dKind = detect("d.empty", &fs);
    BINJSON2_REQUIRE(dKind.has_value());
    BINJSON2_CHECK(*dKind == FormatKind::Unknown);
}

BINJSON2_TEST(hugeDeclaredLengthIsRejectedBeforeLoading)
{
    MemoryFileSystem fs;
    ByteVector longer = encodeVersion(1);
    longer.resize(longer.size() + 1000);
    fs.set(savePath(), longer);

    const UInt64 readsBefore = fs.readCalls();
    const UInt64 bytesBefore = fs.readBytes();
    auto document = read(savePath(), {}, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(!document.has_value());
    const Error* mismatch = dataError(document);
    BINJSON2_REQUIRE(mismatch != nullptr);
    BINJSON2_CHECK(mismatch->code() == ErrorCode::LengthMismatch);
    BINJSON2_CHECK(mismatch->offset() == 16);
    BINJSON2_CHECK_MSG(fs.readCalls() - readsBefore == 1,
                       "the header must be the only read before the file is rejected");
    BINJSON2_CHECK_MSG(fs.readBytes() - bytesBefore == Header::Size,
                       "only the 32-byte header may be requested");

    const ReadLimits small = ReadLimits{}.withMaxDecodedBytes(10);
    fs.set(savePath(), encodeVersion(1));
    auto limited = read(savePath(), small, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(!limited.has_value());
    const Error* overLimit = dataError(limited);
    BINJSON2_REQUIRE(overLimit != nullptr);
    BINJSON2_CHECK(overLimit->code() == ErrorCode::LimitExceeded);
    BINJSON2_CHECK(overLimit->limit() == LimitKind::DecodedBytes);
}

BINJSON2_TEST(v1SizeLimitIsRejectedBeforeLoadingTheBody)
{
    // The legacy branch of readAny checks the reported size before the body is read, like the v2
    // header path above. The document is longer than the 32-byte detection head, so a body load
    // would add a second, longer readAt; only the head may be requested.
    MemoryFileSystem fs;
    const ByteVector legacy = v1String("a legacy v1 document with a longer body");
    BINJSON2_REQUIRE_MSG(legacy.size() > Header::Size,
                         "the document must be longer than the detection head");
    fs.set(savePath(), legacy);

    const UInt64 limit = legacy.size() - 1;
    const ReadLimits small = ReadLimits{}.withMaxDecodedBytes(limit);
    const UInt64 readsBefore = fs.readCalls();
    const UInt64 bytesBefore = fs.readBytes();

    auto value = readAny(savePath(), small, &fs);
    BINJSON2_REQUIRE(!value.has_value());
    const Error* over = dataError(value);
    BINJSON2_REQUIRE(over != nullptr);
    BINJSON2_CHECK(over->code() == ErrorCode::LimitExceeded);
    BINJSON2_CHECK(over->limit() == LimitKind::DecodedBytes);
    BINJSON2_CHECK(over->offset() == 0);
    BINJSON2_CHECK(over->path() == "$");
    const String expected = "Legacy file of " + std::to_string(legacy.size()) +
                            " bytes over the limit of " + std::to_string(limit) + ".";
    BINJSON2_CHECK_MSG(over->detail() == expected, over->to_string());

    BINJSON2_CHECK_MSG(fs.readCalls() - readsBefore == 1,
                       "the detection head must be the only read");
    BINJSON2_CHECK_MSG(fs.readBytes() - bytesBefore == Header::Size,
                       "only the 32-byte detection head may be requested");
    BINJSON2_CHECK_MSG(fs.readBytes() - bytesBefore < legacy.size(),
                       "a body load would have requested the whole file");

    // The same document at exactly the limit imports: the rejection is not over-eager.
    const auto accepted = readAny(savePath(), ReadLimits{}.withMaxDecodedBytes(legacy.size()), &fs);
    BINJSON2_REQUIRE_MSG(accepted.has_value(), "the v1 file at the limit must import");
    BINJSON2_CHECK(accepted->asString() == "a legacy v1 document with a longer body");
}

BINJSON2_TEST(detectReportsV2AndForeign)
{
    MemoryFileSystem fs;
    fs.set(savePath(), encodeVersion(1));
    const auto container = detect(savePath(), &fs);
    BINJSON2_REQUIRE(container.has_value());
    BINJSON2_CHECK(*container == FormatKind::Container);

    const std::array<Byte, 1> legacyNull{0x00};
    fs.set(savePath(), Bytes{legacyNull.data(), legacyNull.size()});
    const auto legacy = detect(savePath(), &fs);
    BINJSON2_REQUIRE(legacy.has_value());
    BINJSON2_CHECK(*legacy == FormatKind::LegacyV1);

    fs.set(savePath(), bytesOf(std::string{"hello"}));
    const auto foreign = detect(savePath(), &fs);
    BINJSON2_REQUIRE(foreign.has_value());
    BINJSON2_CHECK(*foreign == FormatKind::Unknown);

    fs.set(savePath(), ByteVector{});
    const auto empty = detect(savePath(), &fs);
    BINJSON2_REQUIRE(empty.has_value());
    BINJSON2_CHECK(*empty == FormatKind::Unknown);
}

BINJSON2_TEST(detectMissingFileIsNotFound)
{
    MemoryFileSystem fs;
    const auto kind = detect(savePath(), &fs);
    BINJSON2_REQUIRE(!kind.has_value());
    BINJSON2_CHECK(kind.error().kind == FileError::Kind::NotFound);

    auto document = read(savePath(), {}, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(!document.has_value());
    const FileError* missing = ioError(document);
    BINJSON2_REQUIRE(missing != nullptr);
    BINJSON2_CHECK(missing->kind == FileError::Kind::NotFound);

    const std::filesystem::path realMissing =
        std::filesystem::path{"binjson2-does-not-exist"} / "missing.bj2";
    const auto physical = detect(realMissing);
    BINJSON2_REQUIRE(!physical.has_value());
    BINJSON2_CHECK(physical.error().kind == FileError::Kind::NotFound);
}

BINJSON2_TEST(readTruncatedFileIsTruncated)
{
    MemoryFileSystem fs;
    ByteVector file = encodeVersion(1);
    file.resize(20);
    fs.set(savePath(), file);

    auto document = read(savePath(), {}, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(!document.has_value());
    const Error* error = dataError(document);
    BINJSON2_REQUIRE(error != nullptr);
    BINJSON2_CHECK(error->code() == ErrorCode::Truncated);
    BINJSON2_CHECK_MSG(error->offset() == 20, "Truncated is reported at the file length");
    BINJSON2_CHECK_MSG(error->detail().find("20 bytes") != StringView::npos,
                       "the detail names the file length");

    const auto kind = detect(savePath(), &fs);
    BINJSON2_REQUIRE(kind.has_value());
    BINJSON2_CHECK(*kind == FormatKind::Container);
}

BINJSON2_TEST(readRejectsBadHeader)
{
    MemoryFileSystem fs;
    const FourCC kind = saveKind();
    const ByteVector valid = encodeVersion(1);

    const auto codeAndOffset = [&](const ByteVector& data, ErrorCode code, binjson2::Int64 offset,
                                   std::string_view what) {
        fs.set(savePath(), data);
        auto document = read(savePath(), {}, nullptr, &kind, true, nullptr, &fs);
        BINJSON2_REQUIRE_MSG(!document.has_value(), std::string{what} + ": accepted");
        const Error* error = dataError(document);
        BINJSON2_REQUIRE_MSG(error != nullptr, std::string{what} + ": not a data error");
        BINJSON2_CHECK_MSG(error->code() == code,
                           std::string{what} + ": code " + std::string{binjson2::codeName(
                               error->code())});
        BINJSON2_CHECK_MSG(error->offset() == offset,
                           std::string{what} + ": offset " + std::to_string(error->offset()));
    };

    codeAndOffset(ByteVector{1, 2, 3, 4, 5}, ErrorCode::BadMagic, 0, "bad magic");

    ByteVector badVersion = valid;
    badVersion[4] = 2;
    codeAndOffset(badVersion, ErrorCode::UnsupportedContainerVersion, 4, "container version");

    ByteVector badFlags = valid;
    badFlags[5] = 0x80;
    codeAndOffset(badFlags, ErrorCode::UnknownFlags, 5, "unknown flags");

    ByteVector reserved = valid;
    reserved[6] = 1;
    codeAndOffset(reserved, ErrorCode::ReservedNotZero, 6, "reserved byte");
}

BINJSON2_TEST(readRejectsBadMac)
{
    std::array<Byte, IntegrityKey::Size> keyBytes{};
    std::array<Byte, IntegrityKey::Size> otherBytes{};
    for (Size index = 0; index < keyBytes.size(); ++index)
    {
        keyBytes[index] = static_cast<Byte>(index + 1);
        otherBytes[index] = static_cast<Byte>(0xF0 - index);
    }
    const IntegrityKey key = IntegrityKey::fromBytes(Bytes{keyBytes});
    const IntegrityKey other = IntegrityKey::fromBytes(Bytes{otherBytes});

    MemoryFileSystem fs;
    fs.set(savePath(), encodeVersion(1, &key));

    auto noKey = read(savePath(), {}, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(!noKey.has_value());
    const Error* required = dataError(noKey);
    BINJSON2_REQUIRE(required != nullptr);
    BINJSON2_CHECK(required->code() == ErrorCode::HmacKeyRequired);
    BINJSON2_CHECK(required->offset() == 32);

    auto wrongKey = read(savePath(), {}, &other, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(!wrongKey.has_value());
    const Error* mismatch = dataError(wrongKey);
    BINJSON2_REQUIRE(mismatch != nullptr);
    BINJSON2_CHECK(mismatch->code() == ErrorCode::HmacMismatch);
    BINJSON2_CHECK(mismatch->offset() == 32);

    auto ok = read(savePath(), {}, &key, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(ok.has_value());
    BINJSON2_CHECK(versionIn(ok->document()) == 1);
}

BINJSON2_TEST(readSectionedDocument)
{
    const ByteVector one = binjson2::encodeValue(Value::int64(7));
    const ByteVector two = binjson2::encodeValue(Value::string("s"));
    const std::array<Section, 2> sections{Section{"one", 1, bytesOf(one)},
                                          Section{"two", 2, bytesOf(two)}};

    EncodeOptions options{};
    options.kind = saveKind();
    options.contentVersion = 1;
    options.compression = Compression::None;
    const ByteVector file = binjson2::encodeSections(sections, options);

    MemoryFileSystem fs;
    fs.set(savePath(), file);

    auto document = read(savePath(), {}, nullptr, nullptr, true, nullptr, &fs);
    BINJSON2_REQUIRE(document.has_value());
    BINJSON2_CHECK(document->document().hasSections());
    BINJSON2_CHECK(document->document().sections().size() == 2);
    BINJSON2_CHECK(document->document().section("two") != nullptr);
    BINJSON2_CHECK(!document->fileBytes().empty());

    auto root = document->document().readSection("one");
    BINJSON2_REQUIRE(root.has_value());
    const auto sectionValue = (*root).asInt64();
    BINJSON2_REQUIRE(sectionValue.has_value());
    BINJSON2_CHECK(*sectionValue == 7);

    auto text = document->document().readSection("two");
    BINJSON2_REQUIRE(text.has_value());
    const auto value = (*text).asString();
    BINJSON2_REQUIRE(value.has_value());
    BINJSON2_CHECK(*value == "s");
}

BINJSON2_TEST(readRecoversFromTempFile)
{
    MemoryFileSystem fs;
    {
        const ByteVector first = encodeVersion(1);
        const auto status = writeAtomic(savePath(), bytesOf(first), BackupPolicy{}, &fs);
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }

    ByteVector damaged = fs.file(savePath());
    BINJSON2_REQUIRE(!damaged.empty());
    damaged[10] = static_cast<Byte>(damaged[10] ^ 0xFF);
    fs.set(savePath(), damaged);
    fs.set(tempPath(savePath()), encodeVersion(2));

    FileReadResult result = readWithFallback(savePath(), {}, nullptr, nullptr, nullptr, &fs);
    BINJSON2_REQUIRE_MSG(result.found(), attemptsText(result));
    BINJSON2_CHECK(result.source() == FileSource::Temp);
    BINJSON2_CHECK(result.usedFallback());
    BINJSON2_CHECK(versionIn(result) == 2);
    BINJSON2_REQUIRE(result.attempts().size() == 4);
    BINJSON2_CHECK(result.attempts()[0].exists);
    BINJSON2_CHECK(result.attempts()[0].dataCode == ErrorCode::HashMismatch);
    BINJSON2_CHECK(!result.attempts()[1].exists);
    BINJSON2_CHECK(!result.attempts()[2].exists);
    BINJSON2_CHECK(result.attempts()[3].succeeded());
}

BINJSON2_TEST(readRecoversFromBackup1)
{
    MemoryFileSystem fs;
    for (int number = 1; number <= 2; ++number)
    {
        const ByteVector data = encodeVersion(number);
        const auto status = writeAtomic(savePath(), bytesOf(data), BackupPolicy{}, &fs);
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }

    ByteVector damaged = fs.file(savePath());
    BINJSON2_REQUIRE(!damaged.empty());
    damaged[damaged.size() - 2] = static_cast<Byte>(damaged[damaged.size() - 2] ^ 0x10);
    fs.set(savePath(), damaged);

    FileReadResult result = readWithFallback(savePath(), {}, nullptr, nullptr, nullptr, &fs);
    BINJSON2_REQUIRE_MSG(result.found(), attemptsText(result));
    BINJSON2_CHECK(result.source() == FileSource::Backup1);
    BINJSON2_CHECK(versionIn(result) == 1);
    BINJSON2_REQUIRE(result.attempts().size() == 2);
    BINJSON2_CHECK(result.attempts()[0].dataCode == ErrorCode::HashMismatch);
    BINJSON2_CHECK(result.attempts()[1].succeeded());
    BINJSON2_CHECK_MSG(result.attempts()[1].path == backup1Path(savePath()),
                       "the attempt records the path it read");
}

BINJSON2_TEST(readRecoversFromBackup2)
{
    MemoryFileSystem fs;
    for (int number = 1; number <= 3; ++number)
    {
        const ByteVector data = encodeVersion(number);
        const auto status = writeAtomic(savePath(), bytesOf(data), BackupPolicy{}, &fs);
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }

    ByteVector damaged = fs.file(savePath());
    BINJSON2_REQUIRE(!damaged.empty());
    damaged.back() = static_cast<Byte>(damaged.back() ^ 1);
    fs.set(savePath(), damaged);
    const std::array<Byte, 5> junk{9, 9, 9, 9, 9};
    fs.set(backup1Path(savePath()), Bytes{junk.data(), junk.size()});

    FileReadResult result = readWithFallback(savePath(), {}, nullptr, nullptr, nullptr, &fs);
    BINJSON2_REQUIRE_MSG(result.found(), attemptsText(result));
    BINJSON2_CHECK(result.source() == FileSource::Backup2);
    BINJSON2_CHECK(versionIn(result) == 1);
    BINJSON2_REQUIRE(result.attempts().size() == 3);
    BINJSON2_CHECK(result.attempts()[0].dataCode == ErrorCode::HashMismatch);
    BINJSON2_CHECK(result.attempts()[1].dataCode == ErrorCode::BadMagic);
    BINJSON2_CHECK(result.attempts()[2].succeeded());
}

// ------------------------------------------------------------------ the real disk

BINJSON2_TEST(nonAcpPathsRenderWithoutThrowing)
{
    // pathText is the only path-to-text conversion in the layer: UTF-8, total, no throwing
    // conversion at the boundary (path::string() throws on MSVC for a character the active code
    // page cannot represent).
    const std::filesystem::path name = nonAcpName();
    const String text = binjson2::detail::pathText(name);
    const String expected =
        String{reinterpret_cast<const char*>(u8"\U0001F44B \u4FDD\u5B58 caf\u00E9.bj2")};
    BINJSON2_CHECK_MSG(text == expected, "pathText must produce the UTF-8 bytes");

#if defined(_WIN32)
    // path::u8string() throws filesystem_error for an unpaired surrogate on MSVC, so pathText
    // must convert by hand and substitute U+FFFD.
    std::wstring broken;
    broken.push_back(L'a');
    broken.push_back(static_cast<wchar_t>(0xD800));
    broken.push_back(L'b');
    const String replacement = binjson2::detail::pathText(std::filesystem::path{broken});
    BINJSON2_REQUIRE(replacement.size() == 5);
    const auto byteAt = [](const String& value, Size index) {
        return static_cast<unsigned char>(value[index]);
    };
    BINJSON2_CHECK(replacement.front() == 'a');
    BINJSON2_CHECK(replacement.back() == 'b');
    BINJSON2_CHECK(byteAt(replacement, 1) == 0xEF && byteAt(replacement, 2) == 0xBF &&
                   byteAt(replacement, 3) == 0xBD);
#endif

    {
        // FileAttempt::to_string renders the path with the same rule.
        const FileAttempt attempt{FileSource::Main, name, true, ErrorCode::HashMismatch,
                                  String{"damaged"}};
        BINJSON2_CHECK(attempt.to_string().find(text) != String::npos);
    }

    TempDirectory directory{makeTempDirectory()};
    BINJSON2_REQUIRE_MSG(!directory.path().empty(), "cannot create a temporary directory");
    const std::filesystem::path path = directory.path() / name;

    {
        // A missing non-ACP name: read reports NotFound and builds its message.
        auto absent = read(path);
        BINJSON2_REQUIRE_MSG(!absent.has_value(), "the file must be missing");
        const FileError* missing = ioError(absent);
        BINJSON2_REQUIRE(missing != nullptr);
        BINJSON2_CHECK(missing->kind == FileError::Kind::NotFound);
        BINJSON2_CHECK_MSG(missing->message.find(text) != String::npos,
                           "the message must carry the UTF-8 path");

        const auto detected = detect(path);
        BINJSON2_REQUIRE(!detected.has_value());
        BINJSON2_CHECK(detected.error().kind == FileError::Kind::NotFound);
    }

    {
        // A v1 file with that name: readAny imports it, so no path is rendered. The UTF-8 path
        // rule is still covered by the missing/damaged reads above.
        MemoryFileSystem fs;
        fs.set(name, v1String("legacy"));
        auto legacyFile = readAny(name, {}, &fs);
        BINJSON2_REQUIRE_MSG(legacyFile.has_value(), "the non-ACP v1 file must import");
        BINJSON2_CHECK(legacyFile->asString() == StringView{"legacy"});
    }

    {
        // A normal write, read and fallback on the real disk with that name.
        const ByteVector first = encodeVersion(1);
        const auto firstStatus = writeAtomic(path, bytesOf(first));
        BINJSON2_REQUIRE_MSG(firstStatus.has_value(), statusText(firstStatus));
        const ByteVector second = encodeVersion(2);
        const auto secondStatus = writeAtomic(path, bytesOf(second));
        BINJSON2_REQUIRE_MSG(secondStatus.has_value(), statusText(secondStatus));
        BINJSON2_CHECK_MSG(physicalFileSystem().exists(path), "a written file exists");

        auto document = read(path);
        BINJSON2_REQUIRE_MSG(document.has_value(), "the non-ACP save must read");
        BINJSON2_CHECK(versionIn(document->document()) == 2);

        ByteVector damaged = fileContents(path);
        BINJSON2_REQUIRE(!damaged.empty());
        damaged.back() = static_cast<Byte>(damaged.back() ^ 1);
        const auto damagedStatus = physicalFileSystem().writeAll(path, bytesOf(damaged));
        BINJSON2_REQUIRE_MSG(damagedStatus.has_value(), statusText(damagedStatus));

        FileReadResult result = readWithFallback(path);
        BINJSON2_REQUIRE_MSG(result.found(), attemptsText(result));
        BINJSON2_CHECK(result.source() == FileSource::Backup1);
        BINJSON2_CHECK(versionIn(result) == 1);
    }
}

BINJSON2_TEST(directoryIsNotARegularFile)
{
    // System.IO.File.Exists is false for a directory, so the fallback read treats it as a
    // missing copy; the read itself is the C# UnauthorizedAccessException family.
    TempDirectory directory{makeTempDirectory()};
    BINJSON2_REQUIRE_MSG(!directory.path().empty(), "cannot create a temporary directory");
    const std::filesystem::path& path = directory.path();
    const binjson2::FileSystem& fs = physicalFileSystem();

    BINJSON2_CHECK_MSG(!fs.exists(path), "File.Exists is false for a directory");
    const auto size = fs.size(path);
    BINJSON2_REQUIRE(!size.has_value());
    BINJSON2_CHECK(size.error().kind == FileError::Kind::AccessDenied);

    const auto detected = detect(path);
    BINJSON2_REQUIRE(!detected.has_value());
    BINJSON2_CHECK_MSG(detected.error().kind == FileError::Kind::AccessDenied,
                       "detect on a directory is AccessDenied, not Io");

    auto document = read(path);
    BINJSON2_REQUIRE(!document.has_value());
    const FileError* error = ioError(document);
    BINJSON2_REQUIRE(error != nullptr);
    BINJSON2_CHECK(error->kind == FileError::Kind::AccessDenied);

    FileReadResult result = readWithFallback(path);
    BINJSON2_CHECK(!result.found());
    BINJSON2_CHECK_MSG(result.noneExists(), "a directory is not a copy");
    BINJSON2_REQUIRE(result.attempts().size() == 4);
    for (const FileAttempt& attempt : result.attempts())
    {
        BINJSON2_CHECK(!attempt.exists);
        BINJSON2_CHECK_MSG(attempt.message == "File not found.",
                           "a directory reports the reference's missing-copy message");
    }

    // The C# File.Delete contract: a directory is not a file to delete.
    const auto removed = fs.remove(path);
    BINJSON2_REQUIRE(!removed.has_value());
    BINJSON2_CHECK(removed.error().kind == FileError::Kind::AccessDenied);
    BINJSON2_CHECK_MSG(std::filesystem::exists(path), "the directory must still be there");
}

BINJSON2_TEST(physicalFileSystemSmoke)
{
    TempDirectory directory{makeTempDirectory()};
    BINJSON2_REQUIRE_MSG(!directory.path().empty(), "cannot create a temporary directory");
    const std::filesystem::path path = directory.path() / "save.bj2";
    const FourCC kind = saveKind();

    for (int number = 1; number <= 3; ++number)
    {
        const ByteVector data = encodeVersion(number);
        const auto status = writeAtomic(path, bytesOf(data));
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }
    {
        auto document = read(path, {}, nullptr, &kind);
        BINJSON2_REQUIRE(document.has_value());
        BINJSON2_CHECK(versionIn(document->document()) == 3);
    }
    {
        auto document = read(backup2Path(path));
        BINJSON2_REQUIRE(document.has_value());
        BINJSON2_CHECK(versionIn(document->document()) == 1);
    }

    {
        const ByteVector fourth = encodeVersion(4);
        const auto status = writeAtomic(path, bytesOf(fourth));
        BINJSON2_REQUIRE_MSG(status.has_value(), statusText(status));
    }
    {
        auto document = read(path, {}, nullptr, &kind);
        BINJSON2_REQUIRE(document.has_value());
        BINJSON2_CHECK(versionIn(document->document()) == 4);
    }
    {
        auto document = read(backup2Path(path));
        BINJSON2_REQUIRE(document.has_value());
        BINJSON2_CHECK(versionIn(document->document()) == 2);
    }
    BINJSON2_CHECK(!std::filesystem::exists(tempPath(path)));

    // A damaged main file (the C# header + one byte) falls back to .bak1 with Truncated.
    const std::array<Byte, 5> damaged{0x42, 0x4A, 0x32, 0x00, 1};
    const binjson2::FileSystem& fs = physicalFileSystem();
    const auto written = fs.writeAll(path, Bytes{damaged.data(), damaged.size()});
    BINJSON2_REQUIRE_MSG(written.has_value(), statusText(written));

    {
        FileReadResult result = readWithFallback(path, {}, nullptr, &kind);
        BINJSON2_REQUIRE_MSG(result.found(), attemptsText(result));
        BINJSON2_CHECK(result.source() == FileSource::Backup1);
        BINJSON2_CHECK(versionIn(result) == 3);
        BINJSON2_REQUIRE(result.attempts().size() == 2);
        BINJSON2_CHECK(result.attempts()[0].dataCode == ErrorCode::Truncated);
    }

    const auto detected = detect(path);
    BINJSON2_REQUIRE(detected.has_value());
    BINJSON2_CHECK(*detected == FormatKind::Container);

    const auto size = fs.size(path);
    BINJSON2_REQUIRE(size.has_value());
    BINJSON2_CHECK(*size == damaged.size());

    std::array<Byte, 5> buffer{};
    const auto readBack = fs.readAt(path, 0, MutableBytes{buffer.data(), buffer.size()});
    BINJSON2_REQUIRE(readBack.has_value());
    BINJSON2_CHECK(buffer == damaged);
    BINJSON2_CHECK(!fs.readAt(path, 0, MutableBytes{buffer.data(), 6}).has_value());
    BINJSON2_CHECK(fs.flushToDisk(path).has_value());

    const std::filesystem::path copyPath = directory.path() / "copy.bin";
    BINJSON2_CHECK(fs.copy(path, copyPath, false).has_value());
    BINJSON2_CHECK(fs.exists(copyPath));
    BINJSON2_CHECK(!fs.copy(path, copyPath, false).has_value());
    BINJSON2_CHECK(fs.copy(path, copyPath, true).has_value());

    const std::filesystem::path movedPath = directory.path() / "moved.bin";
    BINJSON2_CHECK(fs.move(copyPath, movedPath).has_value());
    BINJSON2_CHECK(!fs.exists(copyPath));
    BINJSON2_CHECK(!fs.move(path, movedPath).has_value());
    BINJSON2_CHECK(fs.remove(movedPath).has_value());
    BINJSON2_CHECK(!fs.exists(movedPath));
    BINJSON2_CHECK_MSG(fs.remove(movedPath).has_value(), "deleting a missing file is not an error");

    // The physical replace keeps the old destination as the backup.
    const std::filesystem::path replacement = directory.path() / "replacement.bin";
    const std::array<Byte, 3> fresh{9, 8, 7};
    const auto freshWritten = fs.writeAll(replacement, Bytes{fresh.data(), fresh.size()});
    BINJSON2_REQUIRE_MSG(freshWritten.has_value(), statusText(freshWritten));
    const std::filesystem::path backup = directory.path() / "replaced.bak";
    const auto replaced = fs.replace(replacement, path, &backup);
    BINJSON2_REQUIRE_MSG(replaced.has_value(), statusText(replaced));
    BINJSON2_CHECK(!fs.exists(replacement));
    BINJSON2_CHECK(fs.exists(backup));
    const auto newSize = fs.size(path);
    BINJSON2_REQUIRE(newSize.has_value());
    BINJSON2_CHECK(*newSize == fresh.size());
    const auto backupSize = fs.size(backup);
    BINJSON2_REQUIRE(backupSize.has_value());
    BINJSON2_CHECK(*backupSize == damaged.size());
}

} // namespace

int main()
{
    return test_support::runAll();
}
