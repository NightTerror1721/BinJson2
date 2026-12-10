#nullable enable

namespace BinJson2
{
    /// <summary>
    /// Stable code of every data error (spec/FORMAT.md, section 12). Applications decide what to do, and which
    /// translated text to show, from the code; never from the message.
    /// </summary>
    public enum BJErrorCode
    {
        None = 0,
        Truncated,
        BadMagic,
        UnsupportedContainerVersion,
        UnknownFlags,
        ReservedNotZero,
        LengthMismatch,
        HashMismatch,
        HmacMismatch,
        HmacKeyRequired,
        DecompressionFailed,
        KindMismatch,
        BadTag,
        ReservedTag,
        VarintOverflow,
        InvalidUtf8,
        KeyIndexOutOfRange,
        DuplicateKeyDefinition,
        DuplicateKey,
        StringIndexOutOfRange,
        BadElementType,
        TypedArrayLengthMismatch,
        UnknownType,
        CustomTypeMismatch,
        StructSizeMismatch,
        BadSection,
        LimitExceeded,
        TrailingBytes,
        TypeMismatch,
        NumberOutOfRange,
        JsonSyntax,
        LegacyFormat,
    }

    /// <summary>Which limit of <see cref="BJReadLimits"/> a <see cref="BJErrorCode.LimitExceeded"/> refers to.</summary>
    public enum BJLimitKind
    {
        None = 0,
        DecodedBytes,
        Depth,
        StringBytes,
        BinaryBytes,
        ContainerCount,
        Keys,
        Strings,
        Nodes,
        Sections,
    }
}
