#nullable enable

using System;

namespace BinJson2
{
    /// <summary>
    /// A typed array (spec/FORMAT.md, section 6): many values of one element type, stored compactly. Immutable.
    /// Integers are held as <c>long</c>. Equality compares element type and elements (floats by bits).
    /// </summary>
    public sealed class BJTypedArray : IEquatable<BJTypedArray>
    {
        private readonly Array _data; // long[], float[], double[], bool[], string[] or Guid[], owned

        private BJTypedArray(BJElementType elementType, Array data)
        {
            ElementType = elementType;
            _data = data;
        }

        public BJElementType ElementType { get; }

        public int Count => _data.Length;

        // ------------------------------------------------------------------ construction (copies)

        public static BJTypedArray FromBool(ReadOnlySpan<bool> values) => new BJTypedArray(BJElementType.Bool, values.ToArray());

        public static BJTypedArray FromInt32(ReadOnlySpan<int> values)
        {
            var data = new long[values.Length];
            for (int i = 0; i < data.Length; i++)
                data[i] = values[i];
            return new BJTypedArray(BJElementType.Int, data);
        }

        public static BJTypedArray FromInt64(ReadOnlySpan<long> values) => new BJTypedArray(BJElementType.Int, values.ToArray());

        public static BJTypedArray FromSingle(ReadOnlySpan<float> values) => new BJTypedArray(BJElementType.Float32, values.ToArray());

        public static BJTypedArray FromDouble(ReadOnlySpan<double> values) => new BJTypedArray(BJElementType.Float64, values.ToArray());

        /// <summary>Strings; none may be null.</summary>
        public static BJTypedArray FromString(ReadOnlySpan<string> values)
        {
            var data = values.ToArray();
            for (int i = 0; i < data.Length; i++)
            {
                if (data[i] is null)
                    throw new ArgumentException("A typed string array cannot hold null (element " + i + ").", nameof(values));
            }
            return new BJTypedArray(BJElementType.String, data);
        }

        public static BJTypedArray FromGuid(ReadOnlySpan<Guid> values) => new BJTypedArray(BJElementType.Guid, values.ToArray());

        /// <summary>Takes ownership of <paramref name="data"/> (the reader and the JSON parser build it).</summary>
        internal static BJTypedArray Wrap(BJElementType elementType, Array data) => new BJTypedArray(elementType, data);

        internal Array Data => _data;

        // ------------------------------------------------------------------ access

        public ReadOnlySpan<bool> AsBoolSpan() => Elements<bool>(BJElementType.Bool);
        public ReadOnlySpan<long> AsInt64Span() => Elements<long>(BJElementType.Int);
        public ReadOnlySpan<float> AsSingleSpan() => Elements<float>(BJElementType.Float32);
        public ReadOnlySpan<double> AsDoubleSpan() => Elements<double>(BJElementType.Float64);
        public ReadOnlySpan<string> AsStringSpan() => Elements<string>(BJElementType.String);
        public ReadOnlySpan<Guid> AsGuidSpan() => Elements<Guid>(BJElementType.Guid);

        /// <summary>Element <paramref name="index"/> as a value.</summary>
        public BJValue this[int index]
        {
            get
            {
                if ((uint)index >= (uint)_data.Length)
                    throw new ArgumentOutOfRangeException(nameof(index));
                switch (ElementType)
                {
                    case BJElementType.Bool: return BJValue.FromBool(((bool[])_data)[index]);
                    case BJElementType.Int: return BJValue.FromInt64(((long[])_data)[index]);
                    case BJElementType.Float32: return BJValue.FromSingle(((float[])_data)[index]);
                    case BJElementType.Float64: return BJValue.FromDouble(((double[])_data)[index]);
                    case BJElementType.String: return BJValue.FromString(((string[])_data)[index]);
                    default: return BJValue.FromGuid(((Guid[])_data)[index]);
                }
            }
        }

        /// <summary>A normal array with the same elements.</summary>
        public BJArray ToArray()
        {
            var array = new BJArray(_data.Length);
            for (int i = 0; i < _data.Length; i++)
                array.Add(this[i]);
            return array;
        }

