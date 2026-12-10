#nullable enable

using System.Runtime.CompilerServices;

namespace BinJson2
{
    /// <summary>Tag bytes of spec/FORMAT.md, section 3. Constants only: nothing to initialize at run time.</summary>
    internal static class BJTag
    {
        public const byte Null = 0x00;
        public const byte False = 0x01;
        public const byte True = 0x02;
        public const byte Int = 0x03;
        public const byte UIntBig = 0x04;
        public const byte Float32 = 0x05;
        public const byte Float64 = 0x06;
        public const byte Float32Integral = 0x07;
        public const byte String = 0x08;
        public const byte StringRef = 0x09;
        public const byte StringDef = 0x0A;
        public const byte Binary = 0x0B;
        public const byte Array = 0x0C;
        public const byte Object = 0x0D;
        public const byte TypedArray = 0x0E;
        public const byte Block = 0x0F;
        public const byte Struct = 0x10;
        public const byte Extension = 0x11;
        public const byte Guid = 0x12;
        public const byte Timestamp = 0x13;

        public const byte ReservedLowFirst = 0x14;
        public const byte ReservedLowLast = 0x3F;
        public const byte FixIntFirst = 0x40;
        public const byte FixIntLast = 0x7F;
        public const byte FixStrFirst = 0x80;
        public const byte FixStrLast = 0x9F;
        public const byte FixArrayFirst = 0xA0;
        public const byte FixArrayLast = 0xAF;
        public const byte FixObjectFirst = 0xB0;
        public const byte FixObjectLast = 0xBF;
        public const byte ReservedHighFirst = 0xC0;
        public const byte ReservedHighLast = 0xDF;
        public const byte FixNegFirst = 0xE0;

        /// <summary>Longest string whose length fits in the tag.</summary>
        public const int MaxFixStrBytes = 31;
        /// <summary>Most elements or fields whose count fits in the tag.</summary>
        public const int MaxFixContainerCount = 15;
        public const long MaxFixInt = 63;
        public const long MinFixNeg = -32;

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        public static bool IsReserved(byte tag) =>
            (tag >= ReservedLowFirst && tag <= ReservedLowLast) || (tag >= ReservedHighFirst && tag <= ReservedHighLast);
    }

    /// <summary>Element types of typed arrays (spec/FORMAT.md, section 6).</summary>
    public enum BJElementType : byte
    {
        Bool = 0x01,
        Int = 0x02,
        Float32 = 0x03,
        Float64 = 0x04,
        String = 0x05,
        Guid = 0x06,
    }
}
