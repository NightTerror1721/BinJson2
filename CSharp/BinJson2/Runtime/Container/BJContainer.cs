#nullable enable

using System;
using System.Buffers;
using System.IO;
using System.IO.Compression;

namespace BinJson2
{
    /// <summary>
    /// Writes and opens BinJson 2 files: the 32-byte header, optional HMAC, optional Deflate and optional sections
    /// around the body (spec/FORMAT.md, section 9). Opening checks everything in the order of section 9.4 before any
    /// value is read, and by default validates every value too, so a returned <see cref="BJDocument"/> is known good.
    /// </summary>
    public static class BJContainer
    {
        // ------------------------------------------------------------------ detection

        /// <summary>What <paramref name="data"/> looks like from its first bytes.</summary>
        public static BJFormatKind Detect(ReadOnlySpan<byte> data)
        {
            if (BJHeader.HasMagic(data))
                return BJFormatKind.Container;
            if (BJLegacyV1.IsLegacy(data))
                return BJFormatKind.LegacyV1;
            return BJFormatKind.Unknown;
        }

        // ------------------------------------------------------------------ encoding

        /// <summary>A file whose body is the complete value in <paramref name="body"/>.</summary>
        public static byte[] Encode(BJWriter body, in BJEncodeOptions options)
        {
            if (body is null) BJThrow.ArgumentNull(nameof(body));
            if (!body!.IsComplete)
                BJThrow.InvalidOperation("The writer does not hold a complete value.");
            return EncodeCore(default, body.WrittenSpan, BJHeaderFlags.None, options);
        }

        /// <summary>A file whose body is <paramref name="value"/>.</summary>
        public static byte[] Encode(in BJValue value, in BJEncodeOptions options, BJWriterOptions? writerOptions = null)
        {
            using var w = new BJWriter(writerOptions);
            w.WriteValue(value);
            return EncodeCore(default, w.WrittenSpan, BJHeaderFlags.None, options);
        }

        /// <summary>A file whose body is the bare value in <paramref name="body"/> (not checked here; readers validate it).</summary>
        public static byte[] EncodeRaw(ReadOnlySpan<byte> body, in BJEncodeOptions options)
        {
            if (body.IsEmpty)
                throw new ArgumentException("A body holds one value; it cannot be empty.", nameof(body));
            return EncodeCore(default, body, BJHeaderFlags.None, options);
        }

        /// <summary>A file with the sections of <paramref name="sections"/>.</summary>
        public static byte[] Encode(BJSectionsWriter sections, in BJEncodeOptions options)
        {
            if (sections is null) BJThrow.ArgumentNull(nameof(sections));
            Span<byte> prefix = stackalloc byte[BJVarint.MaxBytes];
            int n = sections!.CountPrefix(prefix);
            return EncodeCore(prefix.Slice(0, n), sections.Entries, BJHeaderFlags.Sections, options);
        }

        /// <summary>The decoded body is <paramref name="prefix"/> followed by <paramref name="body"/>.</summary>
        private static byte[] EncodeCore(ReadOnlySpan<byte> prefix, ReadOnlySpan<byte> body, BJHeaderFlags flags, in BJEncodeOptions options)
        {
            BJVersion.EnsurePlatform();
            long decodedLong = (long)prefix.Length + body.Length;
            if (decodedLong > int.MaxValue - 64)
                throw new ArgumentException("Bodies over 2 GB are not supported.");
            int decoded = (int)decodedLong;

            var key = options.Key;
            if (key != null && key.SkipsVerification)
                throw new ArgumentException("BJIntegrityKey.Unverified only reads; writing needs a real key.", nameof(options));
            if (key != null)
                flags |= BJHeaderFlags.Hmac;

            BJBuffer? compressed = null;
            try
            {
                bool tryDeflate = options.Compression == BJCompression.Deflate ||
                                  (options.Compression == BJCompression.Auto && decoded > BJEncodeOptions.AutoMinBytes);
                if (tryDeflate)
                {
                    compressed = new BJBuffer(ArrayPool<byte>.Shared, Math.Max(256, decoded / 3));
                    using (var deflate = new DeflateStream(new BJBufferStream(compressed), options.Level, leaveOpen: false))
                    {
                        if (!prefix.IsEmpty)
                            deflate.Write(prefix);
                        if (!body.IsEmpty)
                            deflate.Write(body);
                    }
                    if (options.Compression == BJCompression.Auto && compressed.Length > decoded - decoded / 10)
                    {
                        compressed.Release();
                        compressed = null;
                    }
                    else
                    {
                        flags |= BJHeaderFlags.Deflate;
                    }
                }

                int stored = compressed?.Length ?? decoded;
                var header = new BJHeader(BJVersion.Container, flags, options.Kind, options.ContentVersion, (uint)stored, (uint)decoded, 0);
                int bodyOffset = header.BodyOffset;
                var file = new byte[bodyOffset + stored];
                var span = file.AsSpan();
                header.WriteWithoutHash(span);

                var storedSpan = span.Slice(bodyOffset, stored);
                if (compressed != null)
                {
                    compressed.WrittenSpan.CopyTo(storedSpan);
                }
                else
                {
                    prefix.CopyTo(storedSpan);
                    body.CopyTo(storedSpan.Slice(prefix.Length));
                }

                var hash = new XxHash64(0);
                hash.Append(span.Slice(0, 24));
                hash.Append(storedSpan);
                System.Buffers.Binary.BinaryPrimitives.WriteUInt64LittleEndian(span.Slice(24), hash.Digest());

                if (key != null)
                    BJHmac.Compute(key, file, bodyOffset, stored, span.Slice(BJHeader.Size, BJHmac.Size));
                return file;
            }
            finally
            {
                compressed?.Release();
            }
        }

