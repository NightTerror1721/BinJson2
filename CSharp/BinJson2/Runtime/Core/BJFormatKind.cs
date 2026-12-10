#nullable enable

namespace BinJson2
{
    /// <summary>What the first bytes of a file say it is (<see cref="BJContainer.Detect"/>, <see cref="BJFile.Detect"/>).</summary>
    public enum BJFormatKind
    {
        /// <summary>Empty, or neither a container nor a legacy v1 value.</summary>
        Unknown = 0,
        /// <summary>Legacy BinJson v1: the first byte is a v1 type tag (00…10).</summary>
        LegacyV1,
        /// <summary>A BinJson 2 container: the file starts with "BJ2\0".</summary>
        Container,
    }
}
