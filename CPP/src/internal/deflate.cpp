#include <internal/deflate.hpp>

#include <expected>
#include <limits>
#include <new>
#include <string>
#include <utility>

#include <miniz.h>

namespace binjson2::detail {
namespace {

// miniz packs the Deflate state behind a C stream struct; every init must be paired with its
// end. This guard owns that pairing, so an early return or a throw cannot leak the 32 KiB
// window. The end function is one of mz_deflateEnd/mz_inflateEnd, both int(mz_streamp).
class StreamSession final {
public:
    StreamSession() noexcept = default;
    StreamSession(const StreamSession&) = delete;
    StreamSession& operator=(const StreamSession&) = delete;
    StreamSession(StreamSession&&) = delete;
    StreamSession& operator=(StreamSession&&) = delete;

    ~StreamSession()
    {
        if (_end != nullptr)
        {
            _end(&_stream);
        }
    }

    void attach(int (*end)(mz_streamp)) noexcept { _end = end; }

    [[nodiscard]] mz_stream& stream() noexcept { return _stream; }

private:
    mz_stream _stream{};
    int (*_end)(mz_streamp) = nullptr;
};

// miniz predates const-correctness: next_in is `unsigned char*` although the compressor and
// decompressor only read it. Byte is unsigned char, so the cast changes no representation.
[[nodiscard]] unsigned char* inputPointer(Bytes data) noexcept
{
    return const_cast<unsigned char*>(reinterpret_cast<const unsigned char*>(data.data()));
}

// zlib's memLevel and strategy defaults, which is what .NET's DeflateStream uses too. The
// compressed bytes are not canonical (ADR 0007), so these only affect ratio and speed.
constexpr int MemoryLevel = 8;

[[nodiscard]] Error decompressionFailed(String detail, Int64 bodyOffset)
{
    return Error{ErrorCode::DecompressionFailed, std::move(detail), bodyOffset, "$"};
}

} // namespace

ByteVector deflateRaw(Bytes input, CompressionLevel level)
{
    // mz_stream counts in unsigned int and mz_ulong is 32-bit on Windows; the container caps a
    // body at 2 GiB well before this (BJContainer.EncodeCore), so the casts are exact.
    BINJSON2_ASSERT(input.size() <= std::numeric_limits<unsigned int>::max());
    const int requestedLevel = static_cast<int>(level);
    BINJSON2_ASSERT(requestedLevel == static_cast<int>(CompressionLevel::None) ||
                    requestedLevel == static_cast<int>(CompressionLevel::Fastest) ||
                    requestedLevel == static_cast<int>(CompressionLevel::Optimal) ||
                    requestedLevel == static_cast<int>(CompressionLevel::SmallestSize));

    StreamSession session;
    // -MZ_DEFAULT_WINDOW_BITS is raw Deflate: no zlib header or Adler-32 footer (RFC 1951).
    const int initialised = mz_deflateInit2(&session.stream(), requestedLevel, MZ_DEFLATED,
                                            -MZ_DEFAULT_WINDOW_BITS, MemoryLevel,
                                            MZ_DEFAULT_STRATEGY);
    if (initialised != MZ_OK)
    {
        // The level is a precondition, so the only remaining init failure is allocation.
        throw std::bad_alloc{};
    }
    session.attach(mz_deflateEnd);

    mz_stream& stream = session.stream();
    stream.next_in = inputPointer(input);
    stream.avail_in = static_cast<unsigned int>(input.size());

    // deflateBound is a conservative upper bound for MZ_FINISH, so the first pass normally
    // ends the stream. Growing is a safety net, never a silent truncation.
    ByteVector output(
        static_cast<Size>(mz_deflateBound(&stream, static_cast<mz_ulong>(input.size()))));
    for (;;)
    {
        const Size produced = static_cast<Size>(stream.total_out);
        stream.next_out = output.data() + produced;
        stream.avail_out = static_cast<unsigned int>(output.size() - produced);

        const int result = mz_deflate(&stream, MZ_FINISH);
        if (result == MZ_STREAM_END)
        {
            output.resize(static_cast<Size>(stream.total_out));
            return output;
        }
        if (result == MZ_MEM_ERROR)
        {
            throw std::bad_alloc{};
        }
        if (stream.avail_out != 0)
        {
            // mz_deflateBound was wrong, or miniz rejected a valid configuration. Emitting the
            // bytes so far would produce a truncated stream, which must never reach a file.
            BINJSON2_ASSERT(false);
            throw std::bad_alloc{};
        }
        output.resize(output.size() * 2);
    }
}

Result<ByteVector> inflateRaw(Bytes input, Size decodedLength, Int64 bodyOffset)
{
    // The output buffer is decodedLength + 1, so one extra byte is room for the extra-output
    // probe. The caller has already checked decodedLength against the DecodedBytes limit.
    BINJSON2_ASSERT(decodedLength < std::numeric_limits<unsigned int>::max());
    BINJSON2_ASSERT(input.size() <= std::numeric_limits<unsigned int>::max());

    // System.IO.Compression.DeflateStream returns an empty document for empty input without
    // reading anything; miniz reports a data error, so the empty document is the one case the
    // wrapper answers without calling the decoder.
    if (input.empty())
    {
        if (decodedLength == 0)
        {
            return ByteVector{};
        }
        return std::unexpected(decompressionFailed(
            "Deflate data inflates to 0 bytes, the header declares " +
                std::to_string(decodedLength) + ".",
            bodyOffset));
    }

    ByteVector output(decodedLength + 1);

    StreamSession session;
    const int initialised = mz_inflateInit2(&session.stream(), -MZ_DEFAULT_WINDOW_BITS);
    if (initialised != MZ_OK)
    {
        // Raw Deflate with a fixed window: the only init failure is allocation.
        throw std::bad_alloc{};
    }
    session.attach(mz_inflateEnd);

    mz_stream& stream = session.stream();
    stream.next_in = inputPointer(input);
    stream.avail_in = static_cast<unsigned int>(input.size());
    stream.next_out = output.data();
    stream.avail_out = static_cast<unsigned int>(output.size());

    // One call is enough: decodedLength + 1 bytes hold every accepted document, and a stream
    // that needs a second byte recedes into the extra-output case below. Trailing compressed
    // input after the final block is left in avail_in and ignored, like DeflateStream.
    const int result = mz_inflate(&stream, MZ_FINISH);
    if (result == MZ_MEM_ERROR)
    {
        throw std::bad_alloc{};
    }

    const Size inflated = static_cast<Size>(stream.total_out);
    if (inflated > decodedLength)
    {
        return std::unexpected(decompressionFailed(
            "Deflate data inflates to more than the " + std::to_string(decodedLength) +
                " bytes the header declares.",
            bodyOffset));
    }
    if (result != MZ_STREAM_END)
    {
        // Malformed data, or the input ended before the final block. The C# reference has a
        // bug for one uncovered case: BJContainer.Inflate probes one output byte, so a stream
        // that produced exactly decodedLength bytes without a final block is accepted. The
        // spec (§9.4 step 7) requires DecompressionFailed; stay strict instead of matching the
        // bug. A regression vector is tracked as SPEC-001.
        return std::unexpected(decompressionFailed("Invalid Deflate data.", bodyOffset));
    }
    if (inflated < decodedLength)
    {
        return std::unexpected(decompressionFailed(
            "Deflate data inflates to " + std::to_string(inflated) +
                " bytes, the header declares " + std::to_string(decodedLength) + ".",
            bodyOffset));
    }

    output.resize(decodedLength);
    return output;
}

} // namespace binjson2::detail
