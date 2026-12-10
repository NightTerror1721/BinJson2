#nullable enable

using System;
using System.Globalization;
using System.IO;

namespace BinJson2
{
    /// <summary>
    /// JSON text for BinJson 2 values (spec/FORMAT.md, section 13): for humans, diffs and hand-written packs.
    /// Integers stay integers, floats keep their precision, and binary, guids and timestamps use <c>{"$…":…}</c> forms,
    /// so a value converted to JSON and back is equal to the original.
    /// </summary>
    public static class BJJson
    {
        public static string Serialize(in BJValue value, BJJsonOptions? options = null)
        {
            var sw = new StringWriter(CultureInfo.InvariantCulture);
            Serialize(value, sw, options);
            return sw.ToString();
        }

        public static string Serialize(BJObject value, BJJsonOptions? options = null) => Serialize(BJValue.FromObject(value), options);

        public static string Serialize(BJArray value, BJJsonOptions? options = null) => Serialize(BJValue.FromArray(value), options);

        public static void Serialize(in BJValue value, TextWriter output, BJJsonOptions? options = null)
        {
            if (output is null) throw new ArgumentNullException(nameof(output));
            new BJJsonWriter(output, options ?? BJJsonOptions.Default).Write(value, 0);
        }

        /// <summary>Parses JSON text. Bad text throws <see cref="BJFormatException"/> (JsonSyntax, or LimitExceeded) with line and column.</summary>
        public static BJValue Parse(string text, in BJReadLimits limits = default, BJJsonOptions? options = null)
        {
            if (text is null) throw new ArgumentNullException(nameof(text));
            return Parse(text.AsSpan(), limits, options);
        }

        public static BJValue Parse(ReadOnlySpan<char> text, in BJReadLimits limits = default, BJJsonOptions? options = null) =>
            new BJJsonParser(text, limits, options ?? BJJsonOptions.Default).ParseDocument();

        public static bool TryParse(string text, out BJValue value, out BJFormatException? error, in BJReadLimits limits = default, BJJsonOptions? options = null)
        {
            try
            {
                value = Parse(text, limits, options);
                error = null;
                return true;
            }
            catch (BJFormatException e)
            {
                value = default;
                error = e;
                return false;
            }
        }
    }
}
