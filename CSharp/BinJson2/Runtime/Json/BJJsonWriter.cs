#nullable enable

using System;
using System.Globalization;
using System.IO;

namespace BinJson2
{
    /// <summary>Writes DOM values as JSON text (spec/FORMAT.md, section 13).</summary>
    internal sealed class BJJsonWriter
    {
        private readonly TextWriter _out;
        private readonly BJJsonOptions _options;
        // Extension payloads shown inside extension payloads: untagged ones do not add a JSON level, so they are
        // counted here to bound the recursion of a crafted ext-in-ext chain.
        private int _extensionNesting;
        private string _indent = string.Empty; // spaces reused by NewLine, grown on demand

        public BJJsonWriter(TextWriter output, BJJsonOptions options)
        {
            _out = output;
            _options = options;
        }

        public void Write(in BJValue value, int depth)
        {
            switch (value.Type)
            {
                case BJType.Null:
                    _out.Write("null");
                    return;
                case BJType.Bool:
                    _out.Write(value.Bits != 0 ? "true" : "false");
                    return;
                case BJType.Integer:
                    _out.Write(value.NumberKind == BJNumberKind.UInt64
                        ? unchecked((ulong)value.Bits).ToString(CultureInfo.InvariantCulture)
                        : value.Bits.ToString(CultureInfo.InvariantCulture));
                    return;
                case BJType.Float:
                    if (value.NumberKind == BJNumberKind.Float32)
                        WriteSingle(BitConverter.Int32BitsToSingle((int)value.Bits));
                    else
                        WriteDouble(BitConverter.Int64BitsToDouble(value.Bits));
                    return;
                case BJType.String:
                    WriteString((string)value.Reference!);
                    return;
                case BJType.Binary:
                    WriteTagged("$bin", Convert.ToBase64String((byte[])value.Reference!));
                    return;
                case BJType.Guid:
                    WriteTagged("$guid", ((Guid)value.Reference!).ToString("D"));
                    return;
                case BJType.Timestamp:
                    WriteTimestamp(value.Bits);
                    return;
                case BJType.Array:
                    WriteArray((BJArray)value.Reference!, depth);
                    return;
                case BJType.Object:
                    WriteObject((BJObject)value.Reference!, depth);
                    return;
                case BJType.TypedArray:
                    WriteTypedArray((BJTypedArray)value.Reference!, depth);
                    return;
                case BJType.Struct:
                    WriteStruct((BJStruct)value.Reference!, depth);
                    return;
                case BJType.Block:
                    WriteBlock((BJBlock)value.Reference!, depth);
                    return;
                default:
                    WriteExtension((BJExtension)value.Reference!, depth);
                    return;
            }
        }

        // ------------------------------------------------------------------ typed arrays and registered types

        private void WriteTypedArray(BJTypedArray array, int depth)
        {
            BJValueComparer.CheckDepth(depth);
            bool tagged = _options.TaggedExtendedTypes;
            int inner = depth;
            if (tagged)
            {
                // {"$arr":{"t":"int","v":[…]}}
                OpenTag("$arr", depth);
                _out.Write('{');
                NewLine(depth + 2);
                _out.Write(_options.Indent > 0 ? "\"t\": " : "\"t\":");
                WriteString(BJElementTypes.NameOf(array.ElementType));
                _out.Write(',');
                NewLine(depth + 2);
                _out.Write(_options.Indent > 0 ? "\"v\": " : "\"v\":");
                inner = depth + 2;
            }
            if (array.Count == 0)
            {
                _out.Write("[]");
            }
            else
            {
                _out.Write('[');
                for (int i = 0; i < array.Count; i++)
                {
                    if (i > 0)
                        _out.Write(',');
                    NewLine(inner + 1);
                    WriteElement(array, i);
                }
                NewLine(inner);
                _out.Write(']');
            }
            if (tagged)
            {
                NewLine(depth + 1);
                _out.Write('}');
                CloseTag(depth);
            }
        }

        private void WriteElement(BJTypedArray array, int i)
        {
            switch (array.ElementType)
            {
                case BJElementType.Bool:
                    _out.Write(array.AsBoolSpan()[i] ? "true" : "false");
                    return;
                case BJElementType.Int:
                    _out.Write(array.AsInt64Span()[i].ToString(CultureInfo.InvariantCulture));
                    return;
                case BJElementType.Float32:
                    WriteSingle(array.AsSingleSpan()[i]);
                    return;
                case BJElementType.Float64:
                    WritePlainDouble(array.AsDoubleSpan()[i]);
                    return;
                case BJElementType.String:
                    WriteString(array.AsStringSpan()[i]);
                    return;
                default:
                    WriteString(array.AsGuidSpan()[i].ToString("D"));
                    return;
            }
        }

