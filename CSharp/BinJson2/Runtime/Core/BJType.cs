#nullable enable

namespace BinJson2
{
    /// <summary>
    /// Logical type of a value. It does not tell encoding details apart (integer widths, short forms):
    /// those belong to the byte stream, not to the value. <see cref="Null"/> is 0.
    /// </summary>
    public enum BJType : byte
    {
        Null = 0,
        Bool,
        Integer,
        Float,
        String,
        Binary,
        Array,
        Object,
        TypedArray,
        Struct,
        Block,
        Extension,
        Guid,
        Timestamp,
    }

    /// <summary>What <see cref="BJReader.Peek"/> finds at the current position.</summary>
    public enum BJToken : byte
    {
        EndOfData = 0,
        Null,
        Bool,
        Integer,
        Float,
        String,
        Binary,
        Array,
        Object,
        TypedArray,
        Struct,
        Block,
        Extension,
        Guid,
        Timestamp,
    }
}
