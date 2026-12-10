#nullable enable

using System;
using System.Buffers.Binary;
using System.Text;

namespace BinJson2
{
    /// <summary>
    /// Canonical text of a value (the notation of tools/gen_selftest.py), and a value-by-value copy from a
    /// reader to a writer. Used by the self-test and the tests to compare decoders and encoders byte for byte.
    /// </summary>
    internal static class BJCanonical
    {
        /// <summary>
        /// Appends the canonical text of the next value. Typed arrays are <c>ta:&lt;type&gt;[elements]</c>, registered types
        /// their raw form (<c>st:id:hex</c>, <c>bl:id:recordSize:count:hex</c>, <c>ex:id:hex</c>), whether or not the reader knows them.
        /// </summary>
        public static void Dump(ref BJReader r, StringBuilder sb)
        {
            byte tag = r.PeekTagByte();
            switch (r.Peek())
            {
                case BJToken.Null:
                    r.TryReadNull();
                    sb.Append("null");
                    return;
                case BJToken.Bool:
                    sb.Append(r.ReadBool() ? "true" : "false");
                    return;
                case BJToken.Integer:
                    sb.Append("i:");
                    if (tag == BJTag.UIntBig)
                        sb.Append(r.ReadUInt64());
                    else
                        sb.Append(r.ReadInt64());
                    return;
                case BJToken.Float:
                    Span<byte> bits = stackalloc byte[8];
                    if (tag == BJTag.Float64)
                    {
                        BinaryPrimitives.WriteInt64LittleEndian(bits, BitConverter.DoubleToInt64Bits(r.ReadDouble()));
                        sb.Append("d:");
                        BJHex.Append(sb, bits);
                    }
                    else
                    {
                        BinaryPrimitives.WriteInt32LittleEndian(bits, BitConverter.SingleToInt32Bits(r.ReadSingle()));
                        sb.Append("f:");
                        BJHex.Append(sb, bits.Slice(0, 4));
                    }
                    return;
                case BJToken.String:
                    sb.Append("s:");
                    BJHex.Append(sb, Encoding.UTF8.GetBytes(r.ReadString()));
                    return;
                case BJToken.Binary:
                    sb.Append("b:");
                    BJHex.Append(sb, r.ReadBinary());
                    return;
                case BJToken.Guid:
                    sb.Append("g:").Append(r.ReadGuid().ToString("D"));
                    return;
                case BJToken.Timestamp:
                    sb.Append("t:").Append(r.ReadTimestampUnixMilliseconds());
                    return;
                case BJToken.Array:
                {
                    r.BeginArray(out int count);
                    sb.Append('[');
                    for (int i = 0; i < count; i++)
                    {
                        if (i > 0)
                            sb.Append(',');
                        Dump(ref r, sb);
                    }
                    r.EndArray();
                    sb.Append(']');
                    return;
                }
                case BJToken.Object:
                {
                    r.BeginObject(out int count);
                    sb.Append('{');
                    for (int i = 0; i < count; i++)
                    {
                        if (i > 0)
                            sb.Append(',');
                        BJHex.Append(sb, Encoding.UTF8.GetBytes(r.ReadKey()));
                        sb.Append('=');
                        Dump(ref r, sb);
                    }
                    r.EndObject();
                    sb.Append('}');
                    return;
                }
                case BJToken.TypedArray:
                    AppendTypedArray(sb, r.ReadTypedArray());
                    return;
                case BJToken.Struct:
                {
                    var bytes = r.ReadRawStruct(out int id);
                    sb.Append("st:").Append(id).Append(':');
                    BJHex.Append(sb, bytes);
                    return;
                }
                case BJToken.Block:
                {
                    var bytes = r.ReadRawBlock(out int id, out int size, out int count);
                    sb.Append("bl:").Append(id).Append(':').Append(size).Append(':').Append(count).Append(':');
                    BJHex.Append(sb, bytes);
                    return;
                }
                default:
                {
                    var bytes = r.ReadRawExtension(out int id);
                    sb.Append("ex:").Append(id).Append(':');
                    BJHex.Append(sb, bytes);
                    return;
                }
            }
        }

