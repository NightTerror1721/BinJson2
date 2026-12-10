#nullable enable

using System;

namespace BinJson2
{
    /// <summary>Versions of the library and of the format, and the platform check.</summary>
    public static class BJVersion
    {
        /// <summary>Version of this library (semantic versioning).</summary>
        public const string Library = "2.0.0";

        /// <summary>Container version byte written at offset 4 of every file (spec/FORMAT.md, section 9.1).</summary>
        public const byte Container = 1;

        /// <summary>
        /// Throws <see cref="PlatformNotSupportedException"/> on big-endian platforms. The format and the
        /// block/struct copies assume little-endian memory, which every target of the game is.
        /// </summary>
        public static void EnsurePlatform()
        {
            if (!BitConverter.IsLittleEndian)
                throw new PlatformNotSupportedException("BinJson2 requires a little-endian platform.");
        }
    }
}
