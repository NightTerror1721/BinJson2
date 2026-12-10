#nullable enable

using System;
using System.Buffers.Binary;

namespace BinJson2
{
    /// <summary>Flags of the container header (spec/FORMAT.md, section 9.1).</summary>
    [Flags]
    public enum BJHeaderFlags : byte
    {
        None = 0,
        /// <summary>The stored body is raw Deflate of the decoded body.</summary>
        Deflate = 1,
        /// <summary>A 32-byte HMAC-SHA256 follows the header.</summary>
        Hmac = 2,
        /// <summary>The decoded body is a list of named sections instead of one value.</summary>
        Sections = 4,
    }

    /// <summary>The 32-byte container header, parsed (spec/FORMAT.md, section 9.1).</summary>
    public readonly struct BJHeader
    {
        public const int Size = 32;
        public const int MacSize = 32;

        internal const BJHeaderFlags KnownFlags = BJHeaderFlags.Deflate | BJHeaderFlags.Hmac | BJHeaderFlags.Sections;

        public BJHeader(byte containerVersion, BJHeaderFlags flags, BJFourCC kind, uint contentVersion, uint storedLength,
            uint decodedLength, ulong hash)
        {
            ContainerVersion = containerVersion;
            Flags = flags;
            Kind = kind;
            ContentVersion = contentVersion;
            StoredLength = storedLength;
            DecodedLength = decodedLength;
            Hash = hash;
        }

        public byte ContainerVersion { get; }
        public BJHeaderFlags Flags { get; }
        public BJFourCC Kind { get; }
        public uint ContentVersion { get; }
        /// <summary>Bytes of body in the file, after the header and the MAC.</summary>
        public uint StoredLength { get; }
        /// <summary>Bytes of body once decompressed (equal to <see cref="StoredLength"/> without Deflate).</summary>
        public uint DecodedLength { get; }
        /// <summary>xxHash64 (seed 0) of header bytes 0…23 followed by the stored body.</summary>
        public ulong Hash { get; }

        public bool IsCompressed => (Flags & BJHeaderFlags.Deflate) != 0;
        public bool HasMac => (Flags & BJHeaderFlags.Hmac) != 0;
        public bool HasSections => (Flags & BJHeaderFlags.Sections) != 0;

        /// <summary>Offset of the stored body: 32, or 64 with a MAC.</summary>
        public int BodyOffset => HasMac ? Size + MacSize : Size;

        /// <summary>Total file size this header declares.</summary>
        public long FileLength => BodyOffset + (long)StoredLength;

        /// <summary>True when <paramref name="data"/> starts with the magic "BJ2\0".</summary>
        public static bool HasMagic(ReadOnlySpan<byte> data) =>
            data.Length >= 4 && data[0] == 0x42 && data[1] == 0x4A && data[2] == 0x32 && data[3] == 0x00;

        /// <summary>
        /// Parses the first 32 bytes and checks steps 1 and 2 of the verification order (magic, version, flags, reserved
        /// bytes). Lengths, hash and MAC are checked by <see cref="BJContainer"/>.
        /// </summary>
        public static bool TryRead(ReadOnlySpan<byte> data, out BJHeader header, out BJErrorCode error)
        {
            header = default;
            if (data.Length < Size)
            {
                // Magic first, so a 3-byte text file is "not ours" rather than "cut short".
                error = data.Length >= 4 && !HasMagic(data) ? BJErrorCode.BadMagic : BJErrorCode.Truncated;
                return false;
            }
            if (!HasMagic(data))
            {
                error = BJErrorCode.BadMagic;
                return false;
            }
            if (data[4] != BJVersion.Container)
            {
                error = BJErrorCode.UnsupportedContainerVersion;
                return false;
            }
            var flags = (BJHeaderFlags)data[5];
            if ((flags & ~KnownFlags) != 0)
            {
                error = BJErrorCode.UnknownFlags;
                return false;
            }
            if (data[6] != 0 || data[7] != 0)
            {
                error = BJErrorCode.ReservedNotZero;
                return false;
            }
            header = new BJHeader(data[4], flags, BJFourCC.Read(data.Slice(8, 4)),
                BinaryPrimitives.ReadUInt32LittleEndian(data.Slice(12)),
                BinaryPrimitives.ReadUInt32LittleEndian(data.Slice(16)),
                BinaryPrimitives.ReadUInt32LittleEndian(data.Slice(20)),
                BinaryPrimitives.ReadUInt64LittleEndian(data.Slice(24)));
            error = BJErrorCode.None;
            return true;
        }

        /// <summary>Writes the 32 header bytes, hash included, to <paramref name="destination"/>.</summary>
        public void Write(Span<byte> destination)
        {
            if (destination.Length < Size)
                throw new ArgumentException("The header needs " + Size + " bytes.", nameof(destination));
            WriteWithoutHash(destination);
            BinaryPrimitives.WriteUInt64LittleEndian(destination.Slice(24), Hash);
        }

        /// <summary>Bytes 0…23, the part the hash covers.</summary>
        internal void WriteWithoutHash(Span<byte> destination)
        {
            destination[0] = 0x42;
            destination[1] = 0x4A;
            destination[2] = 0x32;
            destination[3] = 0x00;
            destination[4] = ContainerVersion;
            destination[5] = (byte)Flags;
            destination[6] = 0;
            destination[7] = 0;
            Kind.Write(destination.Slice(8, 4));
            BinaryPrimitives.WriteUInt32LittleEndian(destination.Slice(12), ContentVersion);
            BinaryPrimitives.WriteUInt32LittleEndian(destination.Slice(16), StoredLength);
            BinaryPrimitives.WriteUInt32LittleEndian(destination.Slice(20), DecodedLength);
        }

        public override string ToString() =>
            "BJ2 v" + ContainerVersion + " " + Kind + " content v" + ContentVersion + " flags " + Flags +
            " stored " + StoredLength + " decoded " + DecodedLength + " hash " + Hash.ToString("x16");
    }
}
