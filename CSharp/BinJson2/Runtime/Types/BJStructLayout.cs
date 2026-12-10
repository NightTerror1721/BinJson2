#nullable enable

using System;
using System.Buffers.Binary;
using System.Collections.Generic;

namespace BinJson2
{
    /// <summary>
    /// Ordered fields of a registered struct (spec/FORMAT.md, section 7.1): little-endian, packed without padding.
    /// Immutable. Reads and writes one field of a record by number, which is what JSON and tools use when they do not
    /// know the C# type: <c>BJStructLayout.Create(("x", BJFieldType.Float32), ("y", BJFieldType.Float32))</c>.
    /// </summary>
    public sealed class BJStructLayout
    {
        /// <summary>Most fields a layout may have.</summary>
        public const int MaxFields = 256;
        /// <summary>Longest field name.</summary>
        public const int MaxFieldNameLength = 64;

        private readonly BJField[] _fields;

        private BJStructLayout(BJField[] fields, int size)
        {
            _fields = fields;
            Size = size;
        }

        /// <summary>
        /// A layout with these fields in this order. Names are 1 to 64 characters of <c>[A-Za-z0-9_]</c>, not starting
        /// with a digit, all different.
        /// </summary>
        public static BJStructLayout Create(params (string Name, BJFieldType Type)[] fields)
        {
            if (fields is null) throw new ArgumentNullException(nameof(fields));
            if (fields.Length == 0) throw new ArgumentException("A struct needs at least one field.", nameof(fields));
            if (fields.Length > MaxFields) throw new ArgumentException("A struct has at most " + MaxFields + " fields.", nameof(fields));
            var result = new BJField[fields.Length];
            int offset = 0;
            for (int i = 0; i < fields.Length; i++)
            {
                var (name, type) = fields[i];
                if (!IsValidFieldName(name))
                    throw new ArgumentException("Invalid field name \"" + name + "\" (1 to " + MaxFieldNameLength + " of [A-Za-z0-9_], not starting with a digit).", nameof(fields));
                if (!BJFieldTypes.IsValid(type))
                    throw new ArgumentException("Field \"" + name + "\" has an unknown type " + (int)type + ".", nameof(fields));
                for (int j = 0; j < i; j++)
                {
                    if (string.Equals(result[j].Name, name, StringComparison.Ordinal))
                        throw new ArgumentException("Field \"" + name + "\" appears twice.", nameof(fields));
                }
                result[i] = new BJField(name, type, offset);
                offset += BJFieldTypes.SizeOf(type);
            }
            return new BJStructLayout(result, offset);
        }

        /// <summary>Record size in bytes: the sum of the field sizes.</summary>
        public int Size { get; }

        public int FieldCount => _fields.Length;

        public BJField this[int index] => _fields[index];

        public IReadOnlyList<BJField> Fields => _fields;

        /// <summary>Number of the field, or -1.</summary>
        public int IndexOf(string name)
        {
            var fields = _fields;
            for (int i = 0; i < fields.Length; i++)
            {
                if (string.Equals(fields[i].Name, name, StringComparison.Ordinal))
                    return i;
            }
            return -1;
        }

        /// <summary>Field <paramref name="index"/> of <paramref name="record"/> as a value (integer, float or bool).</summary>
        public BJValue GetField(ReadOnlySpan<byte> record, int index)
        {
            CheckRecord(record.Length);
            var f = Field(index);
            var b = record.Slice(f.Offset);
            switch (f.Type)
            {
                case BJFieldType.Int8: return BJValue.FromInt64((sbyte)b[0]);
                case BJFieldType.UInt8: return BJValue.FromInt64(b[0]);
                case BJFieldType.Bool8: return BJValue.FromBool(b[0] != 0);
                case BJFieldType.Int16: return BJValue.FromInt64(BinaryPrimitives.ReadInt16LittleEndian(b));
                case BJFieldType.UInt16: return BJValue.FromInt64(BinaryPrimitives.ReadUInt16LittleEndian(b));
                case BJFieldType.Int32: return BJValue.FromInt64(BinaryPrimitives.ReadInt32LittleEndian(b));
                case BJFieldType.UInt32: return BJValue.FromInt64(BinaryPrimitives.ReadUInt32LittleEndian(b));
                case BJFieldType.Int64: return BJValue.FromInt64(BinaryPrimitives.ReadInt64LittleEndian(b));
                case BJFieldType.UInt64: return BJValue.FromUInt64(BinaryPrimitives.ReadUInt64LittleEndian(b));
                case BJFieldType.Float32: return BJValue.FromSingle(BitConverter.Int32BitsToSingle(BinaryPrimitives.ReadInt32LittleEndian(b)));
                default: return BJValue.FromDouble(BitConverter.Int64BitsToDouble(BinaryPrimitives.ReadInt64LittleEndian(b)));
            }
        }

