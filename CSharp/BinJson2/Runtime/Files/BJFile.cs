#nullable enable

using System;
using System.Buffers;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.Threading;
using System.Threading.Tasks;

namespace BinJson2
{
    /// <summary>
    /// Reading and writing BinJson 2 files on disk. Writes are atomic: the new bytes go to <c>x.tmp</c>, are flushed
    /// and verified, and only then replace <c>x</c>, whose previous versions rotate to <c>x.bak1</c> and
    /// <c>x.bak2</c>. If the process or the machine stops at any point, at least one good copy remains among
    /// <c>x</c>, <c>x.bak1</c>, <c>x.bak2</c> and <c>x.tmp</c>, and <see cref="ReadWithFallback"/> finds it.
    /// <para>
    /// The library does not serialize writers: one file must have one writer at a time (the game's save writer).
    /// Asynchronous methods use <c>ConfigureAwait(false)</c> and continue on a pool thread, not Unity's main thread.
    /// </para>
    /// </summary>
    public static class BJFile
    {
        private static IBJFileSystem? s_fileSystem;

        /// <summary>The file system in use; tests replace it with a simulated one (null restores the real one).</summary>
        [AllowNull]
        internal static IBJFileSystem FileSystem
        {
            get => s_fileSystem ??= new BJPhysicalFileSystem();
            set => s_fileSystem = value;
        }

        public static string TempPath(string path) => path + ".tmp";
        public static string Backup1Path(string path) => path + ".bak1";
        public static string Backup2Path(string path) => path + ".bak2";

        // ------------------------------------------------------------------ detection

        /// <summary>What the file looks like from its first bytes. <see cref="FileNotFoundException"/> when it does not exist.</summary>
        public static BJFormatKind Detect(string path)
        {
            CheckPath(path);
            using var stream = FileSystem.OpenRead(path, false);
            Span<byte> head = stackalloc byte[4];
            int n = ReadAtMost(stream, head);
            return BJContainer.Detect(head.Slice(0, n));
        }

        // ------------------------------------------------------------------ reading

        /// <summary>
        /// Opens a BinJson 2 file (see <see cref="BJContainer.Decode"/> for <paramref name="key"/>,
        /// <paramref name="expectedKind"/> and <paramref name="validateValues"/>). The header is checked before the
        /// file is loaded, so a damaged or foreign file never causes a large allocation. Dispose the result.
        /// </summary>
        public static BJDocument Read(string path, in BJReadLimits limits = default, BJIntegrityKey? key = null,
            BJFourCC? expectedKind = null, bool validateValues = true, BJTypeRegistry? types = null)
        {
            CheckPath(path);
            var effective = limits.OrDefault();
            var (array, length) = Load(path, effective, expectedKind);
            return BJContainer.DecodeOwned(array, length, effective, key, expectedKind, validateValues, types);
        }

        /// <summary><see cref="Read"/> with asynchronous I/O. Decoding runs on the thread the read completes on.</summary>
        public static async Task<BJDocument> ReadAsync(string path, BJReadLimits limits = default, BJIntegrityKey? key = null,
            BJFourCC? expectedKind = null, bool validateValues = true, CancellationToken cancellationToken = default, BJTypeRegistry? types = null)
        {
            CheckPath(path);
            var effective = limits.OrDefault();
            var (array, length) = await LoadAsync(path, effective, expectedKind, cancellationToken).ConfigureAwait(false);
            return BJContainer.DecodeOwned(array, length, effective, key, expectedKind, validateValues, types);
        }

        /// <summary>
        /// Tries <c>x</c>, <c>x.bak1</c>, <c>x.bak2</c> and <c>x.tmp</c> in that order and returns the first good one,
        /// with the reason each earlier copy failed. Data errors and I/O errors are recorded, not thrown.
        /// </summary>
        public static BJFileReadResult ReadWithFallback(string path, in BJReadLimits limits = default, BJIntegrityKey? key = null,
            BJFourCC? expectedKind = null, BJTypeRegistry? types = null)
        {
            CheckPath(path);
            var attempts = new BJFileAttempt[4];
            for (int i = 0; i < 4; i++)
            {
                var source = SourceAt(i);
                string candidate = PathOf(path, source);
                if (!FileSystem.Exists(candidate))
                {
                    attempts[i] = new BJFileAttempt(source, candidate, false, null, "File not found.");
                    continue;
                }
                try
                {
                    var document = Read(candidate, limits, key, expectedKind, true, types);
                    attempts[i] = new BJFileAttempt(source, candidate, true, null, null);
                    return new BJFileReadResult(document, source, Trim(attempts, i + 1));
                }
                catch (BJFormatException e)
                {
                    attempts[i] = new BJFileAttempt(source, candidate, true, e.Code, e.Message);
                }
                catch (Exception e) when (IsIoError(e))
                {
                    attempts[i] = new BJFileAttempt(source, candidate, !(e is FileNotFoundException), null, e.Message);
                }
            }
            return new BJFileReadResult(null, BJFileSource.None, attempts);
        }

