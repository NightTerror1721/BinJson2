#nullable enable

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text;

namespace BinJson2.Tests
{
    /// <summary>Raw JSON number text, so that 64-bit integers and float literals keep every digit.</summary>
    public sealed class JsonNumber
    {
        public JsonNumber(string text) => Text = text;
        public string Text { get; }
        public long AsLong => long.Parse(Text, CultureInfo.InvariantCulture);
        public double AsDouble => double.Parse(Text, NumberStyles.Float, CultureInfo.InvariantCulture);
        public override string ToString() => Text;
    }

    /// <summary>
    /// Minimal JSON parser for the vector files (Unity's .NET profile has no System.Text.Json). Objects are ordered
    /// lists of pairs, arrays are lists, numbers are <see cref="JsonNumber"/>.
    /// </summary>
    public static class TestJson
    {
        public static object? Parse(string text)
        {
            int pos = 0;
            var value = ParseValue(text, ref pos);
            SkipWhite(text, ref pos);
            if (pos != text.Length)
                throw new FormatException("Trailing JSON at " + pos);
            return value;
        }

        public static object? Get(object? obj, string key)
        {
            foreach (var pair in (List<KeyValuePair<string, object?>>)obj!)
            {
                if (pair.Key == key)
                    return pair.Value;
            }
            return null;
        }

        private static object? ParseValue(string s, ref int pos)
        {
            SkipWhite(s, ref pos);
            char c = s[pos];
            switch (c)
            {
                case '{':
                {
                    pos++;
                    var list = new List<KeyValuePair<string, object?>>();
                    SkipWhite(s, ref pos);
                    if (s[pos] == '}')
                    {
                        pos++;
                        return list;
                    }
                    while (true)
                    {
                        SkipWhite(s, ref pos);
                        string key = ParseString(s, ref pos);
                        SkipWhite(s, ref pos);
                        Expect(s, ref pos, ':');
                        list.Add(new KeyValuePair<string, object?>(key, ParseValue(s, ref pos)));
                        SkipWhite(s, ref pos);
                        if (s[pos] == ',')
                        {
                            pos++;
                            continue;
                        }
                        Expect(s, ref pos, '}');
                        return list;
                    }
                }
                case '[':
                {
                    pos++;
                    var list = new List<object?>();
                    SkipWhite(s, ref pos);
                    if (s[pos] == ']')
                    {
                        pos++;
                        return list;
                    }
                    while (true)
                    {
                        list.Add(ParseValue(s, ref pos));
                        SkipWhite(s, ref pos);
                        if (s[pos] == ',')
                        {
                            pos++;
                            continue;
                        }
                        Expect(s, ref pos, ']');
                        return list;
                    }
                }
                case '"':
                    return ParseString(s, ref pos);
                case 't':
                    pos += 4;
                    return true;
                case 'f':
                    pos += 5;
                    return false;
                case 'n':
                    pos += 4;
                    return null;
                default:
                {
                    int start = pos;
                    while (pos < s.Length && "+-0123456789.eE".IndexOf(s[pos]) >= 0)
                        pos++;
                    if (pos == start)
                        throw new FormatException("Unexpected '" + c + "' at " + pos);
                    return new JsonNumber(s.Substring(start, pos - start));
                }
            }
        }

        private static string ParseString(string s, ref int pos)
        {
            Expect(s, ref pos, '"');
            var sb = new StringBuilder();
            while (true)
            {
                char c = s[pos++];
                if (c == '"')
                    return sb.ToString();
                if (c != '\\')
                {
                    sb.Append(c);
                    continue;
                }
                char e = s[pos++];
                switch (e)
                {
                    case '"': sb.Append('"'); break;
                    case '\\': sb.Append('\\'); break;
                    case '/': sb.Append('/'); break;
                    case 'b': sb.Append('\b'); break;
                    case 'f': sb.Append('\f'); break;
                    case 'n': sb.Append('\n'); break;
                    case 'r': sb.Append('\r'); break;
                    case 't': sb.Append('\t'); break;
                    case 'u':
                        sb.Append((char)int.Parse(s.Substring(pos, 4), NumberStyles.HexNumber, CultureInfo.InvariantCulture));
                        pos += 4;
                        break;
                    default: throw new FormatException("Bad escape at " + pos);
                }
            }
        }

        private static void SkipWhite(string s, ref int pos)
        {
            while (pos < s.Length && char.IsWhiteSpace(s[pos]))
                pos++;
        }

        private static void Expect(string s, ref int pos, char c)
        {
            if (s[pos] != c)
                throw new FormatException("Expected '" + c + "' at " + pos);
            pos++;
        }
    }
}