        // ------------------------------------------------------------------ decoding

        /// <summary>
        /// Opens a file held in memory. The bytes are copied, so <paramref name="file"/> may change afterwards.
        /// With <paramref name="key"/>, the file MUST carry a valid HMAC made with it (a file without one is rejected
        /// with <see cref="BJErrorCode.HmacKeyRequired"/>, so nobody can strip the MAC off a save). With
        /// <paramref name="expectedKind"/>, a file of another kind is <see cref="BJErrorCode.KindMismatch"/>.
        /// <paramref name="validateValues"/> (the default) reads every value once, so later reads cannot fail.
        /// With <paramref name="types"/>, the readers of the document know those registered types (and check their sizes).
        /// Dispose the result.
        /// </summary>
        public static BJDocument Decode(ReadOnlySpan<byte> file, in BJReadLimits limits = default, BJIntegrityKey? key = null,
            BJFourCC? expectedKind = null, bool validateValues = true, BJTypeRegistry? types = null)
        {
            var effective = limits.OrDefault();
            // Header and length checks before copying, so a huge or foreign buffer costs nothing; the hash and the MAC
            // are checked on the copy.
            CheckHeader(file, effective, expectedKind, out _);
            var array = ArrayPool<byte>.Shared.Rent(Math.Max(file.Length, 1));
            file.CopyTo(array);
            return DecodeOwned(array, file.Length, effective, key, expectedKind, validateValues, types);
        }

        /// <summary><see cref="Decode"/> without exceptions for bad data (wrong arguments still throw).</summary>
        public static bool TryDecode(ReadOnlySpan<byte> file, in BJReadLimits limits, BJIntegrityKey? key, BJFourCC? expectedKind,
            out BJDocument? document, out BJFormatException? error, bool validateValues = true, BJTypeRegistry? types = null)
        {
            try
            {
                document = Decode(file, limits, key, expectedKind, validateValues, types);
                error = null;
                return true;
            }
            catch (BJFormatException e)
            {
                document = null;
                error = e;
                return false;
            }
        }

        /// <summary>
        /// Checks steps 1 to 6 of the verification order (header, kind, lengths, hash, MAC) without decompressing
        /// or reading values. Throws <see cref="BJFormatException"/>.
        /// </summary>
        public static BJHeader Verify(ReadOnlySpan<byte> file, in BJReadLimits limits = default, BJIntegrityKey? key = null,
            BJFourCC? expectedKind = null)
        {
            CheckEnvelope(file, null, limits.OrDefault(), key, expectedKind, out var header);
            return header;
        }

