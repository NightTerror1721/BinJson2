#nullable enable

namespace BinJson2
{
    /// <summary>What to do with NaN and infinities, which JSON cannot represent.</summary>
    public enum BJNonFinite : byte
    {
        /// <summary>Serializing throws <see cref="System.InvalidOperationException"/>.</summary>
        Throw = 0,
        /// <summary>Written as the strings "NaN", "Infinity" and "-Infinity" (read back as strings).</summary>
        AsString,
        /// <summary>Written as null.</summary>
        AsNull,
    }

    /// <summary>How <see cref="BJJson"/> writes and what it tolerates when reading. Immutable.</summary>
    public sealed class BJJsonOptions
    {
        private static readonly BJJsonOptions s_default = new BJJsonOptions();

        /// <param name="indent">Spaces per level; 0 writes compact JSON on one line.</param>
        /// <param name="taggedExtendedTypes">Write binary, guids, timestamps and ambiguous 64-bit floats as <c>{"$…":…}</c> so they read back with their type. Off: plain strings and numbers (lossy).</param>
        /// <param name="nonFinite">NaN and infinities.</param>
        /// <param name="allowComments">Accept <c>//</c> and <c>/* */</c> comments when reading.</param>
        /// <param name="allowTrailingCommas">Accept a comma before <c>]</c> or <c>}</c> when reading.</param>
        /// <param name="types">Registered types: written as <c>{"$name":…}</c> with their fields, and read back from that form. It is sealed here.</param>
        public BJJsonOptions(int indent = 0, bool taggedExtendedTypes = true, BJNonFinite nonFinite = BJNonFinite.Throw,
            bool allowComments = true, bool allowTrailingCommas = true, BJTypeRegistry? types = null)
        {
            if (indent < 0 || indent > 16) throw new System.ArgumentOutOfRangeException(nameof(indent));
            Types = types?.Seal();
            Indent = indent;
            TaggedExtendedTypes = taggedExtendedTypes;
            NonFinite = nonFinite;
            AllowComments = allowComments;
            AllowTrailingCommas = allowTrailingCommas;
        }

        /// <summary>Compact, tagged, NaN throws, comments and trailing commas accepted.</summary>
        public static BJJsonOptions Default => s_default;

        public int Indent { get; }
        public bool TaggedExtendedTypes { get; }
        public BJNonFinite NonFinite { get; }
        public bool AllowComments { get; }
        public bool AllowTrailingCommas { get; }

        /// <summary>Registered types known by name in JSON, or null (then every struct, block and extension uses the raw forms).</summary>
        public BJTypeRegistry? Types { get; }
    }
}