        private static void AppendTypedArray(StringBuilder sb, BJTypedArray array)
        {
            sb.Append("ta:").Append(BJElementTypes.NameOf(array.ElementType)).Append('[');
            Span<byte> bits = stackalloc byte[8];
            for (int i = 0; i < array.Count; i++)
            {
                if (i > 0)
                    sb.Append(',');
                switch (array.ElementType)
                {
                    case BJElementType.Bool:
                        sb.Append(array.AsBoolSpan()[i] ? "true" : "false");
                        break;
                    case BJElementType.Int:
                        sb.Append("i:").Append(array.AsInt64Span()[i]);
                        break;
                    case BJElementType.Float32:
                        BinaryPrimitives.WriteInt32LittleEndian(bits, BitConverter.SingleToInt32Bits(array.AsSingleSpan()[i]));
                        sb.Append("f:");
                        BJHex.Append(sb, bits.Slice(0, 4));
                        break;
                    case BJElementType.Float64:
                        BinaryPrimitives.WriteInt64LittleEndian(bits, BitConverter.DoubleToInt64Bits(array.AsDoubleSpan()[i]));
                        sb.Append("d:");
                        BJHex.Append(sb, bits);
                        break;
                    case BJElementType.String:
                        sb.Append("s:");
                        BJHex.Append(sb, Encoding.UTF8.GetBytes(array.AsStringSpan()[i]));
                        break;
                    default:
                        sb.Append("g:").Append(array.AsGuidSpan()[i].ToString("D"));
                        break;
                }
            }
            sb.Append(']');
        }

        public static string Dump(ReadOnlySpan<byte> data, in BJReadLimits limits, BJTypeRegistry? types = null)
        {
            var r = new BJReader(data, limits, types);
            try
            {
                var sb = new StringBuilder();
                Dump(ref r, sb);
                r.Finish();
                return sb.ToString();
            }
            finally
            {
                r.Dispose();
            }
        }

        /// <summary>Copies the next value. With <paramref name="unknownCounts"/> containers are written with count -1.</summary>
        public static void Transcode(ref BJReader r, BJWriter w, bool unknownCounts)
        {
            byte tag = r.PeekTagByte();
            switch (r.Peek())
            {
                case BJToken.Null:
                    r.TryReadNull();
                    w.WriteNull();
                    return;
                case BJToken.Bool:
                    w.Write(r.ReadBool());
                    return;
                case BJToken.Integer:
                    if (tag == BJTag.UIntBig)
                        w.Write(r.ReadUInt64());
                    else
                        w.Write(r.ReadInt64());
                    return;
                case BJToken.Float:
                    if (tag == BJTag.Float64)
                        w.Write(r.ReadDouble());
                    else
                        w.Write(r.ReadSingle());
                    return;
                case BJToken.String:
                    w.Write(r.ReadString());
                    return;
                case BJToken.Binary:
                    w.WriteBinary(r.ReadBinary());
                    return;
                case BJToken.Guid:
                    w.Write(r.ReadGuid());
                    return;
                case BJToken.Timestamp:
                    w.WriteTimestamp(r.ReadTimestampUnixMilliseconds());
                    return;
                case BJToken.Array:
                {
                    r.BeginArray(out int count);
                    w.BeginArray(unknownCounts ? -1 : count);
                    for (int i = 0; i < count; i++)
                        Transcode(ref r, w, unknownCounts);
                    r.EndArray();
                    w.EndArray();
                    return;
                }
                case BJToken.Object:
                {
                    r.BeginObject(out int count);
                    w.BeginObject(unknownCounts ? -1 : count);
                    for (int i = 0; i < count; i++)
                    {
                        w.Key(r.ReadKey());
                        Transcode(ref r, w, unknownCounts);
                    }
                    r.EndObject();
                    w.EndObject();
                    return;
                }
                default:
                    // Typed arrays and registered types: through the DOM, which keeps them exactly.
                    w.WriteValue(r.ReadValue());
                    return;
            }
        }
    }
}
