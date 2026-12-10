#nullable enable

namespace BinJson2
{
    /// <summary>Writes DOM values with a <see cref="BJWriter"/>, always with known counts.</summary>
    internal static class BJDomWriter
    {
        public static void Write(BJWriter w, in BJValue value, int depth)
        {
            switch (value.Type)
            {
                case BJType.Null:
                    w.WriteNull();
                    return;
                case BJType.Bool:
                    w.Write(value.Bits != 0);
                    return;
                case BJType.Integer:
                    if (value.NumberKind == BJNumberKind.UInt64)
                        w.Write(unchecked((ulong)value.Bits));
                    else
                        w.Write(value.Bits);
                    return;
                case BJType.Float:
                    if (value.NumberKind == BJNumberKind.Float32)
                        w.Write(System.BitConverter.Int32BitsToSingle((int)value.Bits));
                    else
                        w.Write(System.BitConverter.Int64BitsToDouble(value.Bits));
                    return;
                case BJType.String:
                    w.Write((string)value.Reference!);
                    return;
                case BJType.Binary:
                    w.WriteBinary((byte[])value.Reference!);
                    return;
                case BJType.Guid:
                    w.Write((System.Guid)value.Reference!);
                    return;
                case BJType.Timestamp:
                    w.WriteTimestamp(value.Bits);
                    return;
                case BJType.Array:
                {
                    BJValueComparer.CheckDepth(depth);
                    var array = (BJArray)value.Reference!;
                    w.BeginArray(array.Count);
                    for (int i = 0; i < array.Count; i++)
                        Write(w, array[i], depth + 1);
                    w.EndArray();
                    return;
                }
                case BJType.Object:
                {
                    BJValueComparer.CheckDepth(depth);
                    var obj = (BJObject)value.Reference!;
                    w.BeginObject(obj.Count);
                    for (int i = 0; i < obj.Count; i++)
                    {
                        w.Key(obj.KeyAt(i));
                        Write(w, obj.ValueAt(i), depth + 1);
                    }
                    w.EndObject();
                    return;
                }
                case BJType.TypedArray:
                    w.WriteTypedArray((BJTypedArray)value.Reference!);
                    return;
                case BJType.Struct:
                    w.WriteStruct((BJStruct)value.Reference!);
                    return;
                case BJType.Block:
                    w.WriteBlock((BJBlock)value.Reference!);
                    return;
                default:
                    w.WriteExtension((BJExtension)value.Reference!);
                    return;
            }
        }
    }
}
