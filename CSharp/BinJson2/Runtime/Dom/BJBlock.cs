#nullable enable

using System;
using System.Runtime.InteropServices;

namespace BinJson2
{
    /// <summary>
    /// Many records of one registered struct (tag 0F). Immutable. <see cref="Type"/> is the registered type when the
    /// reader knew it (the record size was checked); otherwise the block is opaque and is written back unchanged.
    /// Equality compares the type id, record size, count and bytes.
    /// </summary>
    public sealed class BJBlock : IEquatable<BJBlock>
    {
        private readonly byte[] _data;

        private BJBlock(int typeId, int recordSize, int count, byte[] data, BJStructType? type)
        {
            TypeId = typeId;
            RecordSize = recordSize;
            Count = count;
            _data = data;
            Type = type;
        }

        public int TypeId { get; }
        public int RecordSize { get; }
        public int Count { get; }

        /// <summary>The registered type, or null when the block is opaque.</summary>
        public BJStructType? Type { get; }

        /// <summary>All records, one after another.</summary>
        public ReadOnlySpan<byte> Data => _data;

        public static BJBlock Create<T>(BJStructType<T> type, ReadOnlySpan<T> records) where T : unmanaged
        {
            if (type is null) throw new ArgumentNullException(nameof(type));
            return new BJBlock(type.Id, type.Size, records.Length, MemoryMarshal.AsBytes(records).ToArray(), type);
        }

        /// <summary>A block from its bytes (copied): <paramref name="count"/> records of <paramref name="recordSize"/> bytes.</summary>
        public static BJBlock FromRaw(int typeId, int recordSize, int count, ReadOnlySpan<byte> data, BJStructType? type = null)
        {
            BJStruct.CheckId(typeId);
            if (recordSize < 0) throw new ArgumentOutOfRangeException(nameof(recordSize));
            if (count < 0) throw new ArgumentOutOfRangeException(nameof(count));
            if ((long)recordSize * count != data.Length)
                throw new ArgumentException(count + " records of " + recordSize + " bytes are not " + data.Length + " bytes.", nameof(data));
            if (type != null && (type.Id != typeId || type.Size != recordSize))
                throw new ArgumentException("The block does not match " + type + " (" + type.Size + " bytes).", nameof(type));
            return new BJBlock(typeId, recordSize, count, data.ToArray(), type);
        }

        internal static BJBlock Wrap(int typeId, int recordSize, int count, byte[] data, BJStructType? type) =>
            new BJBlock(typeId, recordSize, count, data, type);

        /// <summary>The bytes of record <paramref name="index"/>.</summary>
        public ReadOnlySpan<byte> GetRecord(int index)
        {
            if ((uint)index >= (uint)Count)
                throw new ArgumentOutOfRangeException(nameof(index));
            return new ReadOnlySpan<byte>(_data, index * RecordSize, RecordSize);
        }

        /// <summary>Field <paramref name="field"/> of record <paramref name="index"/> (the type must be known).</summary>
        public BJValue this[int index, string field] => KnownType().Layout.GetField(GetRecord(index), field);

        /// <summary>Record <paramref name="index"/> as <typeparamref name="T"/>; the block must have been read with that type registered.</summary>
        public T Get<T>(int index) where T : unmanaged => Typed<T>().Read(GetRecord(index));

        /// <summary>A copy of the records; the block must have been read with <typeparamref name="T"/> registered.</summary>
        public T[] ToArray<T>() where T : unmanaged
        {
            Typed<T>();
            var result = new T[Count];
            _data.AsSpan().CopyTo(MemoryMarshal.AsBytes(result.AsSpan()));
            return result;
        }

        /// <summary>A copy of the records as <typeparamref name="T"/>, registered in <paramref name="types"/> with this id and size.</summary>
        public T[] ToArray<T>(BJTypeRegistry types) where T : unmanaged
        {
            if (types is null) throw new ArgumentNullException(nameof(types));
            var type = types.GetStruct<T>();
            if (type.Id != TypeId)
                throw new BJFormatException(BJErrorCode.CustomTypeMismatch, "Block of " + TypeId + " is not " + type + ".");
            if (type.Size != RecordSize)
                throw new BJFormatException(BJErrorCode.StructSizeMismatch, "Block of " + TypeId + " has records of " + RecordSize + " bytes, " + type + " " + type.Size + ".");
            var result = new T[Count];
            _data.AsSpan().CopyTo(MemoryMarshal.AsBytes(result.AsSpan()));
            return result;
        }

        /// <summary>Copies the records into <paramref name="destination"/> and returns how many (it must have room for <see cref="Count"/>).</summary>
        public int CopyTo<T>(Span<T> destination) where T : unmanaged
        {
            Typed<T>();
            if (destination.Length < Count)
                throw new ArgumentException("The destination has room for " + destination.Length + " records, the block has " + Count + ".", nameof(destination));
            _data.AsSpan().CopyTo(MemoryMarshal.AsBytes(destination));
            return Count;
        }

        /// <summary>The records as an array of objects (the type must be known).</summary>
        public BJArray ToObjects()
        {
            var layout = KnownType().Layout;
            var array = new BJArray(Count);
            for (int i = 0; i < Count; i++)
                array.Add(layout.ToObject(GetRecord(i)));
            return array;
        }

        public bool Equals(BJBlock? other) =>
            ReferenceEquals(this, other) ||
            (other != null && other.TypeId == TypeId && other.RecordSize == RecordSize && other.Count == Count && other._data.AsSpan().SequenceEqual(_data));

        public override bool Equals(object? obj) => obj is BJBlock other && Equals(other);

        public override int GetHashCode() => BJCustomHash.Of(TypeId, _data) * 31 + Count;

        public override string ToString() => BJJson.Serialize(BJValue.FromBlock(this));

        private BJStructType KnownType() =>
            Type ?? throw new BJFormatException(BJErrorCode.UnknownType, "Block of " + TypeId + " was read without its type registered.");

        private BJStructType<T> Typed<T>() where T : unmanaged
        {
            if (Type is BJStructType<T> typed)
                return typed;
            throw Type is null
                ? new BJFormatException(BJErrorCode.UnknownType, "Block of " + TypeId + " was read without its type registered; use ToArray<T>(registry).")
                : new BJFormatException(BJErrorCode.CustomTypeMismatch, "Block of " + Type + ", not of " + typeof(T).Name + ".");
        }
    }
}
