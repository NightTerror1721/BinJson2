#nullable enable

using System;
using System.Globalization;
using System.Text;

namespace BinJson2
{
    /// <summary>Byte counts and value counts of a bare value (<see cref="BJDump.Measure"/>), to see where the bytes go.</summary>
    public sealed class BJStats
    {
        private readonly long[] _counts = new long[(int)BJType.Timestamp + 1];

        public long TotalBytes { get; internal set; }

        /// <summary>Values of every type, containers included.</summary>
        public long Values { get; internal set; }

        /// <summary>Deepest nesting (a root scalar is 1).</summary>
        public int MaxDepth { get; internal set; }

        /// <summary>Bytes of object keys (definitions and references).</summary>
        public long KeyBytes { get; internal set; }
        public long KeyDefinitions { get; internal set; }
        public long KeyReferences { get; internal set; }

        /// <summary>Bytes of string values, tags included.</summary>
        public long StringBytes { get; internal set; }
        /// <summary>String values written as interned definitions (tag 0A) and references (tag 09).</summary>
        public long StringDefinitions { get; internal set; }
        public long StringReferences { get; internal set; }

        /// <summary>Bytes of integers and floats.</summary>
        public long NumberBytes { get; internal set; }

        /// <summary>Bytes of array and object headers (tag and count).</summary>
        public long ContainerBytes { get; internal set; }

        /// <summary>Bytes of binary values.</summary>
        public long BinaryBytes { get; internal set; }

        /// <summary>Bytes of typed arrays.</summary>
        public long TypedArrayBytes { get; internal set; }

        /// <summary>Bytes of structs, blocks and extensions.</summary>
        public long RegisteredBytes { get; internal set; }

        /// <summary>Bytes of null, bools, guids and timestamps.</summary>
        public long OtherBytes { get; internal set; }

        /// <summary>Values of one type.</summary>
        public long Count(BJType type) => (uint)type < (uint)_counts.Length ? _counts[(int)type] : 0;

        internal void Add(BJType type) => _counts[(int)type]++;

        public override string ToString()
        {
            var sb = new StringBuilder();
            sb.Append(TotalBytes).Append(" bytes, ").Append(Values).Append(" values, depth ").Append(MaxDepth).Append('\n');
            Line(sb, "keys", KeyBytes).Append(" (").Append(KeyDefinitions).Append(" defined, ").Append(KeyReferences).Append(" referenced)\n");
            Line(sb, "strings", StringBytes).Append(" (").Append(Count(BJType.String)).Append(", ").Append(StringDefinitions).Append(" interned, ")
                .Append(StringReferences).Append(" references)\n");
            Line(sb, "numbers", NumberBytes).Append(" (").Append(Count(BJType.Integer)).Append(" integers, ").Append(Count(BJType.Float)).Append(" floats)\n");
            Line(sb, "containers", ContainerBytes).Append(" (").Append(Count(BJType.Array)).Append(" arrays, ").Append(Count(BJType.Object)).Append(" objects)\n");
            Line(sb, "binary", BinaryBytes).Append('\n');
            Line(sb, "typed arrays", TypedArrayBytes).Append(" (").Append(Count(BJType.TypedArray)).Append(")\n");
            Line(sb, "registered", RegisteredBytes).Append(" (").Append(Count(BJType.Struct)).Append(" structs, ").Append(Count(BJType.Block))
                .Append(" blocks, ").Append(Count(BJType.Extension)).Append(" extensions)\n");
            Line(sb, "other", OtherBytes).Append(" (null, bool, guid, timestamp)");
            return sb.ToString();
        }

        private StringBuilder Line(StringBuilder sb, string what, long bytes)
        {
            double share = TotalBytes > 0 ? 100.0 * bytes / TotalBytes : 0;
            return sb.Append("  ").Append(what.PadRight(13)).Append(bytes.ToString(CultureInfo.InvariantCulture).PadLeft(10))
                     .Append(" B ").Append(share.ToString("0.0", CultureInfo.InvariantCulture).PadLeft(5)).Append('%');
        }
    }

