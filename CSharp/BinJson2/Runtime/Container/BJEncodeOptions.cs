#nullable enable

using System;
using System.IO.Compression;

namespace BinJson2
{
    /// <summary>Whether <see cref="BJContainer"/> compresses the body.</summary>
    public enum BJCompression
    {
        /// <summary>Never compress.</summary>
        None = 0,
        /// <summary>Always store raw Deflate.</summary>
        Deflate,
        /// <summary>Compress bodies over 4 KiB, and keep the result only when it saves at least 10 %.</summary>
        Auto,
    }

    /// <summary>What to write in the container around a body (spec/FORMAT.md, section 9).</summary>
    public readonly struct BJEncodeOptions
    {
        /// <summary>Bodies up to this size are never compressed by <see cref="BJCompression.Auto"/>.</summary>
        public const int AutoMinBytes = 4096;

        public BJEncodeOptions(BJFourCC kind, uint contentVersion, BJCompression compression = BJCompression.Auto,
            CompressionLevel level = CompressionLevel.Optimal, BJIntegrityKey? key = null)
        {
            if (compression < BJCompression.None || compression > BJCompression.Auto)
                throw new ArgumentOutOfRangeException(nameof(compression));
            Kind = kind;
            ContentVersion = contentVersion;
            Compression = compression;
            Level = level;
            Key = key;
        }

        public BJFourCC Kind { get; }
        public uint ContentVersion { get; }
        public BJCompression Compression { get; }
        public CompressionLevel Level { get; }
        /// <summary>When set, the file gets an HMAC-SHA256 and readers need the same key.</summary>
        public BJIntegrityKey? Key { get; }

        public BJEncodeOptions WithCompression(BJCompression compression, CompressionLevel level = CompressionLevel.Optimal) =>
            new BJEncodeOptions(Kind, ContentVersion, compression, level, Key);

        public BJEncodeOptions WithKey(BJIntegrityKey? key) => new BJEncodeOptions(Kind, ContentVersion, Compression, Level, key);
    }

    /// <summary>Index of one section inside the decoded body of a <see cref="BJDocument"/>.</summary>
    public readonly struct BJSectionInfo
    {
        internal BJSectionInfo(string name, uint version, int offset, int length)
        {
            Name = name;
            Version = version;
            Offset = offset;
            Length = length;
        }

        public string Name { get; }
        /// <summary>Version of the section's own content, chosen by the application.</summary>
        public uint Version { get; }
        /// <summary>Offset of the section value in the decoded body.</summary>
        public int Offset { get; }
        /// <summary>Bytes of the section value.</summary>
        public int Length { get; }

        public override string ToString() => Name + " v" + Version + " (" + Length + " bytes at " + Offset + ")";
    }
}
