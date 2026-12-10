#nullable enable

using System;

namespace BinJson2
{
    /// <summary>
    /// A registered extension (tag 11): a type id and an opaque payload. Immutable. <see cref="Type"/> is the registered
    /// type when the reader knew it. Unknown extensions are kept and written back unchanged.
    /// Equality compares the type id and the payload bytes.
    /// </summary>
    public sealed class BJExtension : IEquatable<BJExtension>
    {
        private readonly byte[] _payload;

        private BJExtension(int typeId, byte[] payload, BJExtensionType? type)
        {
            TypeId = typeId;
            _payload = payload;
            Type = type;
        }

        public int TypeId { get; }

        public BJExtensionType? Type { get; }

        public ReadOnlySpan<byte> Payload => _payload;

        /// <summary>Encodes <paramref name="value"/> with the converter of <paramref name="type"/>.</summary>
        public static BJExtension Create<T>(BJExtensionType<T> type, in T value)
        {
            if (type is null) throw new ArgumentNullException(nameof(type));
            using var w = new BJWriter(BJWriterOptions.ForPayload(type.Registry, null));
            BJWriter.WritePayload(w, type, value);
            return new BJExtension(type.Id, w.WrittenSpan.ToArray(), type);
        }

        /// <summary>An extension from its payload (copied). With <paramref name="type"/>, its id must match.</summary>
        public static BJExtension FromRaw(int typeId, ReadOnlySpan<byte> payload, BJExtensionType? type = null)
        {
            BJStruct.CheckId(typeId);
            if (type != null && type.Id != typeId)
                throw new ArgumentException("Id " + typeId + " is not " + type + ".", nameof(type));
            return new BJExtension(typeId, payload.ToArray(), type);
        }

        internal static BJExtension Wrap(int typeId, byte[] payload, BJExtensionType? type) => new BJExtension(typeId, payload, type);

        /// <summary>Decodes the payload with the converter of its type (the extension must have been read with <typeparamref name="T"/> registered).</summary>
        public T As<T>(in BJReadLimits limits = default)
        {
            if (Type is BJExtensionType<T> typed)
                return Decode(typed, limits);
            throw Type is null
                ? new BJFormatException(BJErrorCode.UnknownType, "Extension " + TypeId + " was read without its type registered; use As<T>(registry).")
                : new BJFormatException(BJErrorCode.CustomTypeMismatch, "Extension " + TypeId + " is " + Type + ", not " + typeof(T).Name + ".");
        }

        /// <summary>Decodes the payload with the converter <paramref name="types"/> has for <typeparamref name="T"/>.</summary>
        public T As<T>(BJTypeRegistry types, in BJReadLimits limits = default)
        {
            if (types is null) throw new ArgumentNullException(nameof(types));
            var type = types.GetExtension<T>();
            if (type.Id != TypeId)
                throw new BJFormatException(BJErrorCode.CustomTypeMismatch, "Extension " + TypeId + " is not " + type + ".");
            return Decode(type, limits);
        }

        /// <summary>The payload read as a bare BinJson 2 value (for extensions written by a converter).</summary>
        public BJValue PayloadAsValue(in BJReadLimits limits = default)
        {
            var r = new BJReader(_payload, limits, Type?.Registry);
            try
            {
                var value = r.ReadValue();
                r.Finish();
                return value;
            }
            finally
            {
                r.Dispose();
            }
        }

        public bool Equals(BJExtension? other) =>
            ReferenceEquals(this, other) || (other != null && other.TypeId == TypeId && other._payload.AsSpan().SequenceEqual(_payload));

        public override bool Equals(object? obj) => obj is BJExtension other && Equals(other);

        public override int GetHashCode() => BJCustomHash.Of(TypeId, _payload) ^ 0x5bd1e995;

        public override string ToString() => BJJson.Serialize(BJValue.FromExtension(this));

        private T Decode<T>(BJExtensionType<T> type, in BJReadLimits limits)
        {
            var r = new BJReader(_payload, limits, type.Registry);
            try
            {
                var value = type.Converter.Read(ref r);
                r.Finish();
                return value;
            }
            finally
            {
                r.Dispose();
            }
        }
    }
}
