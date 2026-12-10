#nullable enable

using System;
using System.Buffers;
using System.Buffers.Binary;
using System.Text;

namespace BinJson2
{
    /// <summary>
    /// The legacy BinJson format (v1), read directly from its bytes with every BinJson 2 limit, and written for the
    /// transition period (spec/FORMAT.md, section 14). It does not use the old BinJson classes.
    /// <para>
    /// v1: one type byte (00 null, 01 false, 02 true, 03-06 Int8-Int64, 07-0A UInt8-UInt64, 0B Float32, 0C Float64,
    /// 0D String, 0E Array, 0F Object, 10 Binary), little-endian fixed-size numbers, and Int32 lengths and counts;
    /// object keys are written in full every time. A length or count of 0 or less means empty, as in v1.
    /// </para>
    /// </summary>
    public static class BJLegacyV1
    {
        private const byte Null = 0x00, False = 0x01, True = 0x02;
        private const byte Int8 = 0x03, Int16 = 0x04, Int32 = 0x05, Int64 = 0x06;
        private const byte UInt8 = 0x07, UInt16 = 0x08, UInt32 = 0x09, UInt64 = 0x0A;
        private const byte Float32 = 0x0B, Float64 = 0x0C, String = 0x0D, Array = 0x0E, Object = 0x0F, Binary = 0x10;

        /// <summary>
        /// True when the bytes look like a v1 document (first byte 00-10). Meant for files: a BinJson 2 file always
        /// starts with "BJ2\0" (0x42), while a bare BinJson 2 value is never stored in a file.
        /// </summary>
        public static bool IsLegacy(ReadOnlySpan<byte> data) => data.Length > 0 && data[0] <= Binary;

        /// <summary>Reads a v1 document into the DOM.</summary>
        public static BJValue Import(ReadOnlySpan<byte> data, in BJReadLimits limits) => Import(data, limits, out _);

        /// <summary>
        /// Reads a v1 document into the DOM. Duplicate keys keep the last value, as v1 did, and are counted in
        /// <paramref name="duplicateKeys"/> so the caller can log them. Integers of any width become integers;
        /// Float32 and Float64 keep their precision.
        /// </summary>
        public static BJValue Import(ReadOnlySpan<byte> data, in BJReadLimits limits, out int duplicateKeys)
        {
            var effective = limits.OrDefault();
            if (data.Length == 0)
                throw new BJFormatException(BJErrorCode.Truncated, "Empty legacy document.", 0);
            if (!IsLegacy(data))
                throw new BJFormatException(BJErrorCode.LegacyFormat, "First byte 0x" + data[0].ToString("X2") + " is not a legacy BinJson type.", 0);
            if (data.Length > effective.MaxDecodedBytes)
                throw new BJFormatException(BJErrorCode.LimitExceeded, "Legacy document of " + data.Length + " bytes over the limit.", 0, "", BJLimitKind.DecodedBytes);

            var importer = new Importer(data, effective);
            var value = importer.ReadValue(1);
            if (importer.Position != data.Length)
                throw new BJFormatException(BJErrorCode.TrailingBytes, (data.Length - importer.Position) + " bytes after the root value.", importer.Position);
            duplicateKeys = importer.DuplicateKeys;
            return value;
        }

        /// <summary>
        /// Writes a value in v1 format. Integers use Int32 when they fit, then Int64, then UInt64. Types v1 does not
        /// have lose their type: guids become their "D" string, timestamps Int64 milliseconds, typed arrays normal
        /// arrays, known structs objects (blocks arrays of objects), extensions with a converter their payload value,
        /// and opaque structs, blocks and extensions binary.
        /// </summary>
        public static byte[] Export(in BJValue value)
        {
            var buffer = new BJBuffer(ArrayPool<byte>.Shared, 4096);
            try
            {
                ExportValue(buffer, value, 0);
                return buffer.WrittenSpan.ToArray();
            }
            finally
            {
                buffer.Release();
            }
        }