        public BJValue GetField(ReadOnlySpan<byte> record, string name)
        {
            int index = IndexOf(name);
            if (index < 0) throw new ArgumentException("The layout has no field \"" + name + "\".", nameof(name));
            return GetField(record, index);
        }

        /// <summary>
        /// Stores <paramref name="value"/> in field <paramref name="index"/> of <paramref name="record"/>. Integer fields take
        /// integers in their range, float fields any number, bool8 a bool; otherwise <see cref="BJFormatException"/>
        /// with <see cref="BJErrorCode.TypeMismatch"/> or <see cref="BJErrorCode.NumberOutOfRange"/>.
        /// </summary>
        public void SetField(Span<byte> record, int index, in BJValue value)
        {
            CheckRecord(record.Length);
            var f = Field(index);
            var b = record.Slice(f.Offset);
            switch (f.Type)
            {
                case BJFieldType.Int8: b[0] = (byte)(sbyte)Integer(f, value, sbyte.MinValue, sbyte.MaxValue); return;
                case BJFieldType.UInt8: b[0] = (byte)Integer(f, value, 0, byte.MaxValue); return;
                case BJFieldType.Bool8:
                    if (!value.IsBool) throw Mismatch(f, value);
                    b[0] = value.AsBool() ? (byte)1 : (byte)0;
                    return;
                case BJFieldType.Int16: BinaryPrimitives.WriteInt16LittleEndian(b, (short)Integer(f, value, short.MinValue, short.MaxValue)); return;
                case BJFieldType.UInt16: BinaryPrimitives.WriteUInt16LittleEndian(b, (ushort)Integer(f, value, 0, ushort.MaxValue)); return;
                case BJFieldType.Int32: BinaryPrimitives.WriteInt32LittleEndian(b, (int)Integer(f, value, int.MinValue, int.MaxValue)); return;
                case BJFieldType.UInt32: BinaryPrimitives.WriteUInt32LittleEndian(b, (uint)Integer(f, value, 0, uint.MaxValue)); return;
                case BJFieldType.Int64: BinaryPrimitives.WriteInt64LittleEndian(b, Integer(f, value, long.MinValue, long.MaxValue)); return;
                case BJFieldType.UInt64:
                    if (!value.IsInteger) throw Mismatch(f, value);
                    if (!value.TryGetUInt64(out ulong u)) throw OutOfRange(f, value);
                    BinaryPrimitives.WriteUInt64LittleEndian(b, u);
                    return;
                case BJFieldType.Float32:
                    if (!value.TryGetSingle(out float s)) throw Mismatch(f, value);
                    BinaryPrimitives.WriteInt32LittleEndian(b, BitConverter.SingleToInt32Bits(s));
                    return;
                default:
                    if (!value.TryGetDouble(out double d)) throw Mismatch(f, value);
                    BinaryPrimitives.WriteInt64LittleEndian(b, BitConverter.DoubleToInt64Bits(d));
                    return;
            }
        }

        public void SetField(Span<byte> record, string name, in BJValue value)
        {
            int index = IndexOf(name);
            if (index < 0) throw new ArgumentException("The layout has no field \"" + name + "\".", nameof(name));
            SetField(record, index, value);
        }

