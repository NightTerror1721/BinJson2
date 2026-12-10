#nullable enable

using System;
using System.Text;

namespace BinJson2
{
    /// <summary>UTF-8 encoders. Strict ones throw on invalid input; readers turn that into <see cref="BJErrorCode.InvalidUtf8"/>.</summary>
    internal static class BJUtf8
    {
        internal static readonly UTF8Encoding Strict = new UTF8Encoding(false, true);
        internal static readonly UTF8Encoding Lenient = new UTF8Encoding(false, false);

        /// <summary>Decodes, or returns null when <paramref name="validate"/> is on and the bytes are not valid UTF-8.</summary>
        public static string? TryDecode(ReadOnlySpan<byte> bytes, bool validate)
        {
            if (bytes.IsEmpty)
                return string.Empty;
            if (!validate)
                return Lenient.GetString(bytes);
            try
            {
                return Strict.GetString(bytes);
            }
            catch (DecoderFallbackException)
            {
                return null;
            }
        }

        /// <summary>True when the bytes are valid UTF-8, without creating a string.</summary>
        public static bool IsValid(ReadOnlySpan<byte> bytes)
        {
            for (int i = 0; i < bytes.Length; i++)
            {
                if (bytes[i] >= 0x80)
                {
                    try
                    {
                        Strict.GetCharCount(bytes.Slice(i));
                        return true;
                    }
                    catch (DecoderFallbackException)
                    {
                        return false;
                    }
                }
            }
            return true;
        }

        /// <summary>Byte count of a string; throws <see cref="ArgumentException"/> for unpaired surrogates.</summary>
        public static int GetByteCount(string value)
        {
            try
            {
                return Strict.GetByteCount(value);
            }
            catch (EncoderFallbackException e)
            {
                throw new ArgumentException("The string is not valid UTF-16 (unpaired surrogate) and cannot be written as UTF-8.", nameof(value), e);
            }
        }

        public static int Encode(string value, Span<byte> dest) => Strict.GetBytes(value.AsSpan(), dest);
    }
}
