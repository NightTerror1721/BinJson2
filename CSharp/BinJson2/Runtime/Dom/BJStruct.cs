#nullable enable

using System;

namespace BinJson2
{
    /// <summary>
    /// One record of a registered struct (tag 10). Immutable. <see cref="Type"/> is the registered type when the reader
    /// knew it (its size was checked); otherwise the bytes are opaque and are written back unchanged.
    /// Equality compares the type id and the bytes.
    /// </summary>
    public sealed class BJStruct : IEquatable<BJStruct>
    {
        private readonly byte[] _data;

        private BJStruct(int typeId, byte[] data, BJStructType? type)
        {
            TypeId = typeId;
            _data = data;
            Type = type;
        }

        public int TypeId { get; }

        /// <summary>The registered type, or null when the struct is opaque.</summary>
        public BJStructType? Type { get; }

        public int Size => _data.Length;

        public ReadOnlySpan<byte> Data => _data;

        public static BJStruct Create<T>(BJStructType<T> type, in T value) where T : unmanaged
        {
            if (type is null) throw new ArgumentNullException(nameof(type));
            var data = new byte[type.Size];
            type.Write(data, value);
            return new BJStruct(type.Id, data, type);
        }

        /// <summary>A struct from its bytes (copied). With <paramref name="type"/>, its id and size must match.</summary>
        public static BJStruct FromRaw(int typeId, ReadOnlySpan<byte> data, BJStructType? type = null)
        {
            CheckId(typeId);
            if (type != null && (type.Id != typeId || type.Size != data.Length))
                throw new ArgumentException("The bytes do not match " + type + " (" + type.Size + " bytes).", nameof(type));
            return new BJStruct(typeId, data.ToArray(), type);
        }

        internal static BJStruct Wrap(int typeId, byte[] data, BJStructType? type) => new BJStruct(typeId, data, type);

        /// <summary>The record as <typeparamref name="T"/>; the struct must have been read with that type registered.</summary>
        public T As<T>() where T : unmanaged
        {
            if (Type is BJStructType<T> typed)
                return typed.Read(_data);
            throw Type is null
                ? new BJFormatException(BJErrorCode.UnknownType, "Struct " + TypeId + " was read without its type registered; use As<T>(registry).")
                : new BJFormatException(BJErrorCode.CustomTypeMismatch, "Struct " + TypeId + " is " + Type + ", not " + typeof(T).Name + ".");
        }

        /// <summary>The record as <typeparamref name="T"/>, registered in <paramref name="types"/> with this id and size.</summary>
        public T As<T>(BJTypeRegistry types) where T : unmanaged
        {
            if (types is null) throw new ArgumentNullException(nameof(types));
            var type = types.GetStruct<T>();
            if (type.Id != TypeId)
                throw new BJFormatException(BJErrorCode.CustomTypeMismatch, "Struct " + TypeId + " is not " + type + ".");
            if (type.Size != _data.Length)
                throw new BJFormatException(BJErrorCode.StructSizeMismatch, "Struct " + TypeId + " has " + _data.Length + " bytes, " + type + " " + type.Size + ".");
            return type.Read(_data);
        }

        /// <summary>A field by name (the type must be known).</summary>
        public BJValue this[string field] => KnownType().Layout.GetField(_data, field);

        /// <summary>The fields as an object (the type must be known).</summary>
        public BJObject ToObject() => KnownType().Layout.ToObject(_data);

        public bool Equals(BJStruct? other) =>
            ReferenceEquals(this, other) || (other != null && other.TypeId == TypeId && other._data.AsSpan().SequenceEqual(_data));

        public override bool Equals(object? obj) => obj is BJStruct other && Equals(other);

        public override int GetHashCode() => BJCustomHash.Of(TypeId, _data);

        public override string ToString() => BJJson.Serialize(BJValue.FromStruct(this));

        private BJStructType KnownType() =>
            Type ?? throw new BJFormatException(BJErrorCode.UnknownType, "Struct " + TypeId + " was read without its type registered.");

        internal static void CheckId(int typeId)
        {
            if (typeId <= 0)
                throw new ArgumentOutOfRangeException(nameof(typeId), "Type ids are 1 to 2^31-1.");
        }
    }

    internal static class BJCustomHash
    {
        public static int Of(int typeId, byte[] data)
        {
            int h = typeId * 397 ^ data.Length;
            int n = Math.Min(data.Length, 64);
            for (int i = 0; i < n; i++)
                h = unchecked(h * 31 + data[i]);
            return h;
        }
    }
}
