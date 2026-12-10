#nullable enable

using System;
using System.Buffers.Binary;

namespace BinJson2
{
    /// <summary>
    /// Kind of content of a container: four ASCII bytes at offset 8 of the header, chosen by the application
    /// (the game defines its own, such as <c>RQSV</c> or <c>RQPK</c>). <see cref="None"/> is four zero bytes.
    /// </summary>
    public readonly struct BJFourCC : IEquatable<BJFourCC>
    {
        /// <summary>The four bytes as a little-endian u32, the way they are stored (the first character is the low byte).</summary>
        public readonly uint Value;

        public BJFourCC(uint value) => Value = value;

        /// <summary>From exactly four printable ASCII characters (0x20…0x7E).</summary>
        public BJFourCC(string text)
        {
            if (text is null)
                throw new ArgumentNullException(nameof(text));
            if (text.Length != 4)
                throw new ArgumentException("A FourCC has exactly 4 characters: \"" + text + "\".", nameof(text));
            uint v = 0;
            for (int i = 0; i < 4; i++)
            {
                char c = text[i];
                if (c < 0x20 || c > 0x7E)
                    throw new ArgumentException("A FourCC uses printable ASCII only: \"" + text + "\".", nameof(text));
                v |= (uint)c << (8 * i);
            }
            Value = v;
        }

        public static BJFourCC None => default;

        public bool IsNone => Value == 0;

        internal static BJFourCC Read(ReadOnlySpan<byte> four) => new BJFourCC(BinaryPrimitives.ReadUInt32LittleEndian(four));

        internal void Write(Span<byte> four) => BinaryPrimitives.WriteUInt32LittleEndian(four, Value);

        public bool Equals(BJFourCC other) => Value == other.Value;
        public override bool Equals(object? obj) => obj is BJFourCC other && Equals(other);
        public override int GetHashCode() => (int)Value;
        public static bool operator ==(BJFourCC a, BJFourCC b) => a.Value == b.Value;
        public static bool operator !=(BJFourCC a, BJFourCC b) => a.Value != b.Value;

        /// <summary>The four characters, with non-printable bytes as <c>\xNN</c>; "none" for <see cref="None"/>.</summary>
        public override string ToString()
        {
            if (Value == 0)
                return "none";
            var chars = new char[16];
            int n = 0;
            for (int i = 0; i < 4; i++)
            {
                byte b = (byte)(Value >> (8 * i));
                if (b >= 0x20 && b <= 0x7E)
                {
                    chars[n++] = (char)b;
                }
                else
                {
                    chars[n++] = '\\';
                    chars[n++] = 'x';
                    chars[n++] = "0123456789ABCDEF"[b >> 4];
                    chars[n++] = "0123456789ABCDEF"[b & 15];
                }
            }
            return new string(chars, 0, n);
        }
    }
}
