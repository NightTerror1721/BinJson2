#nullable enable

using System;
using System.Buffers.Binary;
using System.Runtime.CompilerServices;

namespace BinJson2
{
    /// <summary>
    /// Incremental xxHash64 (XXH64, Yann Collet's reference algorithm). The container hashes header bytes 0…23
    /// followed by the stored body with seed 0 (spec/FORMAT.md, section 9.1). A mutable struct: keep it in a local
    /// and pass it by <c>ref</c>.
    /// </summary>
    internal struct XxHash64
    {
        private const ulong P1 = 11400714785074694791UL;
        private const ulong P2 = 14029467366897019727UL;
        private const ulong P3 = 1609587929392839161UL;
        private const ulong P4 = 9650029242287828579UL;
        private const ulong P5 = 2870177450012600261UL;

        private ulong _v1, _v2, _v3, _v4;
        private ulong _total;
        // Up to 31 bytes waiting for a full 32-byte stripe, kept in four fields (no array to allocate).
        private ulong _b0, _b1, _b2, _b3;
        private int _pending;
        private readonly ulong _seed;

        public XxHash64(ulong seed)
        {
            _seed = seed;
            _v1 = seed + P1 + P2;
            _v2 = seed + P2;
            _v3 = seed;
            _v4 = seed - P1;
            _total = 0;
            _b0 = _b1 = _b2 = _b3 = 0;
            _pending = 0;
        }

        /// <summary>Hash of <paramref name="data"/> in one call.</summary>
        public static ulong Hash(ReadOnlySpan<byte> data, ulong seed = 0)
        {
            var h = new XxHash64(seed);
            h.Append(data);
            return h.Digest();
        }

        public void Append(ReadOnlySpan<byte> data)
        {
            _total += (ulong)data.Length;
            if (_pending > 0)
            {
                int take = Math.Min(32 - _pending, data.Length);
                Span<byte> buf = stackalloc byte[32];
                SaveBuffer(buf);
                data.Slice(0, take).CopyTo(buf.Slice(_pending));
                _pending += take;
                data = data.Slice(take);
                if (_pending < 32)
                {
                    LoadBuffer(buf);
                    return;
                }
                Stripe(buf);
                _pending = 0;
            }
            while (data.Length >= 32)
            {
                Stripe(data);
                data = data.Slice(32);
            }
            if (data.Length > 0)
            {
                Span<byte> buf = stackalloc byte[32];
                buf.Clear();
                data.CopyTo(buf);
                LoadBuffer(buf);
                _pending = data.Length;
            }
        }

        public readonly ulong Digest()
        {
            ulong h;
            if (_total >= 32)
            {
                h = Rotl(_v1, 1) + Rotl(_v2, 7) + Rotl(_v3, 12) + Rotl(_v4, 18);
                h = Merge(h, _v1);
                h = Merge(h, _v2);
                h = Merge(h, _v3);
                h = Merge(h, _v4);
            }
            else
            {
                h = _seed + P5;
            }
            h += _total;

            Span<byte> buf = stackalloc byte[32];
            BinaryPrimitives.WriteUInt64LittleEndian(buf, _b0);
            BinaryPrimitives.WriteUInt64LittleEndian(buf.Slice(8), _b1);
            BinaryPrimitives.WriteUInt64LittleEndian(buf.Slice(16), _b2);
            BinaryPrimitives.WriteUInt64LittleEndian(buf.Slice(24), _b3);
            ReadOnlySpan<byte> rest = buf.Slice(0, _pending);

            while (rest.Length >= 8)
            {
                ulong k = Round(0, BinaryPrimitives.ReadUInt64LittleEndian(rest));
                h ^= k;
                h = Rotl(h, 27) * P1 + P4;
                rest = rest.Slice(8);
            }
            if (rest.Length >= 4)
            {
                h ^= BinaryPrimitives.ReadUInt32LittleEndian(rest) * P1;
                h = Rotl(h, 23) * P2 + P3;
                rest = rest.Slice(4);
            }
            for (int i = 0; i < rest.Length; i++)
            {
                h ^= rest[i] * P5;
                h = Rotl(h, 11) * P1;
            }

            h ^= h >> 33;
            h *= P2;
            h ^= h >> 29;
            h *= P3;
            h ^= h >> 32;
            return h;
        }

        private void SaveBuffer(Span<byte> buf)
        {
            BinaryPrimitives.WriteUInt64LittleEndian(buf, _b0);
            BinaryPrimitives.WriteUInt64LittleEndian(buf.Slice(8), _b1);
            BinaryPrimitives.WriteUInt64LittleEndian(buf.Slice(16), _b2);
            BinaryPrimitives.WriteUInt64LittleEndian(buf.Slice(24), _b3);
        }

        private void LoadBuffer(ReadOnlySpan<byte> buf)
        {
            _b0 = BinaryPrimitives.ReadUInt64LittleEndian(buf);
            _b1 = BinaryPrimitives.ReadUInt64LittleEndian(buf.Slice(8));
            _b2 = BinaryPrimitives.ReadUInt64LittleEndian(buf.Slice(16));
            _b3 = BinaryPrimitives.ReadUInt64LittleEndian(buf.Slice(24));
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private void Stripe(ReadOnlySpan<byte> s)
        {
            _v1 = Round(_v1, BinaryPrimitives.ReadUInt64LittleEndian(s));
            _v2 = Round(_v2, BinaryPrimitives.ReadUInt64LittleEndian(s.Slice(8)));
            _v3 = Round(_v3, BinaryPrimitives.ReadUInt64LittleEndian(s.Slice(16)));
            _v4 = Round(_v4, BinaryPrimitives.ReadUInt64LittleEndian(s.Slice(24)));
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private static ulong Round(ulong acc, ulong input)
        {
            acc += input * P2;
            acc = Rotl(acc, 31);
            return acc * P1;
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private static ulong Merge(ulong h, ulong v)
        {
            h ^= Round(0, v);
            return h * P1 + P4;
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private static ulong Rotl(ulong x, int r) => (x << r) | (x >> (64 - r));
    }
}