        /// <summary>
        /// Opens a file already in a pooled array, which the document takes over (and returns to the pool on failure).
        /// </summary>
        internal static BJDocument DecodeOwned(byte[] array, int length, in BJReadLimits limits, BJIntegrityKey? key,
            BJFourCC? expectedKind, bool validateValues, BJTypeRegistry? types)
        {
            byte[]? fileArray = array;
            byte[]? decodedArray = null;
            BJDocument? document = null;
            try
            {
                var file = new ReadOnlySpan<byte>(array, 0, length);
                CheckEnvelope(file, array, limits, key, expectedKind, out var header);

                int bodyOffset = header.BodyOffset;
                int stored = (int)header.StoredLength;
                int decoded = (int)header.DecodedLength;
                if (header.IsCompressed)
                {
                    decodedArray = ArrayPool<byte>.Shared.Rent(Math.Max(decoded, 1));
                    Inflate(array, bodyOffset, stored, decodedArray, decoded);
                    ArrayPool<byte>.Shared.Return(array);
                    fileArray = null;
                    document = new BJDocument(header, decodedArray, 0, decoded, limits, types);
                    decodedArray = null;
                }
                else
                {
                    document = new BJDocument(header, array, bodyOffset, stored, limits, types);
                    fileArray = null;
                }

                document.IndexSections();
                if (validateValues)
                    document.ValidateValues();
                var result = document;
                document = null;
                return result;
            }
            finally
            {
                document?.Dispose();
                if (decodedArray != null)
                    ArrayPool<byte>.Shared.Return(decodedArray);
                if (fileArray != null)
                    ArrayPool<byte>.Shared.Return(fileArray);
            }
        }

        /// <summary>Steps 1 to 6 of spec/FORMAT.md, section 9.4.</summary>
        /// <param name="array">The array <paramref name="file"/> starts at offset 0 of, when there is one (the MAC needs an array).</param>
        internal static void CheckEnvelope(ReadOnlySpan<byte> file, byte[]? array, in BJReadLimits limits, BJIntegrityKey? key,
            BJFourCC? expectedKind, out BJHeader header)
        {
            CheckHeader(file, file.Length, limits, expectedKind, out header);
            CheckIntegrity(file, array, header, key);
        }

        internal static void CheckHeader(ReadOnlySpan<byte> file, in BJReadLimits limits, BJFourCC? expectedKind, out BJHeader header) =>
            CheckHeader(file, file.Length, limits, expectedKind, out header);

        /// <summary>
        /// Steps 1 to 4: header, kind, lengths. <paramref name="head"/> is the start of a file of
        /// <paramref name="fileLength"/> bytes (at least its first 32 bytes, or all of it when shorter).
        /// </summary>
        internal static void CheckHeader(ReadOnlySpan<byte> head, long fileLength, in BJReadLimits limits, BJFourCC? expectedKind,
            out BJHeader header)
        {
            var file = head;
            if (!BJHeader.TryRead(file, out header, out var error))
            {
                string detail = error switch
                {
                    BJErrorCode.Truncated => "File of " + fileLength + " bytes, shorter than the 32-byte header.",
                    BJErrorCode.BadMagic => "Not a BinJson 2 file (no \"BJ2\\0\" magic).",
                    BJErrorCode.UnsupportedContainerVersion => "Container version " + file[4] + "; this library reads version " + BJVersion.Container + ".",
                    BJErrorCode.UnknownFlags => "Unknown header flags 0x" + file[5].ToString("X2") + ".",
                    _ => "Reserved header bytes are not zero.",
                };
                long at = error switch
                {
                    BJErrorCode.UnsupportedContainerVersion => 4,
                    BJErrorCode.UnknownFlags => 5,
                    BJErrorCode.ReservedNotZero => 6,
                    BJErrorCode.Truncated => fileLength,
                    _ => 0,
                };
                throw new BJFormatException(error, detail, at, "$");
            }

            if (expectedKind.HasValue && header.Kind != expectedKind.Value)
                throw new BJFormatException(BJErrorCode.KindMismatch, "File of kind " + header.Kind + ", expected " + expectedKind.Value + ".", 8, "$");

            if (fileLength != header.FileLength)
                throw new BJFormatException(BJErrorCode.LengthMismatch,
                    "Header declares " + header.FileLength + " bytes, the file has " + fileLength + ".", 16, "$");
            if (!header.IsCompressed && header.StoredLength != header.DecodedLength)
                throw new BJFormatException(BJErrorCode.LengthMismatch,
                    "Uncompressed body with stored length " + header.StoredLength + " and decoded length " + header.DecodedLength + ".", 20, "$");
            if (header.DecodedLength > limits.MaxDecodedBytes || header.StoredLength > limits.MaxDecodedBytes ||
                header.DecodedLength > int.MaxValue - 64)
                throw new BJFormatException(BJErrorCode.LimitExceeded,
                    "Body of " + Math.Max(header.DecodedLength, header.StoredLength) + " bytes over the limit of " + limits.MaxDecodedBytes + ".",
                    20, "$", BJLimitKind.DecodedBytes);
        }