        /// <summary><see cref="ReadWithFallback"/> with asynchronous I/O.</summary>
        public static async Task<BJFileReadResult> ReadWithFallbackAsync(string path, BJReadLimits limits = default, BJIntegrityKey? key = null,
            BJFourCC? expectedKind = null, CancellationToken cancellationToken = default, BJTypeRegistry? types = null)
        {
            CheckPath(path);
            var attempts = new BJFileAttempt[4];
            for (int i = 0; i < 4; i++)
            {
                var source = SourceAt(i);
                string candidate = PathOf(path, source);
                if (!FileSystem.Exists(candidate))
                {
                    attempts[i] = new BJFileAttempt(source, candidate, false, null, "File not found.");
                    continue;
                }
                try
                {
                    var document = await ReadAsync(candidate, limits, key, expectedKind, true, cancellationToken, types).ConfigureAwait(false);
                    attempts[i] = new BJFileAttempt(source, candidate, true, null, null);
                    return new BJFileReadResult(document, source, Trim(attempts, i + 1));
                }
                catch (BJFormatException e)
                {
                    attempts[i] = new BJFileAttempt(source, candidate, true, e.Code, e.Message);
                }
                catch (Exception e) when (IsIoError(e))
                {
                    attempts[i] = new BJFileAttempt(source, candidate, !(e is FileNotFoundException), null, e.Message);
                }
            }
            return new BJFileReadResult(null, BJFileSource.None, attempts);
        }

        /// <summary>
        /// The root of a file as a tree, whether it is BinJson 2 (without sections; no key) or legacy BinJson v1
        /// (imported with <see cref="BJLegacyV1.Import(ReadOnlySpan{byte}, in BJReadLimits)"/>). Anything else is
        /// <see cref="BJErrorCode.BadMagic"/>.
        /// </summary>
        public static BJValue ReadAny(string path, in BJReadLimits limits = default)
        {
            CheckPath(path);
            var effective = limits.OrDefault();
            byte[]? array = null;
            try
            {
                int length;
                using (var stream = FileSystem.OpenRead(path, false))
                {
                    long size = stream.Length;
                    Span<byte> head = stackalloc byte[BJHeader.Size];
                    int n = ReadAtMost(stream, head);
                    var kind = BJContainer.Detect(head.Slice(0, n));
                    if (kind == BJFormatKind.Container)
                    {
                        BJContainer.CheckHeader(head.Slice(0, n), size, effective, null, out _);
                    }
                    else if (kind == BJFormatKind.LegacyV1)
                    {
                        if (size > effective.MaxDecodedBytes || size > int.MaxValue - 64)
                            throw new BJFormatException(BJErrorCode.LimitExceeded,
                                "Legacy file of " + size + " bytes over the limit of " + effective.MaxDecodedBytes + ".", 0, "$", BJLimitKind.DecodedBytes);
                    }
                    else
                    {
                        throw new BJFormatException(BJErrorCode.BadMagic, "Neither a BinJson 2 nor a legacy BinJson file.", 0, "$");
                    }
                    length = (int)size;
                    array = ArrayPool<byte>.Shared.Rent(Math.Max(length, 1));
                    head.Slice(0, n).CopyTo(array);
                    ReadExactly(stream, array, n, length - n);

                    if (kind == BJFormatKind.LegacyV1)
                        return BJLegacyV1.Import(new ReadOnlySpan<byte>(array, 0, length), effective);
                }
                var owned = array;
                array = null;
                using var document = BJContainer.DecodeOwned(owned, length, effective, null, null, false, null);
                return document.ReadRoot();
            }
            finally
            {
                if (array != null)
                    ArrayPool<byte>.Shared.Return(array);
            }
        }

