#nullable enable

using System;
using System.Buffers.Binary;

namespace BinJson2
{
    // The DOM reader: one tag check per value and direct decoding of the common tags (ReadValue). It drives the
    // reader itself, so after the first value it skips the state checks of StartValue and ReadKey; the frames are
    // still kept, because error paths are built from them.
    public ref partial struct BJReader
    {
        /// <summary>Reads the value at the current position; the caller has checked that a value may be read here.</summary>
        private BJValue ReadDomValue(BJReadContext ctx)
        {
            int start = _pos;
            if ((uint)start >= (uint)_data.Length)
                throw Error(ctx, BJErrorCode.Truncated, "Expected a value, found the end of the data.", start);
            byte tag = _data[start];
            if (tag >= BJTag.FixIntFirst)
            {
                if (tag <= BJTag.FixIntLast)
                {
                    _pos++;
                    EndScalarAt(ctx, start);
                    return BJValue.FromInt64(tag - BJTag.FixIntFirst);
                }
                if (tag >= BJTag.FixNegFirst)
                {
                    _pos++;
                    EndScalarAt(ctx, start);
                    return BJValue.FromInt64(tag - 256);
                }
                if (tag <= BJTag.FixStrLast)
                {
                    var text = ReadStringBody(ctx, tag);
                    EndScalarAt(ctx, start);
                    return BJValue.FromString(text);
                }
                if (tag <= BJTag.FixArrayLast)
                    return ReadDomArray(ctx, tag, start);
                if (tag <= BJTag.FixObjectLast)
                    return ReadDomObject(ctx, tag, start);
                throw Error(ctx, BJErrorCode.ReservedTag, "Reserved tag 0x" + tag.ToString("X2") + ".", start);
            }

            switch (tag)
            {
                case BJTag.Null:
                    _pos++;
                    EndScalarAt(ctx, start);
                    return default;
                case BJTag.False:
                case BJTag.True:
                    _pos++;
                    EndScalarAt(ctx, start);
                    return BJValue.FromBool(tag == BJTag.True);
                case BJTag.Int:
                {
                    _pos++;
                    long value = BJVarint.UnZigZag(ReadVarint(ctx));
                    EndScalarAt(ctx, start);
                    return BJValue.FromInt64(value);
                }
                case BJTag.UIntBig:
                    return BJValue.FromUInt64(ReadUInt64());
                case BJTag.Float32:
                {
                    float value = BitConverter.Int32BitsToSingle(BinaryPrimitives.ReadInt32LittleEndian(Fixed(ctx, 4)));
                    EndScalarAt(ctx, start);
                    return BJValue.FromSingle(value);
                }
                case BJTag.Float32Integral:
                {
                    _pos++;
                    float value = BJVarint.UnZigZag(ReadVarint(ctx));
                    EndScalarAt(ctx, start);
                    return BJValue.FromSingle(value);
                }
                case BJTag.Float64:
                {
                    double value = BitConverter.Int64BitsToDouble(BinaryPrimitives.ReadInt64LittleEndian(Fixed(ctx, 8)));
                    EndScalarAt(ctx, start);
                    return BJValue.FromDouble(value);
                }
                case BJTag.String:
                case BJTag.StringRef:
                case BJTag.StringDef:
                {
                    var text = ReadStringBody(ctx, tag);
                    EndScalarAt(ctx, start);
                    return BJValue.FromString(text);
                }
                case BJTag.Binary:
                    return BJValue.FromBinaryNoCopy(ReadBinary().ToArray());
                case BJTag.Array:
                    return ReadDomArray(ctx, tag, start);
                case BJTag.Object:
                    return ReadDomObject(ctx, tag, start);
                case BJTag.TypedArray:
                    return BJValue.FromTypedArray(ReadTypedArray());
                case BJTag.Block:
                    return BJValue.FromBlock(ReadBlockValue());
                case BJTag.Struct:
                    return BJValue.FromStruct(ReadStructValue());
                case BJTag.Extension:
                    return BJValue.FromExtension(ReadExtensionValue());
                case BJTag.Guid:
                    return BJValue.FromGuid(ReadGuid());
                case BJTag.Timestamp:
                    return BJValue.FromTimestamp(ReadTimestampUnixMilliseconds());
                default:
                    throw Error(ctx, BJErrorCode.ReservedTag, "Reserved tag 0x" + tag.ToString("X2") + ".", start);
            }
        }

        private BJValue ReadDomArray(BJReadContext ctx, byte tag, int start)
        {
            if (tag == BJTag.FixArrayFirst)
            {
                OpenEmptyContainer(ctx, start);
                return BJValue.FromArray(new BJArray());
            }
            int count = OpenContainer(ctx, false, tag, start);
            var array = new BJArray(count);
            for (int i = 0; i < count; i++)
                array.AddUnchecked(ReadDomValue(ctx));
            CloseDomContainer(ctx, false);
            return BJValue.FromArray(array);
        }

        private BJValue ReadDomObject(BJReadContext ctx, byte tag, int start)
        {
            // Many level objects are empty: no frame and no key set for them.
            if (tag == BJTag.FixObjectFirst)
            {
                OpenEmptyContainer(ctx, start);
                return BJValue.FromObject(new BJObject());
            }
            int count = OpenContainer(ctx, true, tag, start);
            var obj = new BJObject(count);
            int depth = ctx.Depth - 1;
            for (int i = 0; i < count; i++)
            {
                // The reader rejects duplicate keys, so the object can append without looking. The frame is
                // looked up again for every key: nested values may grow the frame array.
                int key = ReadKeyIndexCore(ctx, ref ctx.Frames[depth]);
                obj.AppendUnchecked(ctx.Keys[key], ReadDomValue(ctx));
            }
            CloseDomContainer(ctx, true);
            return BJValue.FromObject(obj);
        }

        /// <summary>An empty fixed-size array or object: the checks of <see cref="OpenContainer"/> and
        /// <see cref="CloseContainer"/> without pushing a frame.</summary>
        private void OpenEmptyContainer(BJReadContext ctx, int start)
        {
            if (ctx.Depth + 1 > ctx.Limits.MaxDepth)
                throw LimitError(ctx, BJLimitKind.Depth, "Nesting deeper than " + ctx.Limits.MaxDepth + ".", start);
            _pos++;
            if (++ctx.Nodes > ctx.Limits.MaxNodes)
                throw LimitError(ctx, BJLimitKind.Nodes, "More than " + ctx.Limits.MaxNodes + " values.", start);
            Consumed(ctx);
        }

        /// <summary><see cref="CloseContainer"/> once every entry has been read.</summary>
        private static void CloseDomContainer(BJReadContext ctx, bool isObject)
        {
            if (isObject)
                ctx.KeySets.Pop();
            ctx.Depth--;
            Consumed(ctx);
        }
    }
}