        private void WriteStruct(BJStruct value, int depth)
        {
            BJValueComparer.CheckDepth(depth);
            var type = KnownStruct(value.Type, value.TypeId, value.Size);
            if (type is null)
            {
                if (!_options.TaggedExtendedTypes)
                {
                    WriteString(Convert.ToBase64String(value.Data.ToArray()));
                    return;
                }
                OpenTag("$struct", depth);
                WriteRawFields(depth + 1, value.TypeId, -1, -1, value.Data);
                CloseTag(depth);
                return;
            }
            if (!_options.TaggedExtendedTypes)
            {
                WriteRecord(type.Layout, value.Data, depth);
                return;
            }
            OpenTag("$" + type.Name, depth);
            WriteRecord(type.Layout, value.Data, depth + 1);
            CloseTag(depth);
        }

        private void WriteBlock(BJBlock value, int depth)
        {
            BJValueComparer.CheckDepth(depth);
            var type = KnownStruct(value.Type, value.TypeId, value.RecordSize);
            if (type is null)
            {
                if (!_options.TaggedExtendedTypes)
                {
                    WriteString(Convert.ToBase64String(value.Data.ToArray()));
                    return;
                }
                OpenTag("$block", depth);
                WriteRawFields(depth + 1, value.TypeId, value.RecordSize, value.RecordSize == 0 ? value.Count : -1, value.Data);
                CloseTag(depth);
                return;
            }
            bool tagged = _options.TaggedExtendedTypes;
            int inner = tagged ? depth + 1 : depth;
            if (tagged)
                OpenTag("$" + type.Name + "[]", depth);
            if (value.Count == 0)
            {
                _out.Write("[]");
            }
            else
            {
                _out.Write('[');
                for (int i = 0; i < value.Count; i++)
                {
                    if (i > 0)
                        _out.Write(',');
                    NewLine(inner + 1);
                    WriteRecord(type.Layout, value.GetRecord(i), inner + 1);
                }
                NewLine(inner);
                _out.Write(']');
            }
            if (tagged)
                CloseTag(depth);
        }

        private void WriteExtension(BJExtension value, int depth)
        {
            BJValueComparer.CheckDepth(depth);
            var type = value.Type;
            if (type is null)
                _options.Types?.TryGetExtension(value.TypeId, out type);
            bool tagged = _options.TaggedExtendedTypes;
            if (type != null)
            {
                if (type.PayloadIsValue)
                {
                    BJValue payload;
                    try
                    {
                        payload = value.PayloadAsValue();
                    }
                    catch (BJFormatException)
                    {
                        payload = default;
                        type = null; // a payload that is not a value: shown raw
                    }
                    if (type != null)
                    {
                        BJValueComparer.CheckDepth(depth + BJValueComparer.ExtensionDepthCost * ++_extensionNesting);
                        try
                        {
                            if (tagged)
                                OpenTag("$" + type.Name, depth);
                            Write(payload, tagged ? depth + 1 : depth);
                            if (tagged)
                                CloseTag(depth);
                        }
                        finally
                        {
                            _extensionNesting--;
                        }
                        return;
                    }
                }
                else
                {
                    if (tagged)
                        OpenTag("$" + type.Name, depth);
                    WriteTagged("$bin", Convert.ToBase64String(value.Payload.ToArray()));
                    if (tagged)
                        CloseTag(depth);
                    return;
                }
            }
            if (!tagged)
            {
                WriteString(Convert.ToBase64String(value.Payload.ToArray()));
                return;
            }
            OpenTag("$ext", depth);
            WriteRawFields(depth + 1, value.TypeId, -1, -1, value.Payload);
            CloseTag(depth);
        }

        /// <summary>The registered struct to show <paramref name="id"/> with: the one it was read with, or the options' one if the size matches.</summary>
        private BJStructType? KnownStruct(BJStructType? type, int id, int size)
        {
            if (type != null)
                return type;
            if (_options.Types != null && _options.Types.TryGetStruct(id, out var known) && known.Size == size)
                return known;
            return null;
        }

        /// <summary>One record as an object of its fields.</summary>
        private void WriteRecord(BJStructLayout layout, ReadOnlySpan<byte> record, int depth)
        {
            _out.Write('{');
            for (int i = 0; i < layout.FieldCount; i++)
            {
                if (i > 0)
                    _out.Write(',');
                NewLine(depth + 1);
                WriteString(layout[i].Name);
                _out.Write(_options.Indent > 0 ? ": " : ":");
                var field = layout.GetField(record, i);
                if (layout[i].Type == BJFieldType.Float64)
                    WritePlainDouble(BitConverter.Int64BitsToDouble(field.Bits));
                else
                    Write(field, depth + 1);
            }
            NewLine(depth);
            _out.Write('}');
        }