        // ------------------------------------------------------------------ writing

        /// <summary>
        /// Replaces <paramref name="path"/> with <paramref name="data"/> atomically (usually a file from
        /// <see cref="BJContainer.Encode(BJWriter, in BJEncodeOptions)"/>), keeping the previous versions the policy asks for.
        /// </summary>
        public static void WriteAtomic(string path, ReadOnlySpan<byte> data, in BJBackupPolicy policy = default)
        {
            CheckPath(path);
            var fs = FileSystem;
            string tmp = TempPath(path);
            using (var stream = fs.OpenWrite(tmp, false))
            {
                stream.Write(data);
                if (policy.FlushToDisk)
                    fs.FlushToDisk(stream);
                else
                    stream.Flush();
            }
            if (policy.VerifyAfterWrite)
                VerifyWritten(tmp, data);
            Commit(path, tmp, policy);
        }

        /// <summary><see cref="WriteAtomic"/> with asynchronous I/O. Cancelling before the commit leaves the old file untouched.</summary>
        public static async Task WriteAtomicAsync(string path, ReadOnlyMemory<byte> data, BJBackupPolicy policy = default,
            CancellationToken cancellationToken = default)
        {
            CheckPath(path);
            var fs = FileSystem;
            string tmp = TempPath(path);
            var stream = fs.OpenWrite(tmp, true);
            try
            {
                await stream.WriteAsync(data, cancellationToken).ConfigureAwait(false);
                await stream.FlushAsync(cancellationToken).ConfigureAwait(false);
                if (policy.FlushToDisk)
                    fs.FlushToDisk(stream);
            }
            finally
            {
                await stream.DisposeAsync().ConfigureAwait(false);
            }
            cancellationToken.ThrowIfCancellationRequested();
            if (policy.VerifyAfterWrite)
                VerifyWritten(tmp, data.Span);
            Commit(path, tmp, policy);
        }

        /// <summary>Steps 3 and 4 of the atomic write: rotate the backups and move the temporary file into place.</summary>
        private static void Commit(string path, string tmp, in BJBackupPolicy policy)
        {
            var fs = FileSystem;
            int generations = policy.Generations;
            if (!fs.Exists(path))
            {
                fs.Move(tmp, path);
                return;
            }

            string bak1 = Backup1Path(path);
            if (generations == 2 && fs.Exists(bak1))
            {
                string bak2 = Backup2Path(path);
                fs.Delete(bak2);
                fs.Move(bak1, bak2);
            }
            string? backup = generations > 0 ? bak1 : null;
            try
            {
                fs.Replace(tmp, path, backup);
            }
            catch (Exception e) when (e is PlatformNotSupportedException || e is IOException || e is UnauthorizedAccessException)
            {
                // Some file systems (and some runtimes on Linux) have no File.Replace: the same with two moves. A
                // stop between them leaves the old file as the backup and the new one as x.tmp, both readable.
                ReplaceWithMoves(tmp, path, backup);
            }
        }

        private static void ReplaceWithMoves(string tmp, string path, string? backup)
        {
            var fs = FileSystem;
            if (!fs.Exists(tmp))
            {
                if (fs.Exists(path))
                    return; // Replace failed after it had finished its work.
                throw new FileNotFoundException("The temporary file disappeared before it replaced the original.", tmp);
            }
            if (fs.Exists(path))
            {
                if (backup != null)
                {
                    fs.Delete(backup);
                    fs.Move(path, backup);
                }
                else
                {
                    fs.Delete(path);
                }
            }
            fs.Move(tmp, path);
        }

        private static void VerifyWritten(string tmp, ReadOnlySpan<byte> expected)
        {
            var fs = FileSystem;
            var buffer = ArrayPool<byte>.Shared.Rent(64 * 1024);
            bool same;
            try
            {
                using var stream = fs.OpenRead(tmp, false);
                same = stream.Length == expected.Length;
                int pos = 0;
                while (same && pos < expected.Length)
                {
                    int n = stream.Read(buffer, 0, Math.Min(buffer.Length, expected.Length - pos));
                    if (n <= 0 || !new ReadOnlySpan<byte>(buffer, 0, n).SequenceEqual(expected.Slice(pos, n)))
                        same = false;
                    pos += n;
                }
            }
            finally
            {
                ArrayPool<byte>.Shared.Return(buffer);
            }
            if (!same)
            {
                fs.Delete(tmp);
                throw new IOException("The written file does not read back the same; the original was left untouched: " + tmp);
            }
        }