    /// <summary>
    /// Commented hex dump and statistics of a bare BinJson 2 value, for tools (the editor window of F6) and tests.
    /// Both read with the normal reader, so bad data shows the same error a game read would get.
    /// </summary>
    public static class BJDump
    {
        /// <summary>
        /// One line per value and key: offset, bytes (cut after 16), what it is and its path. Stops after
        /// <paramref name="maxBytes"/> bytes of data; an error ends the dump with an ERROR line instead of throwing.
        /// </summary>
        public static string Annotate(ReadOnlySpan<byte> data, int maxBytes = 65536, in BJReadLimits limits = default, BJTypeRegistry? types = null)
        {
            var sb = new StringBuilder();
            var r = new BJReader(data, limits, types);
            try
            {
                bool stopped = false;
                AnnotateValue(ref r, data, sb, maxBytes, ref stopped);
                if (!stopped && r.Position < data.Length)
                    sb.Append("ERROR TrailingBytes: ").Append(data.Length - r.Position).Append(" bytes after the root value\n");
            }
            catch (BJFormatException e)
            {
                sb.Append("ERROR ").Append(e.Message).Append('\n');
            }
            finally
            {
                r.Dispose();
            }
            return sb.ToString();
        }

        /// <summary>Counts and bytes per category. Bad data throws <see cref="BJFormatException"/>.</summary>
        public static BJStats Measure(ReadOnlySpan<byte> data, in BJReadLimits limits = default, BJTypeRegistry? types = null)
        {
            var stats = new BJStats { TotalBytes = data.Length };
            var r = new BJReader(data, limits, types);
            try
            {
                MeasureValue(ref r, data, stats, 1);
                r.Finish();
            }
            finally
            {
                r.Dispose();
            }
            return stats;
        }

        // ------------------------------------------------------------------ annotate

        private static void AnnotateValue(ref BJReader r, ReadOnlySpan<byte> data, StringBuilder sb, int maxBytes, ref bool stopped)
        {
            if (stopped)
                return;
            int start = (int)r.Position;
            if (start >= maxBytes)
            {
                sb.Append("… ").Append(data.Length - start).Append(" more bytes\n");
                stopped = true;
                return;
            }
            string path = r.CurrentPath;
            byte tag = r.PeekTagByte();
            switch (r.Peek())
            {
                case BJToken.Array:
                {
                    r.BeginArray(out int count);
                    Line(sb, data, start, (int)r.Position, "array[" + count + "]", path, r.Depth - 1);
                    for (int i = 0; i < count && !stopped; i++)
                        AnnotateValue(ref r, data, sb, maxBytes, ref stopped);
                    if (!stopped)
                        r.EndArray();
                    return;
                }
                case BJToken.Object:
                {
                    r.BeginObject(out int count);
                    Line(sb, data, start, (int)r.Position, "object{" + count + "}", path, r.Depth - 1);
                    for (int i = 0; i < count && !stopped; i++)
                    {
                        int keyStart = (int)r.Position;
                        bool definition = keyStart < data.Length && (data[keyStart] & 1) != 0;
                        string key = r.ReadKey();
                        Line(sb, data, keyStart, (int)r.Position, (definition ? "key def " : "key ref ") + Quote(key), "", r.Depth);
                        AnnotateValue(ref r, data, sb, maxBytes, ref stopped);
                    }
                    if (!stopped)
                        r.EndObject();
                    return;
                }
                default:
                {
                    var value = r.ReadValue();
                    Line(sb, data, start, (int)r.Position, Describe(tag, value), path, r.Depth);
                    return;
                }
            }
        }

        private static string Describe(byte tag, in BJValue value)
        {
            string text;
            try
            {
                // Large values get a summary: their JSON would be built whole only to keep 60 characters.
                if (value.IsTypedArray)
                    text = BJElementTypes.NameOf(value.AsTypedArray().ElementType) + "[" + value.AsTypedArray().Count + "]";
                else if (value.IsBlock)
                    text = "type " + value.AsBlock().TypeId + ", " + value.AsBlock().Count + " records of " + value.AsBlock().RecordSize + " bytes";
                else if (value.IsBinary)
                    text = value.AsBinary().Length + " bytes";
                else
                    text = BJJson.Serialize(value, new BJJsonOptions(nonFinite: BJNonFinite.AsString));
            }
            catch (Exception)
            {
                text = value.Type.ToString();
            }
            if (text.Length > 60)
                text = text.Substring(0, 57) + "...";
            string kind;
            switch (tag)
            {
                case BJTag.StringDef: kind = "string def"; break;
                case BJTag.StringRef: kind = "string ref"; break;
                case BJTag.Float32:
                case BJTag.Float32Integral: kind = "float32"; break;
                case BJTag.Float64: kind = "float64"; break;
                default: kind = value.Type.ToString().ToLowerInvariant(); break;
            }
            return kind + " " + text;
        }

