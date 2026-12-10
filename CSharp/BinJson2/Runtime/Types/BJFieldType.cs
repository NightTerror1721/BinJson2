#nullable enable

using System;

namespace BinJson2
{
    /// <summary>Type of a field of a registered struct (spec/FORMAT.md, section 7.1). Every one has a fixed size.</summary>
    public enum BJFieldType : byte
    {
        Int8 = 1,
        UInt8,
        Int16,
        UInt16,
        Int32,
        UInt32,
        Int64,
        UInt64,
        Float32,
        Float64,
        /// <summary>One byte, 00 (false) or 01 (true).</summary>
        Bool8,
    }

    /// <summary>A field of a <see cref="BJStructLayout"/>: name, type and position inside the record.</summary>
    public readonly struct BJField
    {
        internal BJField(string name, BJFieldType type, int offset)
        {
            Name = name;
            Type = type;
            Offset = offset;
        }

        public string Name { get; }
        public BJFieldType Type { get; }

        /// <summary>Byte offset inside the record (fields are packed, without padding).</summary>
        public int Offset { get; }

        public int Size => BJFieldTypes.SizeOf(Type);

        public override string ToString() => Name + ":" + BJFieldTypes.NameOf(Type) + "@" + Offset;
    }

    /// <summary>Sizes and names of <see cref="BJFieldType"/> (the names are those of the format and the test vectors).</summary>
    public static class BJFieldTypes
    {
        public static int SizeOf(BJFieldType type)
        {
            switch (type)
            {
                case BJFieldType.Int8:
                case BJFieldType.UInt8:
                case BJFieldType.Bool8:
                    return 1;
                case BJFieldType.Int16:
                case BJFieldType.UInt16:
                    return 2;
                case BJFieldType.Int32:
                case BJFieldType.UInt32:
                case BJFieldType.Float32:
                    return 4;
                case BJFieldType.Int64:
                case BJFieldType.UInt64:
                case BJFieldType.Float64:
                    return 8;
                default:
                    throw new ArgumentOutOfRangeException(nameof(type), "Unknown field type " + (int)type + ".");
            }
        }

        /// <summary>int8, uint8, int16, uint16, int32, uint32, int64, uint64, float32, float64 or bool8.</summary>
        public static string NameOf(BJFieldType type)
        {
            switch (type)
            {
                case BJFieldType.Int8: return "int8";
                case BJFieldType.UInt8: return "uint8";
                case BJFieldType.Int16: return "int16";
                case BJFieldType.UInt16: return "uint16";
                case BJFieldType.Int32: return "int32";
                case BJFieldType.UInt32: return "uint32";
                case BJFieldType.Int64: return "int64";
                case BJFieldType.UInt64: return "uint64";
                case BJFieldType.Float32: return "float32";
                case BJFieldType.Float64: return "float64";
                case BJFieldType.Bool8: return "bool8";
                default: throw new ArgumentOutOfRangeException(nameof(type), "Unknown field type " + (int)type + ".");
            }
        }

        public static bool TryParse(string? name, out BJFieldType type)
        {
            for (var t = BJFieldType.Int8; t <= BJFieldType.Bool8; t++)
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

        internal static bool IsValid(BJFieldType type) => type >= BJFieldType.Int8 && type <= BJFieldType.Bool8;
    }
}
