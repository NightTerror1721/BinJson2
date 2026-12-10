#nullable enable

using System;
using System.Runtime.CompilerServices;

namespace BinJson2
{
    /// <summary>How a number is held inside a <see cref="BJValue"/>.</summary>
    public enum BJNumberKind : byte
    {
        None = 0,
        /// <summary>Integer from −2^63 to 2^63−1.</summary>
        Int64,
        /// <summary>Integer from 2^63 to 2^64−1 (only those: smaller ones are <see cref="Int64"/>).</summary>
        UInt64,
        Float32,
        Float64,
    }

    /// <summary>
    /// Any BinJson 2 value: null, bool, integer, float (32 or 64), string, binary, guid, timestamp, array, object,
    /// typed array, struct, block or extension (the last four are immutable classes).
    /// Scalars live inside the struct and allocate nothing. <c>default(BJValue)</c> is null.
    /// Equality is deep (<see cref="BJValueComparer"/>): 3 ≠ 3.0, floats compare by bits, object field order is ignored.
    /// Typed accessors (<c>AsInt32</c>…) throw <see cref="BJFormatException"/> with <see cref="BJErrorCode.TypeMismatch"/>
    /// or <see cref="BJErrorCode.NumberOutOfRange"/>; <c>TryGet…</c> and <c>Get…OrDefault</c> never throw.
    /// </summary>
    public readonly struct BJValue : IEquatable<BJValue>
    {
        private readonly object? _ref;
        private readonly long _bits;
        private readonly BJType _type;
        private readonly BJNumberKind _num;

        private BJValue(BJType type, BJNumberKind num, long bits, object? reference)
        {
            _type = type;
            _num = num;
            _bits = bits;
            _ref = reference;
        }

        // ------------------------------------------------------------------ construction

        public static BJValue Null => default;
        public static BJValue True => new BJValue(BJType.Bool, BJNumberKind.None, 1, null);
        public static BJValue False => new BJValue(BJType.Bool, BJNumberKind.None, 0, null);

        public static BJValue FromBool(bool value) => new BJValue(BJType.Bool, BJNumberKind.None, value ? 1 : 0, null);

        public static BJValue FromInt64(long value) => new BJValue(BJType.Integer, BJNumberKind.Int64, value, null);

        public static BJValue FromUInt64(ulong value) =>
            new BJValue(BJType.Integer, value <= long.MaxValue ? BJNumberKind.Int64 : BJNumberKind.UInt64, unchecked((long)value), null);

        public static BJValue FromSingle(float value) =>
            new BJValue(BJType.Float, BJNumberKind.Float32, BitConverter.SingleToInt32Bits(value), null);

        public static BJValue FromDouble(double value) =>
            new BJValue(BJType.Float, BJNumberKind.Float64, BitConverter.DoubleToInt64Bits(value), null);

        /// <summary>A string; null gives <see cref="Null"/>.</summary>
        public static BJValue FromString(string? value) =>
            value is null ? default : new BJValue(BJType.String, BJNumberKind.None, 0, value);

        /// <summary>Binary data, copied.</summary>
        public static BJValue FromBinary(ReadOnlySpan<byte> data) =>
            new BJValue(BJType.Binary, BJNumberKind.None, 0, data.ToArray());

        /// <summary>Binary data owned by the caller from now on: the array is not copied and must not change.</summary>
        internal static BJValue FromBinaryNoCopy(byte[] data) => new BJValue(BJType.Binary, BJNumberKind.None, 0, data);

        public static BJValue FromGuid(Guid value) => new BJValue(BJType.Guid, BJNumberKind.None, 0, value);

        /// <summary>A timestamp. Local times are converted to UTC; sub-millisecond ticks are dropped.</summary>
        public static BJValue FromDateTime(DateTime value) => FromTimestamp(BJTime.ToUnixMilliseconds(value));

        /// <summary>A timestamp in milliseconds since 1970-01-01T00:00:00Z.</summary>
        public static BJValue FromTimestamp(long unixMilliseconds) =>
            new BJValue(BJType.Timestamp, BJNumberKind.None, unixMilliseconds, null);

        public static BJValue FromObject(BJObject? value) =>
            value is null ? default : new BJValue(BJType.Object, BJNumberKind.None, 0, value);

        public static BJValue FromArray(BJArray? value) =>
            value is null ? default : new BJValue(BJType.Array, BJNumberKind.None, 0, value);

        public static BJValue FromTypedArray(BJTypedArray? value) =>
            value is null ? default : new BJValue(BJType.TypedArray, BJNumberKind.None, 0, value);

        public static BJValue FromStruct(BJStruct? value) =>
            value is null ? default : new BJValue(BJType.Struct, BJNumberKind.None, 0, value);

        public static BJValue FromBlock(BJBlock? value) =>
            value is null ? default : new BJValue(BJType.Block, BJNumberKind.None, 0, value);

        public static BJValue FromExtension(BJExtension? value) =>
            value is null ? default : new BJValue(BJType.Extension, BJNumberKind.None, 0, value);

        /// <summary>A struct of the type <paramref name="types"/> has registered for <typeparamref name="T"/>.</summary>
        public static BJValue FromStruct<T>(in T value, BJTypeRegistry types) where T : unmanaged
        {
            if (types is null) throw new ArgumentNullException(nameof(types));
            return FromStruct(BJStruct.Create(types.GetStruct<T>(), value));
        }

        /// <summary>A block of the type <paramref name="types"/> has registered for <typeparamref name="T"/>.</summary>
        public static BJValue FromBlock<T>(ReadOnlySpan<T> records, BJTypeRegistry types) where T : unmanaged
        {
            if (types is null) throw new ArgumentNullException(nameof(types));
            return FromBlock(BJBlock.Create(types.GetStruct<T>(), records));
        }

        /// <summary>An extension encoded by the converter <paramref name="types"/> has registered for <typeparamref name="T"/>.</summary>
        public static BJValue FromExtension<T>(in T value, BJTypeRegistry types)
        {
            if (types is null) throw new ArgumentNullException(nameof(types));
            return FromExtension(BJExtension.Create(types.GetExtension<T>(), value));
        }

        public static implicit operator BJValue(bool value) => FromBool(value);
        public static implicit operator BJValue(int value) => FromInt64(value);
        public static implicit operator BJValue(long value) => FromInt64(value);
        public static implicit operator BJValue(uint value) => FromInt64(value);
        public static implicit operator BJValue(ulong value) => FromUInt64(value);
        public static implicit operator BJValue(float value) => FromSingle(value);
        public static implicit operator BJValue(double value) => FromDouble(value);
        public static implicit operator BJValue(string? value) => FromString(value);
        public static implicit operator BJValue(Guid value) => FromGuid(value);
        public static implicit operator BJValue(DateTime value) => FromDateTime(value);
        public static implicit operator BJValue(BJObject? value) => FromObject(value);
        public static implicit operator BJValue(BJArray? value) => FromArray(value);
        public static implicit operator BJValue(BJTypedArray? value) => FromTypedArray(value);
        public static implicit operator BJValue(BJStruct? value) => FromStruct(value);
        public static implicit operator BJValue(BJBlock? value) => FromBlock(value);
        public static implicit operator BJValue(BJExtension? value) => FromExtension(value);

        // ------------------------------------------------------------------ inspection

        public BJType Type => _type;

        /// <summary>For integers and floats, how the number is held; <see cref="BJNumberKind.None"/> otherwise.</summary>
        public BJNumberKind NumberKind => _num;

        public bool IsNull => _type == BJType.Null;
        public bool IsBool => _type == BJType.Bool;
        public bool IsInteger => _type == BJType.Integer;
        public bool IsFloat => _type == BJType.Float;
        public bool IsNumber => _type == BJType.Integer || _type == BJType.Float;
        public bool IsString => _type == BJType.String;
        public bool IsBinary => _type == BJType.Binary;
        public bool IsArray => _type == BJType.Array;
        public bool IsObject => _type == BJType.Object;
        public bool IsTypedArray => _type == BJType.TypedArray;
        public bool IsStruct => _type == BJType.Struct;
        public bool IsBlock => _type == BJType.Block;
        public bool IsExtension => _type == BJType.Extension;
        public bool IsGuid => _type == BJType.Guid;
        public bool IsTimestamp => _type == BJType.Timestamp;

        /// <summary>Raw 64 bits: the integer, the float bits, the bool (0/1) or the timestamp.</summary>
        internal long Bits => _bits;
        internal object? Reference => _ref;

        // ------------------------------------------------------------------ strict accessors

        public bool AsBool() => _type == BJType.Bool ? _bits != 0 : throw Mismatch("a bool");

        public long AsInt64()
        {
            if (_type != BJType.Integer) throw Mismatch("an integer");
            if (_num == BJNumberKind.UInt64) throw OutOfRange("a long");
            return _bits;
        }

        public ulong AsUInt64()
        {
            if (_type != BJType.Integer) throw Mismatch("an integer");
            if (_num == BJNumberKind.Int64 && _bits < 0) throw OutOfRange("a ulong");
            return unchecked((ulong)_bits);
        }

        public int AsInt32() => (int)Ranged(int.MinValue, int.MaxValue, "an int");
        public uint AsUInt32() => (uint)Ranged(0, uint.MaxValue, "a uint");
        public short AsInt16() => (short)Ranged(short.MinValue, short.MaxValue, "a short");
        public ushort AsUInt16() => (ushort)Ranged(0, ushort.MaxValue, "a ushort");
        public sbyte AsSByte() => (sbyte)Ranged(sbyte.MinValue, sbyte.MaxValue, "an sbyte");
        public byte AsByte() => (byte)Ranged(0, byte.MaxValue, "a byte");

        /// <summary>Any number as a double.</summary>
        public double AsDouble() => TryGetDouble(out double v) ? v : throw Mismatch("a number");

        /// <summary>Any number as a float (64-bit floats and big integers are rounded).</summary>
        public float AsSingle() => TryGetSingle(out float v) ? v : throw Mismatch("a number");

        public string AsString() => _type == BJType.String ? (string)_ref! : throw Mismatch("a string");

        /// <summary>A string, or null for a null value.</summary>
        public string? AsStringOrNull() => _type == BJType.Null ? null : AsString();

        public ReadOnlyMemory<byte> AsBinary() => _type == BJType.Binary ? (byte[])_ref! : throw Mismatch("binary data");

        public Guid AsGuid() => _type == BJType.Guid ? (Guid)_ref! : throw Mismatch("a guid");

        /// <summary>A timestamp in milliseconds since the Unix epoch.</summary>
        public long AsTimestamp() => _type == BJType.Timestamp ? _bits : throw Mismatch("a timestamp");

        /// <summary>A timestamp as a UTC <see cref="DateTime"/>.</summary>
        public DateTime AsDateTime()
        {
            long ms = AsTimestamp();
            if (!BJTime.FitsDateTime(ms)) throw OutOfRange("a DateTime");
            return BJTime.ToDateTime(ms);
        }

        public BJObject AsObject() => _type == BJType.Object ? (BJObject)_ref! : throw Mismatch("an object");
        public BJArray AsArray() => _type == BJType.Array ? (BJArray)_ref! : throw Mismatch("an array");
        public BJTypedArray AsTypedArray() => _type == BJType.TypedArray ? (BJTypedArray)_ref! : throw Mismatch("a typed array");
        public BJStruct AsStruct() => _type == BJType.Struct ? (BJStruct)_ref! : throw Mismatch("a struct");
        public BJBlock AsBlock() => _type == BJType.Block ? (BJBlock)_ref! : throw Mismatch("a block");
        public BJExtension AsExtension() => _type == BJType.Extension ? (BJExtension)_ref! : throw Mismatch("an extension");

        /// <summary>
        /// A struct as <typeparamref name="T"/> (registered in <paramref name="types"/>). Also accepts an object with exactly
        /// the layout fields or an array with one number per field (hand-written JSON); anything else is
        /// <see cref="BJErrorCode.CustomTypeMismatch"/> (or TypeMismatch / NumberOutOfRange for a field).
        /// </summary>
        public T AsStruct<T>(BJTypeRegistry types) where T : unmanaged
        {
            if (types is null) throw new ArgumentNullException(nameof(types));
            if (_type == BJType.Struct)
                return ((BJStruct)_ref!).As<T>(types);
            var type = types.GetStruct<T>();
            Span<byte> record = type.Size <= 512 ? stackalloc byte[type.Size] : new byte[type.Size];
            record.Clear();
            type.Layout.FromValue(this, record);
            return type.Read(record);
        }

        public bool TryGetStruct<T>(BJTypeRegistry types, out T value) where T : unmanaged
        {
            try
            {
                value = AsStruct<T>(types);
                return true;
            }
            catch (BJFormatException)
            {
                value = default;
                return false;
            }
        }

        // ------------------------------------------------------------------ tolerant accessors

        public bool TryGetBool(out bool value)
        {
            value = _bits != 0;
            return _type == BJType.Bool;
        }

        public bool TryGetInt64(out long value)
        {
            value = _bits;
            return _type == BJType.Integer && _num == BJNumberKind.Int64;
        }

        public bool TryGetUInt64(out ulong value)
        {
            value = unchecked((ulong)_bits);
            return _type == BJType.Integer && (_num == BJNumberKind.UInt64 || _bits >= 0);
        }

        public bool TryGetInt32(out int value)
        {
            bool ok = TryGetInt64(out long v) && v >= int.MinValue && v <= int.MaxValue;
            value = ok ? (int)v : 0;
            return ok;
        }

        public bool TryGetUInt32(out uint value)
        {
            bool ok = TryGetInt64(out long v) && v >= 0 && v <= uint.MaxValue;
            value = ok ? (uint)v : 0;
            return ok;
        }

        public bool TryGetDouble(out double value)
        {
            switch (_num)
            {
                case BJNumberKind.Int64: value = _bits; return true;
                case BJNumberKind.UInt64: value = unchecked((ulong)_bits); return true;
                case BJNumberKind.Float32: value = BitConverter.Int32BitsToSingle((int)_bits); return true;
                case BJNumberKind.Float64: value = BitConverter.Int64BitsToDouble(_bits); return true;
                default: value = 0; return false;
            }
        }

        public bool TryGetSingle(out float value)
        {
            switch (_num)
            {
                case BJNumberKind.Int64: value = _bits; return true;
                case BJNumberKind.UInt64: value = unchecked((ulong)_bits); return true;
                case BJNumberKind.Float32: value = BitConverter.Int32BitsToSingle((int)_bits); return true;
                case BJNumberKind.Float64: value = (float)BitConverter.Int64BitsToDouble(_bits); return true;
                default: value = 0; return false;
            }
        }

        public bool TryGetString(out string value)
        {
            value = _type == BJType.String ? (string)_ref! : string.Empty;
            return _type == BJType.String;
        }

        public bool TryGetObject(out BJObject value)
        {
            value = (_ref as BJObject)!;
            return _type == BJType.Object;
        }

        public bool TryGetArray(out BJArray value)
        {
            value = (_ref as BJArray)!;
            return _type == BJType.Array;
        }

        public bool TryGetTypedArray(out BJTypedArray value)
        {
            value = (_ref as BJTypedArray)!;
            return _type == BJType.TypedArray;
        }

        public bool GetBoolOrDefault(bool defaultValue = false) => TryGetBool(out bool v) ? v : defaultValue;
        public int GetInt32OrDefault(int defaultValue = 0) => TryGetInt32(out int v) ? v : defaultValue;
        public long GetInt64OrDefault(long defaultValue = 0) => TryGetInt64(out long v) ? v : defaultValue;
        public float GetSingleOrDefault(float defaultValue = 0) => TryGetSingle(out float v) ? v : defaultValue;
        public double GetDoubleOrDefault(double defaultValue = 0) => TryGetDouble(out double v) ? v : defaultValue;
        public string GetStringOrDefault(string defaultValue = "") => TryGetString(out string v) ? v : defaultValue;

        // ------------------------------------------------------------------ tree operations

        /// <summary>Deep equality (see <see cref="BJValueComparer"/>).</summary>
        public bool DeepEquals(in BJValue other) => BJValueComparer.DeepEquals(this, other, 0);

        public bool Equals(BJValue other) => BJValueComparer.DeepEquals(this, other, 0);

        public override bool Equals(object? obj) => obj is BJValue other && Equals(other);

        public override int GetHashCode() => BJValueComparer.Hash(this, 0);

        /// <summary>A copy that shares nothing mutable with this value (strings are immutable and shared).</summary>
        public BJValue DeepClone() => DeepClone(0);

        internal BJValue DeepClone(int depth)
        {
            switch (_type)
            {
                case BJType.Object: return new BJValue(_type, _num, 0, ((BJObject)_ref!).DeepClone(depth + 1));
                case BJType.Array: return new BJValue(_type, _num, 0, ((BJArray)_ref!).DeepClone(depth + 1));
                case BJType.Binary: return new BJValue(_type, _num, 0, ((byte[])_ref!).Clone());
                default: return this;
            }
        }

        /// <summary>Makes every array and object of this tree read-only (modifying them throws InvalidOperationException).</summary>
        public void Freeze()
        {
            if (_ref is BJObject o) o.Freeze();
            else if (_ref is BJArray a) a.Freeze();
        }

        /// <summary>Compact JSON (spec/FORMAT.md, section 13).</summary>
        public override string ToString() => BJJson.Serialize(this);

        // ------------------------------------------------------------------ bytes

        /// <summary>Reads a bare value (no container) with the given limits.</summary>
        public static BJValue Decode(ReadOnlySpan<byte> data, in BJReadLimits limits) => Decode(data, limits, null);

        /// <summary>Reads a bare value whose registered types <paramref name="types"/> knows (their sizes are checked).</summary>
        public static BJValue Decode(ReadOnlySpan<byte> data, in BJReadLimits limits, BJTypeRegistry? types)
        {
            var r = new BJReader(data, limits, types);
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

        /// <summary>Writes this value as a bare value (no container).</summary>
        public byte[] Encode(BJWriterOptions? options = null)
        {
            using var w = new BJWriter(options);
            w.WriteValue(this);
            return w.ToArray();
        }

        // ------------------------------------------------------------------ helpers

        private long Ranged(long min, long max, string what)
        {
            long v = AsInt64();
            if (v < min || v > max) throw OutOfRange(what);
            return v;
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        private BJFormatException Mismatch(string expected) =>
            new BJFormatException(BJErrorCode.TypeMismatch, "Expected " + expected + ", the value is " + Describe() + ".");

        [MethodImpl(MethodImplOptions.NoInlining)]
        private BJFormatException OutOfRange(string what) =>
            new BJFormatException(BJErrorCode.NumberOutOfRange, Describe() + " does not fit in " + what + ".");

        private string Describe()
        {
            switch (_num)
            {
                case BJNumberKind.Int64: return _bits.ToString(System.Globalization.CultureInfo.InvariantCulture);
                case BJNumberKind.UInt64: return unchecked((ulong)_bits).ToString(System.Globalization.CultureInfo.InvariantCulture);
                case BJNumberKind.Float32: return "float32 " + BitConverter.Int32BitsToSingle((int)_bits).ToString("R", System.Globalization.CultureInfo.InvariantCulture);
                case BJNumberKind.Float64: return "float64 " + BitConverter.Int64BitsToDouble(_bits).ToString("R", System.Globalization.CultureInfo.InvariantCulture);
                default: return _type == BJType.Timestamp ? "timestamp " + _bits : _type.ToString().ToLowerInvariant();
            }
        }
    }
}