        /// <summary>The record as an object with one field per layout field, in order.</summary>
        public BJObject ToObject(ReadOnlySpan<byte> record)
        {
            CheckRecord(record.Length);
            var obj = new BJObject(_fields.Length);
            for (int i = 0; i < _fields.Length; i++)
                obj.Append(_fields[i].Name, GetField(record, i));
            return obj;
        }

        /// <summary>
        /// Fills <paramref name="record"/> from an object with exactly the layout fields (any order), or an array with one
        /// number or bool per field in order. Anything else is <see cref="BJErrorCode.CustomTypeMismatch"/>.
        /// </summary>
        public void FromValue(in BJValue value, Span<byte> record)
        {
            CheckRecord(record.Length);
            if (value.TryGetObject(out var obj))
            {
                if (obj.Count != _fields.Length)
                    throw new BJFormatException(BJErrorCode.CustomTypeMismatch, "The object has " + obj.Count + " fields, the struct " + _fields.Length + ".");
                for (int i = 0; i < _fields.Length; i++)
                {
                    if (!obj.TryGetValue(_fields[i].Name, out var field))
                        throw new BJFormatException(BJErrorCode.CustomTypeMismatch, "The object has no field \"" + _fields[i].Name + "\".");
                    SetField(record, i, field);
                }
                return;
            }
            if (value.TryGetArray(out var array))
            {
                if (array.Count != _fields.Length)
                    throw new BJFormatException(BJErrorCode.CustomTypeMismatch, "The array has " + array.Count + " elements, the struct " + _fields.Length + " fields.");
                for (int i = 0; i < _fields.Length; i++)
                    SetField(record, i, array[i]);
                return;
            }
            throw new BJFormatException(BJErrorCode.CustomTypeMismatch, "A struct is read from a struct, an object with its fields or an array of numbers, not " + value.Type + ".");
        }

        /// <summary>Same fields, types and order.</summary>
        public bool SameAs(BJStructLayout? other)
        {
            if (ReferenceEquals(this, other))
                return true;
            if (other is null || other._fields.Length != _fields.Length)
                return false;
            for (int i = 0; i < _fields.Length; i++)
            {
                if (_fields[i].Type != other._fields[i].Type || !string.Equals(_fields[i].Name, other._fields[i].Name, StringComparison.Ordinal))
                    return false;
            }
            return true;
        }

        public override string ToString()
        {
            var parts = new string[_fields.Length];
            for (int i = 0; i < parts.Length; i++)
                parts[i] = _fields[i].Name + ":" + BJFieldTypes.NameOf(_fields[i].Type);
            return "{" + string.Join(",", parts) + "} (" + Size + " bytes)";
        }

        internal static bool IsValidFieldName(string? name)
        {
            if (string.IsNullOrEmpty(name) || name!.Length > MaxFieldNameLength || (name[0] >= '0' && name[0] <= '9'))
                return false;
            foreach (char c in name)
            {
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
                    return false;
            }
            return true;
        }

        private BJField Field(int index)
        {
            if ((uint)index >= (uint)_fields.Length)
                throw new ArgumentOutOfRangeException(nameof(index), "Field " + index + " of a layout with " + _fields.Length + ".");
            return _fields[index];
        }

        private void CheckRecord(int length)
        {
            if (length < Size)
                throw new ArgumentException("The record has " + length + " bytes, the layout needs " + Size + ".", "record");
        }

        private static long Integer(in BJField f, in BJValue value, long min, long max)
        {
            if (!value.IsInteger) throw Mismatch(f, value);
            if (!value.TryGetInt64(out long v) || v < min || v > max) throw OutOfRange(f, value);
            return v;
        }

        private static BJFormatException Mismatch(in BJField f, in BJValue value) =>
            new BJFormatException(BJErrorCode.TypeMismatch, "Field \"" + f.Name + "\" (" + BJFieldTypes.NameOf(f.Type) + ") cannot hold a " + value.Type + ".");

        private static BJFormatException OutOfRange(in BJField f, in BJValue value) =>
            new BJFormatException(BJErrorCode.NumberOutOfRange, "Field \"" + f.Name + "\" (" + BJFieldTypes.NameOf(f.Type) + ") cannot hold " + value + ".");
    }
}
