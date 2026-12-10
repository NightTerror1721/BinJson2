#nullable enable

using System;
using System.Runtime.CompilerServices;
using System.Security.Cryptography;

namespace BinJson2
{
    /// <summary>HMAC-SHA256 of the container (header bytes 0…31 followed by the stored body) and a constant-time compare.</summary>
    internal static class BJHmac
    {
        public const int Size = 32;

        /// <summary>
        /// MAC of <paramref name="file"/>[0…32) followed by <paramref name="file"/>[bodyOffset…bodyOffset+storedLength).
        /// HMACSHA256 is constructed directly (no CryptoConfig lookup by name, which IL2CPP stripping could break).
        /// </summary>
        public static void Compute(BJIntegrityKey key, byte[] file, int bodyOffset, int storedLength, Span<byte> mac)
        {
            using var h = new HMACSHA256(key.KeyBytes);
            h.TransformBlock(file, 0, BJHeader.Size, null, 0);
            h.TransformFinalBlock(file, bodyOffset, storedLength);
            var hash = h.Hash;
            if (hash is null || hash.Length != Size)
                BJThrow.InvalidOperation("HMAC-SHA256 produced " + (hash?.Length ?? 0) + " bytes.");
            hash.AsSpan().CopyTo(mac);
        }

        /// <summary>True when both spans hold the same bytes; the time taken does not depend on where they differ.</summary>
        [MethodImpl(MethodImplOptions.NoInlining | MethodImplOptions.NoOptimization)]
        public static bool FixedTimeEquals(ReadOnlySpan<byte> a, ReadOnlySpan<byte> b)
        {
            if (a.Length != b.Length)
                return false;
            int diff = 0;
            for (int i = 0; i < a.Length; i++)
                diff |= a[i] ^ b[i];
            return diff == 0;
        }
    }
}
