#nullable enable

using System;

namespace BinJson2
{
    /// <summary>The xxHash64 the container uses, for applications that need the same checksum outside a container.</summary>
    public static class BJHash
    {
        /// <summary>xxHash64 (XXH64) of <paramref name="data"/>.</summary>
        public static ulong XxHash64(ReadOnlySpan<byte> data, ulong seed = 0) => BinJson2.XxHash64.Hash(data, seed);
    }
}