        private ref struct Importer
        {
            private readonly ReadOnlySpan<byte> _data;
            private readonly BJReadLimits _limits;
            private int _pos;
            private long _nodes;

            public Importer(ReadOnlySpan<byte> data, in BJReadLimits limits)
            {
                _data = data;
                _limits = limits;
                _pos = 0;
                _nodes = 0;
                DuplicateKeys = 0;
            }

            public int Position => _pos;
            public int DuplicateKeys;

            public BJValue ReadValue(int depth)
            {
                int start = _pos;
                if (++_nodes > _limits.MaxNodes)
                    throw Limit(BJLimitKind.Nodes, "More than " + _limits.MaxNodes + " values.", start);
                byte type = Take(1, start)[0];
                switch (type)
                {
                    case Null: return default;
                    case False: return BJValue.False;
                    case True: return BJValue.True;
                    case Int8: return BJValue.FromInt64((sbyte)Take(1, start)[0]);
                    case Int16: return BJValue.FromInt64(BinaryPrimitives.ReadInt16LittleEndian(Take(2, start)));
                    case Int32: return BJValue.FromInt64(BinaryPrimitives.ReadInt32LittleEndian(Take(4, start)));
                    case Int64: return BJValue.FromInt64(BinaryPrimitives.ReadInt64LittleEndian(Take(8, start)));
                    case UInt8: return BJValue.FromInt64(Take(1, start)[0]);
                    case UInt16: return BJValue.FromInt64(BinaryPrimitives.ReadUInt16LittleEndian(Take(2, start)));
                    case UInt32: return BJValue.FromInt64(BinaryPrimitives.ReadUInt32LittleEndian(Take(4, start)));
                    case UInt64: return BJValue.FromUInt64(BinaryPrimitives.ReadUInt64LittleEndian(Take(8, start)));
                    case Float32: return BJValue.FromSingle(BitConverter.Int32BitsToSingle(BinaryPrimitives.ReadInt32LittleEndian(Take(4, start))));
                    case Float64: return BJValue.FromDouble(BitConverter.Int64BitsToDouble(BinaryPrimitives.ReadInt64LittleEndian(Take(8, start))));
                    case String: return BJValue.FromString(ReadText(start));
                    case Binary:
                    {
                        int length = ReadLength(_limits.MaxBinaryBytes, BJLimitKind.BinaryBytes, "Binary", start);
                        return BJValue.FromBinaryNoCopy(Take(length, start).ToArray());
                    }
                    case Array:
                    {
                        CheckDepth(depth, start);
                        int count = ReadCount(1, start);
                        var array = new BJArray(count);
                        for (int i = 0; i < count; i++)
                            array.AddUnchecked(ReadValue(depth + 1));
                        return BJValue.FromArray(array);
                    }
                    case Object:
                    {
                        CheckDepth(depth, start);
                        // Each field takes at least 5 bytes (Int32 key length + type byte).
                        int count = ReadCount(5, start);
                        var obj = new BJObject(count);
                        for (int i = 0; i < count; i++)
                        {
                            string key = ReadText(_pos);
                            var value = ReadValue(depth + 1);
                            if (!obj.TryAdd(key, value))
                            {
                                obj.Set(key, value);
                                DuplicateKeys++;
                            }
                        }
                        return BJValue.FromObject(obj);
                    }
                    default:
                        throw new BJFormatException(BJErrorCode.BadTag, "Unknown legacy type 0x" + type.ToString("X2") + ".", start);
                }
            }

            private void CheckDepth(int depth, int at)
            {
                if (depth > _limits.MaxDepth)
                    throw Limit(BJLimitKind.Depth, "Nesting deeper than " + _limits.MaxDepth + ".", at);
            }

            private string ReadText(int at)
            {
                int length = ReadLength(_limits.MaxStringBytes, BJLimitKind.StringBytes, "String", at);
                if (length == 0)
                    return string.Empty;
                var text = BJUtf8.TryDecode(_data.Slice(_pos, length), _limits.ValidateUtf8);
                if (text is null)
                    throw new BJFormatException(BJErrorCode.InvalidUtf8, "Invalid UTF-8 in a legacy string.", _pos);
                _pos += length;
                return text;
            }

            private int ReadLength(int max, BJLimitKind kind, string what, int at)
            {
                int length = BinaryPrimitives.ReadInt32LittleEndian(Take(4, at));
                if (length <= 0)
                    return 0;
                if (length > max)
                    throw Limit(kind, what + " of " + length + " bytes, the limit is " + max + ".", at);
                if (length > _data.Length - _pos)
                    throw new BJFormatException(BJErrorCode.Truncated, what + " of " + length + " bytes, only " + (_data.Length - _pos) + " left.", at);
                return length;
            }

            private int ReadCount(int minBytesPerEntry, int at)
            {
                int count = BinaryPrimitives.ReadInt32LittleEndian(Take(4, at));
                if (count <= 0)
                    return 0;
                if (count > _limits.MaxContainerCount)
                    throw Limit(BJLimitKind.ContainerCount, count + " entries, the limit is " + _limits.MaxContainerCount + ".", at);
                if ((long)count * minBytesPerEntry > _data.Length - _pos)
                    throw new BJFormatException(BJErrorCode.Truncated, count + " entries declared, only " + (_data.Length - _pos) + " bytes left.", at);
                return count;
            }

            private ReadOnlySpan<byte> Take(int size, int at)
            {
                if (_data.Length - _pos < size)
                    throw new BJFormatException(BJErrorCode.Truncated, "Legacy value cut by the end of the data.", at);
                var span = _data.Slice(_pos, size);
                _pos += size;
                return span;
            }

            private static BJFormatException Limit(BJLimitKind kind, string detail, int at) =>
                new BJFormatException(BJErrorCode.LimitExceeded, detail, at, "", kind);
        }