        /// <summary>{"id":…,("size":…,)("count":…,)"data":"base64"} of the raw forms.</summary>
        private void WriteRawFields(int depth, int id, int size, int count, ReadOnlySpan<byte> data)
        {
            string colon = _options.Indent > 0 ? ": " : ":";
            _out.Write('{');
            NewLine(depth + 1);
            _out.Write("\"id\"" + colon);
            _out.Write(id.ToString(CultureInfo.InvariantCulture));
            if (size >= 0)
            {
                _out.Write(',');
                NewLine(depth + 1);
                _out.Write("\"size\"" + colon);
                _out.Write(size.ToString(CultureInfo.InvariantCulture));
            }
            if (count >= 0)
            {
                _out.Write(',');
                NewLine(depth + 1);
                _out.Write("\"count\"" + colon);
                _out.Write(count.ToString(CultureInfo.InvariantCulture));
            }
            _out.Write(',');
            NewLine(depth + 1);
            _out.Write("\"data\"" + colon);
            WriteString(Convert.ToBase64String(data.ToArray()));
            NewLine(depth);
            _out.Write('}');
        }

        /// <summary>Writes <c>{"tag":</c>; the value follows at depth + 1.</summary>
        private void OpenTag(string tag, int depth)
        {
            _out.Write('{');
            NewLine(depth + 1);
            WriteString(tag);
            _out.Write(_options.Indent > 0 ? ": " : ":");
        }

        private void CloseTag(int depth)
        {
            NewLine(depth);
            _out.Write('}');
        }

        /// <summary>A 64-bit float where the reader knows it is one (inside $arr and struct fields): no $f64 wrapper.</summary>
        private void WritePlainDouble(double value)
        {
            if (double.IsNaN(value) || double.IsInfinity(value))
            {
                WriteNonFinite(double.IsNaN(value) ? "NaN" : value > 0 ? "Infinity" : "-Infinity");
                return;
            }
            _out.Write(BJJsonNumbers.FormatDouble(value));
        }

        public void WriteArray(BJArray array, int depth)
        {
            BJValueComparer.CheckDepth(depth);
            if (array.Count == 0)
            {
                _out.Write("[]");
                return;
            }
            _out.Write('[');
            for (int i = 0; i < array.Count; i++)
            {
                if (i > 0)
                    _out.Write(',');
                NewLine(depth + 1);
                Write(array[i], depth + 1);
            }
            NewLine(depth);
            _out.Write(']');
        }

        public void WriteObject(BJObject obj, int depth)
        {
            BJValueComparer.CheckDepth(depth);
            if (obj.Count == 0)
            {
                _out.Write("{}");
                return;
            }
            _out.Write('{');
            for (int i = 0; i < obj.Count; i++)
            {
                if (i > 0)
                    _out.Write(',');
                NewLine(depth + 1);
                string key = obj.KeyAt(i);
                // A real key starting with '$' gets one more, so it is never taken for a tagged form.
                WriteString(key.Length > 0 && key[0] == '$' ? "$" + key : key);
                _out.Write(_options.Indent > 0 ? ": " : ":");
                Write(obj.ValueAt(i), depth + 1);
            }
            NewLine(depth);
            _out.Write('}');
        }

        private void NewLine(int depth)
        {
            if (_options.Indent == 0)
                return;
            _out.Write('\n');
            int spaces = depth * _options.Indent;
            if (_indent.Length < spaces)
                _indent = new string(' ', Math.Max(spaces, _indent.Length * 2));
            _out.Write(_indent.AsSpan(0, spaces));
        }

        private void WriteTagged(string tag, string text)
        {
            if (!_options.TaggedExtendedTypes)
            {
                WriteString(text);
                return;
            }
            _out.Write("{\"");
            _out.Write(tag);
            _out.Write(_options.Indent > 0 ? "\": " : "\":");
            WriteString(text);
            _out.Write('}');
        }

        private void WriteTimestamp(long ms)
        {
            if (BJTime.FitsDateTime(ms))
            {
                WriteTagged("$time", BJTime.ToDateTime(ms).ToString("yyyy-MM-dd'T'HH:mm:ss.fff'Z'", CultureInfo.InvariantCulture));
                return;
            }
            // Outside DateTime: milliseconds as a number.
            if (!_options.TaggedExtendedTypes)
            {
                _out.Write(ms.ToString(CultureInfo.InvariantCulture));
                return;
            }
            _out.Write(_options.Indent > 0 ? "{\"$time\": " : "{\"$time\":");
            _out.Write(ms.ToString(CultureInfo.InvariantCulture));
            _out.Write('}');
        }