        private static void Line(StringBuilder sb, ReadOnlySpan<byte> data, int start, int end, string what, string path, int depth)
        {
            sb.Append(start.ToString("x6", CultureInfo.InvariantCulture)).Append("  ");
            int n = Math.Min(end - start, 16);
            var hex = new StringBuilder(50);
            for (int i = 0; i < n; i++)
                hex.Append(data[start + i].ToString("x2", CultureInfo.InvariantCulture)).Append(' ');
            if (end - start > n)
                hex.Append("…");
            sb.Append(hex.ToString().PadRight(50)).Append(new string(' ', Math.Min(depth, 20) * 2)).Append(what);
            if (path.Length > 0)
                sb.Append("   ").Append(path);
            sb.Append('\n');
        }

        private static string Quote(string key)
        {
            var sb = new StringBuilder(key.Length + 2).Append('"');
            foreach (char c in key)
            {
                if (c == '"' || c == '\\')
                    sb.Append('\\').Append(c);
                else if (c < 0x20)
                    sb.Append("\\u").Append(((int)c).ToString("x4", CultureInfo.InvariantCulture));
                else
                    sb.Append(c);
            }
            return sb.Append('"').ToString();
        }

        // ------------------------------------------------------------------ measure

        private static void MeasureValue(ref BJReader r, ReadOnlySpan<byte> data, BJStats stats, int depth)
        {
            if (depth > stats.MaxDepth)
                stats.MaxDepth = depth;
            stats.Values++;
            int start = (int)r.Position;
            byte tag = r.PeekTagByte();
            var token = r.Peek();
            switch (token)
            {
                case BJToken.Array:
                {
                    r.BeginArray(out int count);
                    stats.Add(BJType.Array);
                    stats.ContainerBytes += r.Position - start;
                    for (int i = 0; i < count; i++)
                        MeasureValue(ref r, data, stats, depth + 1);
                    r.EndArray();
                    return;
                }
                case BJToken.Object:
                {
                    r.BeginObject(out int count);
                    stats.Add(BJType.Object);
                    stats.ContainerBytes += r.Position - start;
                    for (int i = 0; i < count; i++)
                    {
                        int keyStart = (int)r.Position;
                        // A count that overruns the data leaves no key byte; let ReadKey() report Truncated
                        // with the reader's code, offset and path instead of faulting on the index.
                        if (keyStart < data.Length && (data[keyStart] & 1) != 0)
                            stats.KeyDefinitions++;
                        else
                            stats.KeyReferences++;
                        r.ReadKey();
                        stats.KeyBytes += r.Position - keyStart;
                        MeasureValue(ref r, data, stats, depth + 1);
                    }
                    r.EndObject();
                    return;
                }
            }

            r.Skip();
            long size = r.Position - start;
            switch (token)
            {
                case BJToken.Integer:
                    stats.Add(BJType.Integer);
                    stats.NumberBytes += size;
                    break;
                case BJToken.Float:
                    stats.Add(BJType.Float);
                    stats.NumberBytes += size;
                    break;
                case BJToken.String:
                    stats.Add(BJType.String);
                    stats.StringBytes += size;
                    if (tag == BJTag.StringDef)
                        stats.StringDefinitions++;
                    else if (tag == BJTag.StringRef)
                        stats.StringReferences++;
                    break;
                case BJToken.Binary:
                    stats.Add(BJType.Binary);
                    stats.BinaryBytes += size;
                    break;
                case BJToken.TypedArray:
                    stats.Add(BJType.TypedArray);
                    stats.TypedArrayBytes += size;
                    break;
                case BJToken.Struct:
                    stats.Add(BJType.Struct);
                    stats.RegisteredBytes += size;
                    break;
                case BJToken.Block:
                    stats.Add(BJType.Block);
                    stats.RegisteredBytes += size;
                    break;
                case BJToken.Extension:
                    stats.Add(BJType.Extension);
                    stats.RegisteredBytes += size;
                    break;
                case BJToken.Null:
                    stats.Add(BJType.Null);
                    stats.OtherBytes += size;
                    break;
                case BJToken.Bool:
                    stats.Add(BJType.Bool);
                    stats.OtherBytes += size;
                    break;
                case BJToken.Guid:
                    stats.Add(BJType.Guid);
                    stats.OtherBytes += size;
                    break;
                default:
                    stats.Add(BJType.Timestamp);
                    stats.OtherBytes += size;
                    break;
            }
        }
    }
}
