#nullable enable

using System;
using System.Buffers;
using System.Runtime.CompilerServices;

namespace BinJson2
{
    /// <summary>Growable byte buffer rented from an <see cref="ArrayPool{T}"/>. <see cref="Release"/> returns it.</summary>
    internal sealed class BJBuffer
    {
        private readonly ArrayPool<byte> _pool;
        private byte[]? _array;
        private int _length;

        public BJBuffer(ArrayPool<byte> pool, int initialCapacity)
        {
            _pool = pool;
            _array = pool.Rent(Math.Max(initialCapacity, 64));
        }

        public int Length => _length;
        public bool IsReleased => _array is null;

        public byte[] Array => _array ?? throw new ObjectDisposedException(nameof(BJWriter));
        public ReadOnlySpan<byte> WrittenSpan => new(Array, 0, _length);

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public void WriteByte(byte value)
        {
            var array = Array;
            if (_length == array.Length)
                array = Grow(1);
            array[_length++] = value;
        }

        /// <summary>A span of at least <paramref name="size"/> free bytes; call <see cref="Advance"/> with what was used.</summary>
        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public Span<byte> GetSpan(int size)
        {
            var array = Array;
            if (array.Length - _length < size)
                array = Grow(size);
            return new Span<byte>(array, _length, array.Length - _length);
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public void Advance(int count) => _length += count;

        /// <summary>Removes <paramref name="count"/> bytes at <paramref name="start"/>, moving the rest back.</summary>
        public void Remove(int start, int count)
        {
            if (count <= 0)
                return;
            var array = Array;
            Buffer.BlockCopy(array, start + count, array, start, _length - start - count);
            _length -= count;
        }

        public void Reset() => _length = 0;

        public void Release()
        {
            var array = _array;
            if (array is null)
                return;
            _array = null;
            _length = 0;
            _pool.Return(array);
        }

        private byte[] Grow(int extra)
        {
            var old = Array;
            long wanted = Math.Max((long)old.Length * 2, (long)_length + extra);
            if (wanted > int.MaxValue - 64)
                wanted = (long)_length + extra <= int.MaxValue - 64 ? int.MaxValue - 64 : throw new OutOfMemoryException("BinJson2 buffer over 2 GB.");
            var array = _pool.Rent((int)wanted);
            Buffer.BlockCopy(old, 0, array, 0, _length);
            _array = array;
            _pool.Return(old);
            return array;
        }
    }
}