        private void WriteSingle(float value)
        {
            if (float.IsNaN(value) || float.IsInfinity(value))
            {
                WriteNonFinite(float.IsNaN(value) ? "NaN" : value > 0 ? "Infinity" : "-Infinity");
                return;
            }
            _out.Write(BJJsonNumbers.FormatSingle(value));
        }

        private void WriteDouble(double value)
        {
            if (double.IsNaN(value) || double.IsInfinity(value))
            {
                WriteNonFinite(double.IsNaN(value) ? "NaN" : value > 0 ? "Infinity" : "-Infinity");
                return;
            }
            string text = BJJsonNumbers.FormatDouble(value);
            if (_options.TaggedExtendedTypes && BJJsonNumbers.ReadsAsSingle(value))
            {
                // The text alone would be read back as a 32-bit float.
                _out.Write(_options.Indent > 0 ? "{\"$f64\": " : "{\"$f64\":");
                _out.Write(text);
                _out.Write('}');
                return;
            }
            _out.Write(text);
        }

        private void WriteNonFinite(string name)
        {
            switch (_options.NonFinite)
            {
                case BJNonFinite.AsString:
                    WriteString(name);
                    return;
                case BJNonFinite.AsNull:
                    _out.Write("null");
                    return;
                default:
                    throw new InvalidOperationException(name + " cannot be written as JSON (see BJJsonOptions.NonFinite).");
            }
        }

        private void WriteString(string text)
        {
            _out.Write('"');
            int run = 0;
            for (int i = 0; i < text.Length; i++)
            {
                char c = text[i];
                string? escape = c switch
                {
                    '"' => "\\\"",
                    '\\' => "\\\\",
                    '\n' => "\\n",
                    '\r' => "\\r",
                    '\t' => "\\t",
                    '\b' => "\\b",
                    '\f' => "\\f",
                    _ => c < 0x20 ? "\\u" + ((int)c).ToString("x4", CultureInfo.InvariantCulture) : null,
                };
                if (escape is null)
                    continue;
                if (i > run)
                    _out.Write(text.AsSpan(run, i - run));
                _out.Write(escape);
                run = i + 1;
            }
            if (run < text.Length)
                _out.Write(text.AsSpan(run));
            _out.Write('"');
        }
    }

    /// <summary>Number text rules shared by the JSON writer and parser.</summary>
    internal static class BJJsonNumbers
    {
        /// <summary>Shortest text that reads back to the same float, always with a '.' or an exponent.</summary>
        public static string FormatSingle(float value)
        {
            // Zero by hand: Mono neither prints nor parses the sign of -0 reliably.
            if (value == 0f)
                return BitConverter.SingleToInt32Bits(value) < 0 ? "-0.0" : "0.0";
            string text = value.ToString("R", CultureInfo.InvariantCulture);
            if (!float.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out float back) ||
                BitConverter.SingleToInt32Bits(back) != BitConverter.SingleToInt32Bits(value))
                text = value.ToString("G9", CultureInfo.InvariantCulture);
            return EnsureFloatSyntax(text);
        }

        /// <summary>Shortest text that reads back to the same double, always with a '.' or an exponent.</summary>
        public static string FormatDouble(double value)
        {
            if (value == 0d)
                return BitConverter.DoubleToInt64Bits(value) < 0 ? "-0.0" : "0.0";
            string text = value.ToString("R", CultureInfo.InvariantCulture);
            if (!double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out double back) ||
                BitConverter.DoubleToInt64Bits(back) != BitConverter.DoubleToInt64Bits(value))
                text = value.ToString("G17", CultureInfo.InvariantCulture);
            return EnsureFloatSyntax(text);
        }

        /// <summary>
        /// The float rule of section 13: a number with '.' or exponent whose double value <paramref name="d"/> is exactly
        /// what the shortest text of <c>(float)d</c> reads as, is a 32-bit float.
        /// </summary>
        public static bool ReadsAsSingle(double d)
        {
            float f = (float)d;
            if (float.IsInfinity(f) || float.IsNaN(f))
                return false;
            string text = FormatSingle(f);
            return TryParseDouble(text.AsSpan(), out double back) &&
                   BitConverter.DoubleToInt64Bits(back) == BitConverter.DoubleToInt64Bits(d);
        }

        /// <summary>double.TryParse that keeps the sign of a negative zero (Mono drops it).</summary>
        public static bool TryParseDouble(ReadOnlySpan<char> text, out double value)
        {
            if (!double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out value))
                return false;
            if (value == 0d && text.Length > 0 && text[0] == '-')
                value = -0d;
            return true;
        }

        private static string EnsureFloatSyntax(string text)
        {
            for (int i = 0; i < text.Length; i++)
            {
                char c = text[i];
                if (c == '.' || c == 'E' || c == 'e')
                    return text;
            }
            return text + ".0";
        }
    }
}