        private static void ExportValue(BJBuffer b, in BJValue value, int depth)
        {
            switch (value.Type)
            {
                case BJType.Null:
                    b.WriteByte(Null);
                    return;
                case BJType.Bool:
                    b.WriteByte(value.Bits != 0 ? True : False);
                    return;
                case BJType.Integer:
                {
                    long v = value.Bits;
                    if (value.NumberKind == BJNumberKind.UInt64)
                        WriteFixed(b, UInt64, v, 8);
                    else if (v >= int.MinValue && v <= int.MaxValue)
                        WriteFixed(b, Int32, v, 4);
                    else
                        WriteFixed(b, Int64, v, 8);
                    return;
                }
                case BJType.Float:
                    if (value.NumberKind == BJNumberKind.Float32)
                        WriteFixed(b, Float32, value.Bits, 4);
                    else
                        WriteFixed(b, Float64, value.Bits, 8);
                    return;
                case BJType.Timestamp:
                    WriteFixed(b, Int64, value.Bits, 8);
                    return;
                case BJType.String:
                    b.WriteByte(String);
                    WriteText(b, (string)value.Reference!);
                    return;
                case BJType.Guid:
                    b.WriteByte(String);
                    WriteText(b, ((Guid)value.Reference!).ToString("D"));
                    return;
                case BJType.Binary:
                {
                    var bytes = (byte[])value.Reference!;
                    b.WriteByte(Binary);
                    WriteInt32(b, bytes.Length);
                    var span = b.GetSpan(bytes.Length);
                    bytes.CopyTo(span);
                    b.Advance(bytes.Length);
                    return;
                }
                case BJType.Array:
                {
                    BJValueComparer.CheckDepth(depth);
                    var array = (BJArray)value.Reference!;
                    b.WriteByte(Array);
                    WriteInt32(b, array.Count);
                    for (int i = 0; i < array.Count; i++)
                        ExportValue(b, array[i], depth + 1);
                    return;
                }
                case BJType.Object:
                {
                    BJValueComparer.CheckDepth(depth);
                    var obj = (BJObject)value.Reference!;
                    b.WriteByte(Object);
                    WriteInt32(b, obj.Count);
                    for (int i = 0; i < obj.Count; i++)
                    {
                        WriteText(b, obj.KeyAt(i));
                        ExportValue(b, obj.ValueAt(i), depth + 1);
                    }
                    return;
                }
                case BJType.TypedArray:
                    ExportValue(b, BJValue.FromArray(((BJTypedArray)value.Reference!).ToArray()), depth);
                    return;
                case BJType.Struct:
                {
                    var s = (BJStruct)value.Reference!;
                    if (s.Type != null)
                        ExportValue(b, BJValue.FromObject(s.ToObject()), depth);
                    else
                        ExportValue(b, BJValue.FromBinary(s.Data), depth);
                    return;
                }
                case BJType.Block:
                {
                    var block = (BJBlock)value.Reference!;
                    if (block.Type != null)
                        ExportValue(b, BJValue.FromArray(block.ToObjects()), depth);
                    else
                        ExportValue(b, BJValue.FromBinary(block.Data), depth);
                    return;
                }
                default:
                {
                    // A payload may hold another extension: each one counts as ExtensionDepthCost levels, so a crafted
                    // chain stops long before the stack overflows.
                    BJValueComparer.CheckDepth(depth);
                    var e = (BJExtension)value.Reference!;
                    BJValue payload = default;
                    bool asValue = false;
                    if (e.Type != null && e.Type.PayloadIsValue)
                    {
                        try
                        {
                            payload = e.PayloadAsValue();
                            asValue = true;
                        }
                        catch (BJFormatException)
                        {
                        }
                    }
                    ExportValue(b, asValue ? payload : BJValue.FromBinary(e.Payload), depth + BJValueComparer.ExtensionDepthCost);
                    return;
                }
            }
        }

        private static void WriteFixed(BJBuffer b, byte type, long bits, int size)
        {
            var span = b.GetSpan(1 + size);
            span[0] = type;
            if (size == 4)
                BinaryPrimitives.WriteInt32LittleEndian(span.Slice(1), (int)bits);
            else
                BinaryPrimitives.WriteInt64LittleEndian(span.Slice(1), bits);
            b.Advance(1 + size);
        }

        private static void WriteInt32(BJBuffer b, int value)
        {
            BinaryPrimitives.WriteInt32LittleEndian(b.GetSpan(4), value);
            b.Advance(4);
        }

        private static void WriteText(BJBuffer b, string text)
        {
            int count = text.Length == 0 ? 0 : BJUtf8.GetByteCount(text);
            WriteInt32(b, count);
            if (count == 0)
                return;
            var span = b.GetSpan(count);
            Encoding.UTF8.GetBytes(text.AsSpan(), span);
            b.Advance(count);
        }
    }
}
