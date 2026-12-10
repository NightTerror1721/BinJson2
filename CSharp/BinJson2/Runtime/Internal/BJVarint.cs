#nullable enable

using System;
using System.Runtime.CompilerServices;

namespace BinJson2
{
    /// <summary>LEB128 varints and zigzag (spec/FORMAT.md, section 2).</summary>
    internal static class BJVarint
    {
        public const int MaxBytes = 10;

        public const int Ok = 0;
        public const int Truncated = 1;
        public const int Overflow = 2;

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public static ulong ZigZag(long value) => (ulong)((value << 1) ^ (value >> 63));

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public static long UnZigZag(ulong value) => (long)(value >> 1) ^ -(long)(value & 1);

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public static int Size(ulong value)
        {
            int n = 1;
            while (value >= 0x80)
            {
                value >>= 7;
                n++;
            }
            return n;
        }

        /// <summary>Writes the shortest form and returns its length. <paramref name="dest"/> needs room for 10 bytes.</summary>
        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public static int Write(Span<byte> dest, ulong value)
        {
            int i = 0;
            while (value >= 0x80)
            {
                dest[i++] = (byte)(value | 0x80);
                value >>= 7;
            }
            dest[i++] = (byte)value;
            return i;
        }

        /// <summary>Reads a varint at <paramref name="pos"/>. Returns <see cref="Ok"/>, <see cref="Truncated"/> or <see cref="Overflow"/>.</summary>
        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public static int TryRead(ReadOnlySpan<byte> data, ref int pos, out ulong value)
        {
            if ((uint)pos < (uint)data.Length)
            {
                byte b = data[pos];
                if (b < 0x80)
                {
                    pos++;
                    value = b;
                    return Ok;
                }
            }
            return TryReadSlow(data, ref pos, out value);
        }

        private static int TryReadSlow(ReadOnlySpan<byte> data, ref int pos, out ulong value)
        {
            ulong result = 0;
            int p = pos;
            for (int i = 0; i < MaxBytes; i++)
            {
                if (p >= data.Length)
                {
                    value = 0;
                    return Truncated;
                }
                byte b = data[p++];
                if (i == MaxBytes - 1 && b > 1)
                {
                    value = 0;
                    return Overflow;
                }
                result |= (ulong)(b & 0x7F) << (7 * i);
                if (b < 0x80)
                {
                    pos = p;
                    value = result;
                    return Ok;
                }
            }
            value = 0;
            return Overflow;
        }
    }
}
