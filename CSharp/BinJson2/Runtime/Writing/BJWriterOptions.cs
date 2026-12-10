#nullable enable

using System;
using System.Buffers;

namespace BinJson2
{
    /// <summary>How a <see cref="BJWriter"/> encodes. Immutable: build one and keep it in a static field.</summary>
    public sealed class BJWriterOptions
    {
        private static readonly BJWriterOptions s_default = new BJWriterOptions();

        /// <param name="internStrings">Write repeated value strings once and refer to them (spec/FORMAT.md, section 5). Best for files that are not compressed.</param>
        /// <param name="internMinBytes">Shortest string, in UTF-8 bytes, that is interned.</param>
        /// <param name="internMaxBytes">Longest string, in UTF-8 bytes, that is interned.</param>
        /// <param name="compactIntegralFloats">Write integral 32-bit floats as tag 07 (canonical; turn off only to compare sizes).</param>
        /// <param name="initialCapacity">First buffer size in bytes.</param>
        /// <param name="maxDepth">Most nested arrays and objects the writer accepts.</param>
        /// <param name="pool">Pool the buffer is rented from; null means <see cref="ArrayPool{T}.Shared"/>.</param>
        /// <param name="types">Registered types for <see cref="BJWriter.WriteStruct{T}(in T)"/>, blocks and extensions; it is sealed here.</param>
        public BJWriterOptions(bool internStrings = false, int internMinBytes = 4, int internMaxBytes = 64,
            bool compactIntegralFloats = true, int initialCapacity = 4096, int maxDepth = 128, ArrayPool<byte>? pool = null,
            BJTypeRegistry? types = null)
        {
            if (internMinBytes < 0) throw new ArgumentOutOfRangeException(nameof(internMinBytes));
            if (internMaxBytes < internMinBytes) throw new ArgumentOutOfRangeException(nameof(internMaxBytes));
            if (initialCapacity < 0) throw new ArgumentOutOfRangeException(nameof(initialCapacity));
            if (maxDepth <= 0) throw new ArgumentOutOfRangeException(nameof(maxDepth));

            InternStrings = internStrings;
            InternMinBytes = internMinBytes;
            InternMaxBytes = internMaxBytes;
            CompactIntegralFloats = compactIntegralFloats;
            InitialCapacity = initialCapacity;
            MaxDepth = maxDepth;
            Pool = pool ?? ArrayPool<byte>.Shared;
            Types = types?.Seal();
        }

        /// <summary>Options of the nested writer of extension payloads: canonical, no interning, small first buffer.</summary>
        internal static BJWriterOptions ForPayload(BJTypeRegistry? types, ArrayPool<byte>? pool) =>
            new BJWriterOptions(initialCapacity: 256, pool: pool, types: types);

        /// <summary>No interning, canonical floats, 4 KB buffer from the shared pool.</summary>
        public static BJWriterOptions Default => s_default;

        public bool InternStrings { get; }
        public int InternMinBytes { get; }
        public int InternMaxBytes { get; }
        public bool CompactIntegralFloats { get; }
        public int InitialCapacity { get; }
        public int MaxDepth { get; }
        public ArrayPool<byte> Pool { get; }

        /// <summary>Registered types, or null (then structs, blocks and extensions can only be written raw or with an explicit type).</summary>
        public BJTypeRegistry? Types { get; }
    }
}
