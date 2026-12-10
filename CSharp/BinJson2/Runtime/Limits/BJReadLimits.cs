#nullable enable

using System;

namespace BinJson2
{
    /// <summary>
    /// Every limit a reader enforces (spec/FORMAT.md, section 11). Lengths and counts are checked against them, and
    /// against the bytes left, before anything is allocated. <c>default(BJReadLimits)</c> means <see cref="Default"/>.
    /// </summary>
    public readonly struct BJReadLimits
    {
        public BJReadLimits(long maxDecodedBytes, int maxDepth, int maxStringBytes, int maxBinaryBytes, int maxContainerCount,
            int maxKeys, int maxStrings, long maxNodes, int maxSections, bool validateUtf8)
        {
            if (maxDecodedBytes <= 0) throw new ArgumentOutOfRangeException(nameof(maxDecodedBytes));
            if (maxDepth <= 0 || maxDepth > MaxDepthCap) throw new ArgumentOutOfRangeException(nameof(maxDepth), "MaxDepth must be 1 to " + MaxDepthCap + ".");
            if (maxStringBytes < 0) throw new ArgumentOutOfRangeException(nameof(maxStringBytes));
            if (maxBinaryBytes < 0) throw new ArgumentOutOfRangeException(nameof(maxBinaryBytes));
            if (maxContainerCount < 0) throw new ArgumentOutOfRangeException(nameof(maxContainerCount));
            if (maxKeys < 0) throw new ArgumentOutOfRangeException(nameof(maxKeys));
            if (maxStrings < 0) throw new ArgumentOutOfRangeException(nameof(maxStrings));
            if (maxNodes <= 0) throw new ArgumentOutOfRangeException(nameof(maxNodes));
            if (maxSections < 0) throw new ArgumentOutOfRangeException(nameof(maxSections));

            MaxDecodedBytes = maxDecodedBytes;
            MaxDepth = maxDepth;
            MaxStringBytes = maxStringBytes;
            MaxBinaryBytes = maxBinaryBytes;
            MaxContainerCount = maxContainerCount;
            MaxKeys = maxKeys;
            MaxStrings = maxStrings;
            MaxNodes = maxNodes;
            MaxSections = maxSections;
            ValidateUtf8 = validateUtf8;
        }

        private const int MiB = 1024 * 1024;

        /// <summary>Highest MaxDepth accepted: tree readers recurse once per level, and this keeps them far from a stack overflow.</summary>
        public const int MaxDepthCap = 1000;

        /// <summary>Saves: small, written by the game, possibly edited or damaged.</summary>
        public static BJReadLimits Save => new(32L * MiB, 64, 1 * MiB, 8 * MiB, 1 << 20, 65536, 1 << 20, 16L << 20, 256, true);

        /// <summary>Packs and levels from users: bigger, never trusted.</summary>
        public static BJReadLimits Pack => new(64L * MiB, 64, 4 * MiB, 32 * MiB, 1 << 20, 65536, 1 << 20, 16L << 20, 256, true);

        /// <summary>Data shipped with the game (Resources): generous limits, no UTF-8 validation.</summary>
        public static BJReadLimits Trusted => new(256L * MiB, 128, 16 * MiB, 128 * MiB, 4 << 20, 65536, 4 << 20, 64L << 20, 1024, false);

        /// <summary>The same as <see cref="Pack"/>.</summary>
        public static BJReadLimits Default => Pack;

        public long MaxDecodedBytes { get; }
        public int MaxDepth { get; }
        public int MaxStringBytes { get; }
        public int MaxBinaryBytes { get; }
        public int MaxContainerCount { get; }
        public int MaxKeys { get; }
        public int MaxStrings { get; }
        public long MaxNodes { get; }
        public int MaxSections { get; }
        public bool ValidateUtf8 { get; }

        /// <summary>True for <c>default(BJReadLimits)</c>, which readers replace with <see cref="Default"/>.</summary>
        public bool IsUnset => MaxDepth == 0;

        internal BJReadLimits OrDefault() => IsUnset ? Default : this;

        public BJReadLimits WithMaxDecodedBytes(long value) => new(value, MaxDepth, MaxStringBytes, MaxBinaryBytes, MaxContainerCount, MaxKeys, MaxStrings, MaxNodes, MaxSections, ValidateUtf8);
        public BJReadLimits WithMaxDepth(int value) => new(MaxDecodedBytes, value, MaxStringBytes, MaxBinaryBytes, MaxContainerCount, MaxKeys, MaxStrings, MaxNodes, MaxSections, ValidateUtf8);
        public BJReadLimits WithMaxStringBytes(int value) => new(MaxDecodedBytes, MaxDepth, value, MaxBinaryBytes, MaxContainerCount, MaxKeys, MaxStrings, MaxNodes, MaxSections, ValidateUtf8);
        public BJReadLimits WithMaxBinaryBytes(int value) => new(MaxDecodedBytes, MaxDepth, MaxStringBytes, value, MaxContainerCount, MaxKeys, MaxStrings, MaxNodes, MaxSections, ValidateUtf8);
        public BJReadLimits WithMaxContainerCount(int value) => new(MaxDecodedBytes, MaxDepth, MaxStringBytes, MaxBinaryBytes, value, MaxKeys, MaxStrings, MaxNodes, MaxSections, ValidateUtf8);
        public BJReadLimits WithMaxKeys(int value) => new(MaxDecodedBytes, MaxDepth, MaxStringBytes, MaxBinaryBytes, MaxContainerCount, value, MaxStrings, MaxNodes, MaxSections, ValidateUtf8);
        public BJReadLimits WithMaxStrings(int value) => new(MaxDecodedBytes, MaxDepth, MaxStringBytes, MaxBinaryBytes, MaxContainerCount, MaxKeys, value, MaxNodes, MaxSections, ValidateUtf8);
        public BJReadLimits WithMaxNodes(long value) => new(MaxDecodedBytes, MaxDepth, MaxStringBytes, MaxBinaryBytes, MaxContainerCount, MaxKeys, MaxStrings, value, MaxSections, ValidateUtf8);
        public BJReadLimits WithMaxSections(int value) => new(MaxDecodedBytes, MaxDepth, MaxStringBytes, MaxBinaryBytes, MaxContainerCount, MaxKeys, MaxStrings, MaxNodes, value, ValidateUtf8);
        public BJReadLimits WithValidateUtf8(bool value) => new(MaxDecodedBytes, MaxDepth, MaxStringBytes, MaxBinaryBytes, MaxContainerCount, MaxKeys, MaxStrings, MaxNodes, MaxSections, value);
    }
}