        /// <summary>Steps 5 and 6: xxHash64 and HMAC.</summary>
        internal static void CheckIntegrity(ReadOnlySpan<byte> file, byte[]? array, in BJHeader header, BJIntegrityKey? key)
        {
            var stored = file.Slice(header.BodyOffset);
            var hash = new XxHash64(0);
            hash.Append(file.Slice(0, 24));
            hash.Append(stored);
            if (hash.Digest() != header.Hash)
                throw new BJFormatException(BJErrorCode.HashMismatch, "The xxHash64 does not match: the file is damaged.", 24, "$");

            // A lost key: the hash above is all that can be checked (BJIntegrityKey.Unverified)
            if (key != null && key.SkipsVerification)
                return;

            if (header.HasMac)
            {
                if (key is null)
                    throw new BJFormatException(BJErrorCode.HmacKeyRequired, "The file is signed; a key is needed to open it.", 32, "$");
                Span<byte> mac = stackalloc byte[BJHmac.Size];
                if (array != null)
                {
                    BJHmac.Compute(key, array, header.BodyOffset, stored.Length, mac);
                }
                else
                {
                    var copy = ArrayPool<byte>.Shared.Rent(file.Length);
                    try
                    {
                        file.CopyTo(copy);
                        BJHmac.Compute(key, copy, header.BodyOffset, stored.Length, mac);
                    }
                    finally
                    {
                        ArrayPool<byte>.Shared.Return(copy);
                    }
                }
                if (!BJHmac.FixedTimeEquals(mac, file.Slice(BJHeader.Size, BJHmac.Size)))
                    throw new BJFormatException(BJErrorCode.HmacMismatch, "The HMAC does not match: the file was changed or the key is wrong.", 32, "$");
            }
            else if (key != null)
            {
                throw new BJFormatException(BJErrorCode.HmacKeyRequired, "The file is not signed, and a signed file was required.", 5, "$");
            }
        }

        /// <summary>Raw Deflate of exactly <paramref name="decoded"/> bytes, or <see cref="BJErrorCode.DecompressionFailed"/>.</summary>
        private static void Inflate(byte[] source, int offset, int count, byte[] destination, int decoded)
        {
            // DeflateStream returns an empty document for empty input without reading anything. The C++ port
            // reproduces that one case; keep it, and skip the final-block scan because there is no stream at all.
            if (count == 0 && decoded == 0)
                return;

            int total = 0;
            bool extra;
            try
            {
                using var input = new MemoryStream(source, offset, count, writable: false);
                using var deflate = new DeflateStream(input, CompressionMode.Decompress);
                while (total < decoded)
                {
                    int n = deflate.Read(destination, total, decoded - total);
                    if (n <= 0)
                        break;
                    total += n;
                }
                Span<byte> probe = stackalloc byte[1];
                extra = total == decoded && deflate.Read(probe) > 0;
            }
            catch (Exception e) when (!(e is OutOfMemoryException))
            {
                throw new BJFormatException(BJErrorCode.DecompressionFailed, "Invalid Deflate data: " + e.Message, offset, "$");
            }
            if (total < decoded)
                throw new BJFormatException(BJErrorCode.DecompressionFailed,
                    "Deflate data inflates to " + total + " bytes, the header declares " + decoded + ".", offset, "$");
            if (extra)
                throw new BJFormatException(BJErrorCode.DecompressionFailed,
                    "Deflate data inflates to more than the " + decoded + " bytes the header declares.", offset, "$");

            // DeflateStream returns 0 both after a final block and when the input runs out mid-stream, so a body
            // that happens to produce exactly the declared bytes can hide a missing BFINAL=1 block (SPEC-001).
            // Section 9.4 step 7 requires rejecting it; the scan only looks for that final block and ignores
            // trailing bytes after it.
            var scan = BJDeflateValidator.Scan(new ReadOnlySpan<byte>(source, offset, count));
            if (scan == BJDeflateScanResult.Complete)
                return;
            throw new BJFormatException(BJErrorCode.DecompressionFailed,
                scan == BJDeflateScanResult.MissingFinalBlock
                    ? "Deflate data ends before a final block."
                    : "Invalid Deflate data.",
                offset, "$");
        }
    }
}
