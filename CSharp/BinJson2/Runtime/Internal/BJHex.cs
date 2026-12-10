#nullable enable

using System;
using System.Text;

namespace BinJson2
{
    /// <summary>Lower-case hexadecimal, for diagnostics and the self-test.</summary>
    internal static class BJHex
    {
        private const string Digits = "0123456789abcdef";

        public static byte[] Decode(string hex)
        {
            if ((hex.Length & 1) != 0)
                throw new FormatException("Odd number of hex digits.");
            var bytes = new byte[hex.Length / 2];
            for (int i = 0; i < bytes.Length; i++)
                bytes[i] = (byte)((Nibble(hex[2 * i]) << 4) | Nibble(hex[2 * i + 1]));
            return bytes;
        }

        public static void Append(StringBuilder sb, ReadOnlySpan<byte> bytes)
        {
            foreach (byte b in bytes)
                sb.Append(Digits[b >> 4]).Append(Digits[b & 15]);
        }

        public static string Encode(ReadOnlySpan<byte> bytes)
        {
            var sb = new StringBuilder(bytes.Length * 2);
            Append(sb, bytes);
            return sb.ToString();
        }

        private static int Nibble(char c)
        {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            throw new FormatException("Invalid hex digit '" + c + "'.");
        }
    }
}