        // ------------------------------------------------------------------ loading

        private static (byte[] Array, int Length) Load(string path, in BJReadLimits limits, BJFourCC? expectedKind)
        {
            using var stream = FileSystem.OpenRead(path, false);
            long size = stream.Length;
            Span<byte> head = stackalloc byte[BJHeader.Size];
            int n = ReadAtMost(stream, head);
            BJContainer.CheckHeader(head.Slice(0, n), size, limits, expectedKind, out _);
            int length = (int)size;
            var array = ArrayPool<byte>.Shared.Rent(length);
            try
            {
                head.Slice(0, n).CopyTo(array);
                ReadExactly(stream, array, n, length - n);
                return (array, length);
            }
            catch
            {
                ArrayPool<byte>.Shared.Return(array);
                throw;
            }
        }

        private static async Task<(byte[] Array, int Length)> LoadAsync(string path, BJReadLimits limits, BJFourCC? expectedKind,
            CancellationToken cancellationToken)
        {
            var stream = FileSystem.OpenRead(path, true);
            byte[]? array = null;
            try
            {
                long size = stream.Length;
                var head = new byte[BJHeader.Size];
                int n = await ReadAtMostAsync(stream, head, cancellationToken).ConfigureAwait(false);
                BJContainer.CheckHeader(new ReadOnlySpan<byte>(head, 0, n), size, limits, expectedKind, out _);
                int length = (int)size;
                array = ArrayPool<byte>.Shared.Rent(length);
                Buffer.BlockCopy(head, 0, array, 0, n);
                int pos = n;
                while (pos < length)
                {
                    int read = await stream.ReadAsync(array.AsMemory(pos, length - pos), cancellationToken).ConfigureAwait(false);
                    if (read <= 0)
                        throw new EndOfStreamException("The file got shorter while it was being read: " + path);
                    pos += read;
                }
                var result = (array, length);
                array = null;
                return result;
            }
            finally
            {
                if (array != null)
                    ArrayPool<byte>.Shared.Return(array);
                await stream.DisposeAsync().ConfigureAwait(false);
            }
        }

        /// <summary>Reads until <paramref name="destination"/> is full or the stream ends (Stream.Read may return fewer bytes).</summary>
        private static int ReadAtMost(Stream stream, Span<byte> destination)
        {
            int total = 0;
            while (total < destination.Length)
            {
                int n = stream.Read(destination.Slice(total));
                if (n <= 0)
                    break;
                total += n;
            }
            return total;
        }

        private static async Task<int> ReadAtMostAsync(Stream stream, byte[] destination, CancellationToken cancellationToken)
        {
            int total = 0;
            while (total < destination.Length)
            {
                int n = await stream.ReadAsync(destination.AsMemory(total), cancellationToken).ConfigureAwait(false);
                if (n <= 0)
                    break;
                total += n;
            }
            return total;
        }

        private static void ReadExactly(Stream stream, byte[] array, int offset, int count)
        {
            while (count > 0)
            {
                int n = stream.Read(array, offset, count);
                if (n <= 0)
                    throw new EndOfStreamException("The file got shorter while it was being read.");
                offset += n;
                count -= n;
            }
        }

        // ------------------------------------------------------------------ helpers

        private static BJFileSource SourceAt(int i) => i switch
        {
            0 => BJFileSource.Main,
            1 => BJFileSource.Backup1,
            2 => BJFileSource.Backup2,
            _ => BJFileSource.Temp,
        };

        private static string PathOf(string path, BJFileSource source) => source switch
        {
            BJFileSource.Main => path,
            BJFileSource.Backup1 => Backup1Path(path),
            BJFileSource.Backup2 => Backup2Path(path),
            _ => TempPath(path),
        };

        private static BJFileAttempt[] Trim(BJFileAttempt[] attempts, int count)
        {
            if (count == attempts.Length)
                return attempts;
            var result = new BJFileAttempt[count];
            Array.Copy(attempts, result, count);
            return result;
        }

        private static bool IsIoError(Exception e) => e is IOException || e is UnauthorizedAccessException;

        private static void CheckPath(string path)
        {
            if (string.IsNullOrEmpty(path))
                throw new ArgumentException("A file path is required.", nameof(path));
        }
    }
}