        // ------------------------------------------------------------------ equality

        public bool Equals(BJTypedArray? other)
        {
            if (ReferenceEquals(this, other))
                return true;
            if (other is null || other.ElementType != ElementType || other._data.Length != _data.Length)
                return false;
            switch (ElementType)
            {
                case BJElementType.Bool: return AsBoolSpan().SequenceEqual(other.AsBoolSpan());
                case BJElementType.Int: return AsInt64Span().SequenceEqual(other.AsInt64Span());
                case BJElementType.Float32:
                {
                    var a = AsSingleSpan();
                    var b = other.AsSingleSpan();
                    for (int i = 0; i < a.Length; i++)
                    {
                        if (BitConverter.SingleToInt32Bits(a[i]) != BitConverter.SingleToInt32Bits(b[i]))
                            return false;
                    }
                    return true;
                }
                case BJElementType.Float64:
                {
                    var a = AsDoubleSpan();
                    var b = other.AsDoubleSpan();
                    for (int i = 0; i < a.Length; i++)
                    {
                        if (BitConverter.DoubleToInt64Bits(a[i]) != BitConverter.DoubleToInt64Bits(b[i]))
                            return false;
                    }
                    return true;
                }
                case BJElementType.String:
                {
                    var a = AsStringSpan();
                    var b = other.AsStringSpan();
                    for (int i = 0; i < a.Length; i++)
                    {
                        if (!string.Equals(a[i], b[i], StringComparison.Ordinal))
                            return false;
                    }
                    return true;
                }
                default: return AsGuidSpan().SequenceEqual(other.AsGuidSpan());
            }
        }

        public override bool Equals(object? obj) => obj is BJTypedArray other && Equals(other);

        public override int GetHashCode()
        {
            int h = (int)ElementType * 31 + _data.Length;
            int n = Math.Min(_data.Length, 16);
            for (int i = 0; i < n; i++)
            {
                int x;
                switch (ElementType)
                {
                    case BJElementType.Bool: x = ((bool[])_data)[i] ? 1 : 0; break;
                    case BJElementType.Int: x = ((long[])_data)[i].GetHashCode(); break;
                    case BJElementType.Float32: x = BitConverter.SingleToInt32Bits(((float[])_data)[i]); break;
                    case BJElementType.Float64: x = BitConverter.DoubleToInt64Bits(((double[])_data)[i]).GetHashCode(); break;
                    case BJElementType.String: x = StringComparer.Ordinal.GetHashCode(((string[])_data)[i]); break;
                    default: x = ((Guid[])_data)[i].GetHashCode(); break;
                }
                h = unchecked(h * 31 + x);
            }
            return h;
        }

        public override string ToString() => BJJson.Serialize(BJValue.FromTypedArray(this));

        private ReadOnlySpan<T> Elements<T>(BJElementType expected)
        {
            if (ElementType != expected)
                throw new BJFormatException(BJErrorCode.TypeMismatch, "The typed array holds " + BJElementTypes.NameOf(ElementType) + ", not " + BJElementTypes.NameOf(expected) + ".");
            return (T[])_data;
        }
    }

    /// <summary>Names of the element types in JSON (<c>{"$arr":{"t":…}}</c>) and in the canonical text.</summary>
    public static class BJElementTypes
    {
        /// <summary>bool, int, float32, float64, string or guid.</summary>
        public static string NameOf(BJElementType type)
        {
            switch (type)
            {
                case BJElementType.Bool: return "bool";
                case BJElementType.Int: return "int";
                case BJElementType.Float32: return "float32";
                case BJElementType.Float64: return "float64";
                case BJElementType.String: return "string";
                case BJElementType.Guid: return "guid";
                default: throw new ArgumentOutOfRangeException(nameof(type), "Unknown element type " + (int)type + ".");
            }
        }

        public static bool TryParse(string? name, out BJElementType type)
        {
            for (var t = BJElementType.Bool; t <= BJElementType.Guid; t++)
            {
                if (string.Equals(name, NameOf(t), StringComparison.Ordinal))
                {
                    type = t;
                    return true;
                }
            }
            type = default;
            return false;
        }
    }
}
