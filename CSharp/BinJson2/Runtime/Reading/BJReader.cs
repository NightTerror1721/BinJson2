#nullable enable

using System;
using System.Buffers.Binary;
using System.Runtime.CompilerServices;
using System.Text;

namespace BinJson2
{
    /// <summary>
    /// Reads one bare BinJson 2 value, token by token, without building a tree. Every length, count and limit is
    /// checked before anything is allocated; bad data throws <see cref="BJFormatException"/> with its code, offset
    /// and path. Calls out of order throw <see cref="InvalidOperationException"/>.
    /// <para>
    /// Always call <see cref="Dispose"/> (it returns the reader state to a per-thread cache): <c>using var r = …</c>
    /// when the reader stays in one method, or <c>try { Read(ref r); } finally { r.Dispose(); }</c> when it is passed
    /// to other methods, which must take it by <c>ref</c> (a copy would share and corrupt its state). Being a ref
    /// struct it cannot outlive the data or cross an <c>await</c>.
    /// </para>
    /// </summary>
    public ref partial struct BJReader
    {
        private readonly ReadOnlySpan<byte> _data;
        private int _pos;
        private BJReadContext? _ctx;
        private readonly int _version;

        public BJReader(ReadOnlySpan<byte> data) : this(data, default(BJReadLimits))
        {
        }

        public BJReader(ReadOnlySpan<byte> data, in BJReadLimits limits) : this(data, limits, 0, null, null)
        {
        }

        /// <summary>A reader that knows the registered types of <paramref name="types"/> (it is sealed here): their sizes are
        /// checked, and <see cref="ReadStruct{T}()"/>, <see cref="ReadBlock{T}()"/> and <see cref="ReadExtension{T}()"/> find them.</summary>
        public BJReader(ReadOnlySpan<byte> data, in BJReadLimits limits, BJTypeRegistry? types) : this(data, limits, 0, null, types)
        {
        }

        /// <summary>A reader over a value inside a document: errors report offsets from <paramref name="baseOffset"/>,
        /// and every call fails with <see cref="ObjectDisposedException"/> once <paramref name="owner"/> is disposed.</summary>
        internal BJReader(ReadOnlySpan<byte> data, in BJReadLimits limits, long baseOffset, BJDocument? owner, BJTypeRegistry? types)
        {
            var effective = limits.OrDefault();
            if (data.Length > effective.MaxDecodedBytes)
                throw new BJFormatException(BJErrorCode.LimitExceeded,
                    "Value of " + data.Length + " bytes over the limit of " + effective.MaxDecodedBytes + ".", 0, "$", BJLimitKind.DecodedBytes);
            _data = data;
            _pos = 0;
            _ctx = BJReadContext.Rent(effective);
            _ctx.BaseOffset = baseOffset;
            _ctx.Owner = owner;
            _ctx.Types = types?.Seal();
            _version = _ctx.Version;
        }

        /// <summary>Offset of the next byte to read.</summary>
        public long Position => Ctx.BaseOffset + _pos;

        /// <summary>Open arrays and objects.</summary>
        public int Depth => Ctx.Depth;

        /// <summary>Path of the next value, like <c>$.levels[3].x</c>.</summary>
        public string CurrentPath => BuildPath(Ctx);

        /// <summary>The limits in use.</summary>
        public BJReadLimits Limits => Ctx.Limits;

        /// <summary>The registered types this reader knows, or null.</summary>
        public BJTypeRegistry? Types => Ctx.Types;

        /// <summary>Returns the reader state to the per-thread cache. Calling it twice is harmless.</summary>
        public void Dispose()
        {
            var ctx = _ctx;
            _ctx = null;
            if (ctx != null && ctx.Version == _version)
                BJReadContext.Return(ctx);
        }

        // ------------------------------------------------------------------ inspection

        /// <summary>
        /// Type of the next value, or <see cref="BJToken.EndOfData"/> at the end of the current array/object or after
        /// the root. Inside an object, call it after <see cref="ReadKey()"/>.
        /// </summary>
        public BJToken Peek()
        {
            var ctx = Ctx;
            if (ctx.Depth == 0)
            {
                if (ctx.RootRead)
                    return BJToken.EndOfData;
            }
            else
            {
                ref var frame = ref ctx.Frames[ctx.Depth - 1];
                if (frame.Remaining == 0)
                    return BJToken.EndOfData;
                if (frame.IsObject && frame.ExpectingKey)
                    return BJThrow.InvalidOperation<BJToken>("Inside an object, read the key with ReadKey() before peeking at its value.");
            }
            if ((uint)_pos >= (uint)_data.Length)
                throw Error(ctx, BJErrorCode.Truncated, "Expected a value, found the end of the data.", _pos);
            byte tag = _data[_pos];
            var token = TokenOf(tag);
            if (token == BJToken.EndOfData)
                throw Error(ctx, BJErrorCode.ReservedTag, "Reserved tag 0x" + tag.ToString("X2") + ".", _pos);
            return token;
        }

        /// <summary>Tag byte of the next value (tests and internal readers tell f32 from f64 and Int from UIntBig with it).</summary>
        internal byte PeekTagByte()
        {
            var ctx = Ctx;
            StartValue(ctx);
            return _data[_pos];
        }

        // ------------------------------------------------------------------ scalars

        /// <summary>Consumes a null and returns true, or returns false and consumes nothing.</summary>
        public bool TryReadNull()
        {
            var ctx = Ctx;
            if (StartValue(ctx) != BJTag.Null)
                return false;
            _pos++;
            EndScalar(ctx);
            return true;
        }

        public bool ReadBool()
        {
            var ctx = Ctx;
            byte tag = StartValue(ctx);
            if (tag != BJTag.True && tag != BJTag.False)
                throw Mismatch(ctx, "a bool", tag);
            _pos++;
            EndScalar(ctx);
            return tag == BJTag.True;
        }

        public long ReadInt64()
        {
            var ctx = Ctx;
            int start = _pos;
            if (!ReadIntegerCore(ctx, out long value, out ulong big))
            {
                _pos = start;
                throw Error(ctx, BJErrorCode.NumberOutOfRange, big + " does not fit in a long.", start);
            }
            EndScalar(ctx);
            return value;
        }

        public ulong ReadUInt64()
        {
            var ctx = Ctx;
            int start = _pos;
            if (!ReadIntegerCore(ctx, out long value, out ulong big))
            {
                EndScalar(ctx);
                return big;
            }
            if (value < 0)
            {
                _pos = start;
                throw Error(ctx, BJErrorCode.NumberOutOfRange, value + " does not fit in a ulong.", start);
            }
            EndScalar(ctx);
            return (ulong)value;
        }

        public int ReadInt32() => (int)ReadRanged(int.MinValue, int.MaxValue, "an int");
        public uint ReadUInt32() => (uint)ReadRanged(0, uint.MaxValue, "a uint");
        public short ReadInt16() => (short)ReadRanged(short.MinValue, short.MaxValue, "a short");
        public ushort ReadUInt16() => (ushort)ReadRanged(0, ushort.MaxValue, "a ushort");
        public sbyte ReadSByte() => (sbyte)ReadRanged(sbyte.MinValue, sbyte.MaxValue, "an sbyte");
        public byte ReadByte() => (byte)ReadRanged(0, byte.MaxValue, "a byte");

        /// <summary>Reads a float or an integer as a double.</summary>
        public double ReadDouble()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            double result;
            switch (tag)
            {
                case BJTag.Float64:
                    result = BitConverter.Int64BitsToDouble(BinaryPrimitives.ReadInt64LittleEndian(Fixed(ctx, 8)));
                    break;
                case BJTag.Float32:
                    result = BitConverter.Int32BitsToSingle(BinaryPrimitives.ReadInt32LittleEndian(Fixed(ctx, 4)));
                    break;
                case BJTag.Float32Integral:
                    _pos++;
                    result = (float)BJVarint.UnZigZag(ReadVarint(ctx));
                    break;
                default:
                    if (!IsIntegerTag(tag))
                        throw Mismatch(ctx, "a number", tag);
                    result = ReadIntegerCore(ctx, out long value, out ulong big) ? value : (double)big;
                    break;
            }
            EndScalarAt(ctx, start);
            return result;
        }

        /// <summary>Reads a float or an integer as a float (a 64-bit float is rounded).</summary>
        public float ReadSingle()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            float result;
            switch (tag)
            {
                case BJTag.Float32:
                    result = BitConverter.Int32BitsToSingle(BinaryPrimitives.ReadInt32LittleEndian(Fixed(ctx, 4)));
                    break;
                case BJTag.Float32Integral:
                    _pos++;
                    result = BJVarint.UnZigZag(ReadVarint(ctx));
                    break;
                case BJTag.Float64:
                    result = (float)BitConverter.Int64BitsToDouble(BinaryPrimitives.ReadInt64LittleEndian(Fixed(ctx, 8)));
                    break;
                default:
                    if (!IsIntegerTag(tag))
                        throw Mismatch(ctx, "a number", tag);
                    result = ReadIntegerCore(ctx, out long value, out ulong big) ? value : (float)big;
                    break;
            }
            EndScalarAt(ctx, start);
            return result;
        }

        public string ReadString()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (!IsStringTag(tag))
                throw Mismatch(ctx, "a string", tag);
            var text = ReadStringBody(ctx, tag);
            EndScalarAt(ctx, start);
            return text;
        }

        /// <summary>Like <see cref="ReadString"/>, but a null value returns null.</summary>
        public string? ReadStringOrNull()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag == BJTag.Null)
            {
                _pos++;
                EndScalarAt(ctx, start);
                return null;
            }
            if (!IsStringTag(tag))
                throw Mismatch(ctx, "a string or null", tag);
            var text = ReadStringBody(ctx, tag);
            EndScalarAt(ctx, start);
            return text;
        }

        /// <summary>Binary data as a view of the input (no copy), valid while the input is.</summary>
        public ReadOnlySpan<byte> ReadBinary()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Binary)
                throw Mismatch(ctx, "binary data", tag);
            _pos++;
            int length = ReadLength(ctx, ctx.Limits.MaxBinaryBytes, BJLimitKind.BinaryBytes, "Binary data");
            var view = _data.Slice(_pos, length);
            _pos += length;
            EndScalarAt(ctx, start);
            return view;
        }

        /// <summary>Binary data copied to a new array.</summary>
        public byte[] ReadBinaryArray() => ReadBinary().ToArray();

        public Guid ReadGuid()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Guid)
                throw Mismatch(ctx, "a guid", tag);
            var guid = new Guid(Fixed(ctx, 16));
            EndScalarAt(ctx, start);
            return guid;
        }

        /// <summary>A timestamp as milliseconds since 1970-01-01T00:00:00Z.</summary>
        public long ReadTimestampUnixMilliseconds()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Timestamp)
                throw Mismatch(ctx, "a timestamp", tag);
            _pos++;
            long ms = BJVarint.UnZigZag(ReadVarint(ctx));
            EndScalarAt(ctx, start);
            return ms;
        }

        /// <summary>A timestamp as a UTC <see cref="DateTime"/>.</summary>
        public DateTime ReadTimestamp()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Timestamp)
                throw Mismatch(ctx, "a timestamp", tag);
            _pos++;
            long ms = BJVarint.UnZigZag(ReadVarint(ctx));
            if (ms < BJTime.MinUnixMilliseconds || ms > BJTime.MaxUnixMilliseconds)
            {
                _pos = start;
                throw Error(ctx, BJErrorCode.NumberOutOfRange, "Timestamp " + ms + " ms is outside the range of DateTime.", start);
            }
            EndScalarAt(ctx, start);
            return new DateTime(BJTime.EpochTicks + ms * TimeSpan.TicksPerMillisecond, DateTimeKind.Utc);
        }

        /// <summary>Reads the next value, whole, as a DOM tree (with exact capacities).</summary>
        public BJValue ReadValue()
        {
            var ctx = Ctx;
            StartValue(ctx);
            return ReadDomValue(ctx);
        }

        // ------------------------------------------------------------------ containers

        /// <summary>Opens an array and gives its element count. Read exactly that many values, then call <see cref="EndArray"/>.</summary>
        public void BeginArray(out int count)
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Array && (tag < BJTag.FixArrayFirst || tag > BJTag.FixArrayLast))
                throw Mismatch(ctx, "an array", tag);
            count = OpenContainer(ctx, false, tag, start);
        }

        public void EndArray() => CloseContainer(false);

        /// <summary>Opens an object and gives its field count. For each field call <see cref="ReadKey()"/> and read one value.</summary>
        public void BeginObject(out int count)
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Object && (tag < BJTag.FixObjectFirst || tag > BJTag.FixObjectLast))
                throw Mismatch(ctx, "an object", tag);
            count = OpenContainer(ctx, true, tag, start);
        }

        public void EndObject() => CloseContainer(true);

        /// <summary>Reads the key of the next field.</summary>
        public string ReadKey()
        {
            var ctx = Ctx;
            // Read the index first: ReadKeyIndex may grow (replace) the Keys array.
            int index = ReadKeyIndex(ctx);
            return ctx.Keys[index];
        }

        /// <summary>Reads the key of the next field and returns its number in <paramref name="map"/>, or -1 if the map does not have it.</summary>
        public int ReadKey(BJKeyMap map)
        {
            if (map is null) BJThrow.ArgumentNull(nameof(map));
            var ctx = Ctx;
            int index = ReadKeyIndex(ctx);
            return ctx.Resolve(map!, index);
        }

        /// <summary>
        /// Skips the next value, validating it completely. Keys and interned strings defined inside it are registered,
        /// because later values may refer to them.
        /// </summary>
        public void Skip()
        {
            var ctx = Ctx;
            int baseDepth = ctx.Depth;
            SkipOne(ctx);
            while (ctx.Depth > baseDepth)
            {
                ref var frame = ref ctx.Frames[ctx.Depth - 1];
                if (frame.Remaining == 0)
                {
                    CloseContainer(frame.IsObject);
                    continue;
                }
                if (frame.IsObject && frame.ExpectingKey)
                    ReadKeyIndex(ctx);
                SkipOne(ctx);
            }
        }

        /// <summary>Checks that the root has been read and nothing follows it (<see cref="BJErrorCode.TrailingBytes"/>).</summary>
        public void Finish()
        {
            var ctx = Ctx;
            if (ctx.Depth != 0 || !ctx.RootRead)
                BJThrow.InvalidOperation("Finish() before the root value has been read completely.");
            if (_pos != _data.Length)
                throw Error(ctx, BJErrorCode.TrailingBytes, (_data.Length - _pos) + " bytes after the root value.", _pos);
        }

        // ------------------------------------------------------------------ value bookkeeping

        private BJReadContext Ctx
        {
            [MethodImpl(MethodImplOptions.AggressiveInlining)]
            get
            {
                var ctx = _ctx;
                if (ctx is null || ctx.Version != _version)
                    return BJThrow.Disposed<BJReadContext>(nameof(BJReader));
                if (ctx.Owner != null && ctx.Owner.IsDisposed)
                    return BJThrow.Disposed<BJReadContext>(nameof(BJDocument));
                return ctx;
            }
        }

        /// <summary>Checks that a value may be read here and returns its tag without consuming it.</summary>
        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private byte StartValue(BJReadContext ctx)
        {
            if (ctx.Depth == 0)
            {
                if (ctx.RootRead)
                    BJThrow.InvalidOperation("The root value has already been read.");
            }
            else
            {
                ref var frame = ref ctx.Frames[ctx.Depth - 1];
                if (frame.Remaining == 0)
                    BJThrow.InvalidOperation(frame.IsObject ? "No fields left in the object; call EndObject()." : "No elements left in the array; call EndArray().");
                if (frame.IsObject && frame.ExpectingKey)
                    BJThrow.InvalidOperation("Inside an object, read the key with ReadKey() first.");
            }
            if ((uint)_pos >= (uint)_data.Length)
                throw Error(ctx, BJErrorCode.Truncated, "Expected a value, found the end of the data.", _pos);
            return _data[_pos];
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private void EndScalar(BJReadContext ctx) => EndScalarAt(ctx, _pos);

        /// <summary>Counts the value and moves the enclosing container on.</summary>
        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private void EndScalarAt(BJReadContext ctx, int start)
        {
            if (++ctx.Nodes > ctx.Limits.MaxNodes)
                throw LimitError(ctx, BJLimitKind.Nodes, "More than " + ctx.Limits.MaxNodes + " values.", start);
            Consumed(ctx);
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private static void Consumed(BJReadContext ctx)
        {
            if (ctx.Depth == 0)
            {
                ctx.RootRead = true;
                return;
            }
            ref var frame = ref ctx.Frames[ctx.Depth - 1];
            frame.Remaining--;
            if (frame.IsObject)
                frame.ExpectingKey = true;
        }

        private int OpenContainer(BJReadContext ctx, bool isObject, byte tag, int start)
        {
            if (ctx.Depth + 1 > ctx.Limits.MaxDepth)
                throw LimitError(ctx, BJLimitKind.Depth, "Nesting deeper than " + ctx.Limits.MaxDepth + ".", start);
            _pos++;
            int count;
            if (tag == BJTag.Array || tag == BJTag.Object)
            {
                int at = _pos;
                ulong declared = ReadVarint(ctx);
                count = CheckCount(ctx, declared, at);
            }
            else
            {
                count = tag - (isObject ? BJTag.FixObjectFirst : BJTag.FixArrayFirst);
                count = CheckCount(ctx, (ulong)count, start);
            }
            if (++ctx.Nodes > ctx.Limits.MaxNodes)
                throw LimitError(ctx, BJLimitKind.Nodes, "More than " + ctx.Limits.MaxNodes + " values.", start);

            ref var frame = ref ctx.Push();
            frame.IsObject = isObject;
            frame.ExpectingKey = isObject;
            frame.Count = count;
            frame.Remaining = count;
            frame.KeyIndex = -1;
            if (isObject)
                ctx.KeySets.Push();
            return count;
        }

        private void CloseContainer(bool isObject)
        {
            var ctx = Ctx;
            if (ctx.Depth == 0 || ctx.Frames[ctx.Depth - 1].IsObject != isObject)
                BJThrow.InvalidOperation(isObject ? "EndObject() without an open object." : "EndArray() without an open array.");
            ref var frame = ref ctx.Frames[ctx.Depth - 1];
            if (frame.Remaining != 0)
                BJThrow.InvalidOperation(frame.Remaining + (isObject ? " fields" : " elements") + " not read; read or Skip() them first.");
            if (isObject)
                ctx.KeySets.Pop();
            ctx.Depth--;
            Consumed(ctx);
        }

        private int ReadKeyIndex(BJReadContext ctx)
        {
            if (ctx.Depth == 0 || !ctx.Frames[ctx.Depth - 1].IsObject)
                BJThrow.InvalidOperation("ReadKey() is only valid inside an object.");
            ref var frame = ref ctx.Frames[ctx.Depth - 1];
            if (!frame.ExpectingKey)
                BJThrow.InvalidOperation("The value of the previous key has not been read.");
            if (frame.Remaining == 0)
                BJThrow.InvalidOperation("No fields left in the object; call EndObject().");
            return ReadKeyIndexCore(ctx, ref frame);
        }

        /// <summary><see cref="ReadKeyIndex"/> once the caller knows a key is due in the innermost object (the DOM reader).</summary>
        private int ReadKeyIndexCore(BJReadContext ctx, ref BJReadContext.Frame frame)
        {
            int start = _pos;
            ulong k = ReadVarint(ctx);
            int index;
            if ((k & 1) == 0)
            {
                ulong reference = k >> 1;
                if (reference >= (ulong)ctx.KeyCount)
                    throw Error(ctx, BJErrorCode.KeyIndexOutOfRange, "Key " + reference + " referenced, the table has " + ctx.KeyCount + ".", start);
                index = (int)reference;
            }
            else
            {
                int length = CheckLength(ctx, k >> 1, ctx.Limits.MaxStringBytes, BJLimitKind.StringBytes, "Key", start);
                if (ctx.KeyCount >= ctx.Limits.MaxKeys)
                    throw LimitError(ctx, BJLimitKind.Keys, "More than " + ctx.Limits.MaxKeys + " distinct keys.", start);
                var key = Decode(ctx, length);
                if (!ctx.TryAddKey(key))
                    throw Error(ctx, BJErrorCode.DuplicateKeyDefinition, "Key \"" + key + "\" defined twice.", start);
                index = ctx.KeyCount - 1;
            }

            frame.KeyIndex = index;
            frame.ExpectingKey = false;
            if (!ctx.KeySets.Add(index))
                throw Error(ctx, BJErrorCode.DuplicateKey, "Key \"" + ctx.Keys[index] + "\" appears twice in the object.", start);
            return index;
        }

        // ------------------------------------------------------------------ payloads

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private ulong ReadVarint(BJReadContext ctx)
        {
            int at = _pos;
            int result = BJVarint.TryRead(_data, ref _pos, out ulong value);
            if (result != BJVarint.Ok)
                throw VarintError(ctx, result, at);
            return value;
        }

        /// <summary>Consumes the tag and <paramref name="size"/> bytes; returns those bytes.</summary>
        private ReadOnlySpan<byte> Fixed(BJReadContext ctx, int size)
        {
            int at = _pos;
            if (_data.Length - at - 1 < size)
                throw Error(ctx, BJErrorCode.Truncated, "Value needs " + size + " bytes after its tag.", at);
            _pos = at + 1 + size;
            return _data.Slice(at + 1, size);
        }

        /// <summary>Reads a varint length and checks it against <paramref name="max"/> and the bytes left.</summary>
        private int ReadLength(BJReadContext ctx, int max, BJLimitKind kind, string what)
        {
            int at = _pos;
            ulong length = ReadVarint(ctx);
            return CheckLength(ctx, length, max, kind, what, at);
        }

        private int CheckLength(BJReadContext ctx, ulong length, int max, BJLimitKind kind, string what, int at)
        {
            if (length > (ulong)max)
                throw LimitError(ctx, kind, what + " of " + length + " bytes, the limit is " + max + ".", at);
            if (length > (ulong)(_data.Length - _pos))
                throw Error(ctx, BJErrorCode.Truncated, what + " of " + length + " bytes, only " + (_data.Length - _pos) + " left.", at);
            return (int)length;
        }

        private int CheckCount(BJReadContext ctx, ulong count, int at)
        {
            if (count > (ulong)ctx.Limits.MaxContainerCount)
                throw LimitError(ctx, BJLimitKind.ContainerCount, count + " entries, the limit is " + ctx.Limits.MaxContainerCount + ".", at);
            if (count > (ulong)(_data.Length - _pos))
                throw Error(ctx, BJErrorCode.Truncated, count + " entries declared, only " + (_data.Length - _pos) + " bytes left.", at);
            return (int)count;
        }

        private string Decode(BJReadContext ctx, int length)
        {
            if (length == 0)
                return string.Empty;
            var bytes = _data.Slice(_pos, length);
            var text = length <= BJReadContext.ShortStringMax ? ctx.ShortAscii(bytes) : null;
            text ??= BJUtf8.TryDecode(bytes, ctx.Limits.ValidateUtf8);
            if (text is null)
                throw Error(ctx, BJErrorCode.InvalidUtf8, "Invalid UTF-8 in " + length + " bytes.", _pos);
            _pos += length;
            return text;
        }

        /// <summary>Reads the integer at the tag. False when it is 2^63 or more (then the value is in <paramref name="big"/>).</summary>
        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private bool ReadIntegerCore(BJReadContext ctx, out long value, out ulong big)
        {
            int start = _pos;
            byte tag = StartValue(ctx);
            big = 0;
            if (tag >= BJTag.FixIntFirst && tag <= BJTag.FixIntLast)
            {
                _pos++;
                value = tag - BJTag.FixIntFirst;
                return true;
            }
            if (tag >= BJTag.FixNegFirst)
            {
                _pos++;
                value = tag - 256;
                return true;
            }
            if (tag == BJTag.Int)
            {
                _pos++;
                value = BJVarint.UnZigZag(ReadVarint(ctx));
                return true;
            }
            if (tag == BJTag.UIntBig)
            {
                _pos++;
                big = ReadVarint(ctx);
                if (big <= long.MaxValue)
                    throw Error(ctx, BJErrorCode.BadTag, "UIntBig with " + big + ", below 2^63.", start);
                value = 0;
                return false;
            }
            throw Mismatch(ctx, "an integer", tag);
        }

        private long ReadRanged(long min, long max, string what)
        {
            var ctx = Ctx;
            int start = _pos;
            bool small = ReadIntegerCore(ctx, out long value, out ulong big);
            if (!small || value < min || value > max)
            {
                _pos = start;
                throw Error(ctx, BJErrorCode.NumberOutOfRange, (small ? value.ToString() : big.ToString()) + " does not fit in " + what + ".", start);
            }
            EndScalarAt(ctx, start);
            return value;
        }

        /// <summary>Reads a string whose tag is at the current position.</summary>
        private string ReadStringBody(BJReadContext ctx, byte tag)
        {
            int start = _pos;
            _pos++;
            if (tag >= BJTag.FixStrFirst && tag <= BJTag.FixStrLast)
                return Decode(ctx, CheckLength(ctx, (ulong)(tag - BJTag.FixStrFirst), ctx.Limits.MaxStringBytes, BJLimitKind.StringBytes, "String", start));
            if (tag == BJTag.StringRef)
            {
                ulong index = ReadVarint(ctx);
                if (index >= (ulong)ctx.StringCount)
                    throw Error(ctx, BJErrorCode.StringIndexOutOfRange, "String " + index + " referenced, the table has " + ctx.StringCount + ".", start);
                return ctx.Strings[(int)index];
            }
            var text = Decode(ctx, ReadLength(ctx, ctx.Limits.MaxStringBytes, BJLimitKind.StringBytes, "String"));
            if (tag == BJTag.StringDef)
            {
                if (ctx.StringCount >= ctx.Limits.MaxStrings)
                    throw LimitError(ctx, BJLimitKind.Strings, "More than " + ctx.Limits.MaxStrings + " interned strings.", start);
                ctx.AddString(text);
            }
            return text;
        }

        // ------------------------------------------------------------------ skipping

        /// <summary>Consumes a scalar completely, or opens a container (the caller walks it).</summary>
        private void SkipOne(BJReadContext ctx)
        {
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag == BJTag.Array || (tag >= BJTag.FixArrayFirst && tag <= BJTag.FixArrayLast))
            {
                OpenContainer(ctx, false, tag, start);
                return;
            }
            if (tag == BJTag.Object || (tag >= BJTag.FixObjectFirst && tag <= BJTag.FixObjectLast))
            {
                OpenContainer(ctx, true, tag, start);
                return;
            }
            SkipScalar(ctx, tag, start);
            EndScalarAt(ctx, start);
        }

        private void SkipScalar(BJReadContext ctx, byte tag, int start)
        {
            if (tag >= BJTag.FixIntFirst && tag <= BJTag.FixIntLast || tag >= BJTag.FixNegFirst)
            {
                _pos++;
                return;
            }
            if (tag >= BJTag.FixStrFirst && tag <= BJTag.FixStrLast)
            {
                _pos++;
                SkipText(ctx, CheckLength(ctx, (ulong)(tag - BJTag.FixStrFirst), ctx.Limits.MaxStringBytes, BJLimitKind.StringBytes, "String", start));
                return;
            }
            switch (tag)
            {
                case BJTag.Null:
                case BJTag.False:
                case BJTag.True:
                    _pos++;
                    return;
                case BJTag.Int:
                case BJTag.Float32Integral:
                case BJTag.Timestamp:
                    _pos++;
                    ReadVarint(ctx);
                    return;
                case BJTag.UIntBig:
                    ReadIntegerCore(ctx, out _, out _);
                    return;
                case BJTag.Float32:
                    Fixed(ctx, 4);
                    return;
                case BJTag.Float64:
                    Fixed(ctx, 8);
                    return;
                case BJTag.Guid:
                    Fixed(ctx, 16);
                    return;
                case BJTag.String:
                    _pos++;
                    SkipText(ctx, ReadLength(ctx, ctx.Limits.MaxStringBytes, BJLimitKind.StringBytes, "String"));
                    return;
                case BJTag.StringDef:
                case BJTag.StringRef:
                    ReadStringBody(ctx, tag);
                    return;
                case BJTag.Binary:
                {
                    _pos++;
                    int length = ReadLength(ctx, ctx.Limits.MaxBinaryBytes, BJLimitKind.BinaryBytes, "Binary data");
                    _pos += length;
                    return;
                }
                case BJTag.TypedArray:
                    _pos++;
                    SkipTypedArray(ctx);
                    return;
                case BJTag.Struct:
                case BJTag.Extension:
                {
                    _pos++;
                    int id = ReadTypeId(ctx);
                    int at = _pos;
                    // Not "_pos += ReadLength(…)": the left operand would be read before ReadLength moves _pos.
                    int length = ReadLength(ctx, ctx.Limits.MaxBinaryBytes, BJLimitKind.BinaryBytes, tag == BJTag.Struct ? "Struct" : "Extension");
                    if (tag == BJTag.Struct)
                        CheckStructSize(ctx, id, length, at, false);
                    _pos += length;
                    return;
                }
                case BJTag.Block:
                    _pos++;
                    SkipBlock(ctx);
                    return;
            }
            throw Error(ctx, BJTag.IsReserved(tag) ? BJErrorCode.ReservedTag : BJErrorCode.BadTag, "Reserved tag 0x" + tag.ToString("X2") + ".", start);
        }

        private void SkipText(BJReadContext ctx, int length)
        {
            if (ctx.Limits.ValidateUtf8 && !BJUtf8.IsValid(_data.Slice(_pos, length)))
                throw Error(ctx, BJErrorCode.InvalidUtf8, "Invalid UTF-8 in " + length + " bytes.", _pos);
            _pos += length;
        }

        private int ReadTypeId(BJReadContext ctx)
        {
            int at = _pos;
            ulong id = ReadVarint(ctx);
            if (id == 0 || id > int.MaxValue)
                throw Error(ctx, BJErrorCode.BadTag, "Registered type id " + id + " (valid ids are 1 to 2^31-1).", at);
            return (int)id;
        }

        private void SkipBlock(BJReadContext ctx)
        {
            ReadBlockHeader(ctx, out _, out _, out _, out int total);
            _pos += total;
        }

        /// <summary>Reads id, record size and count of a block (after its tag), checks them, and leaves the position at the records.</summary>
        private BJStructType? ReadBlockHeader(BJReadContext ctx, out int id, out int recordSize, out int count, out int total)
        {
            id = ReadTypeId(ctx);
            int at = _pos;
            ulong size = ReadVarint(ctx);
            int countAt = _pos;
            ulong declared = ReadVarint(ctx);
            if (declared > (ulong)ctx.Limits.MaxContainerCount)
                throw LimitError(ctx, BJLimitKind.ContainerCount, declared + " records, the limit is " + ctx.Limits.MaxContainerCount + ".", countAt);
            ulong max = (ulong)ctx.Limits.MaxBinaryBytes;
            if (size > max || size * declared > max)
                throw LimitError(ctx, BJLimitKind.BinaryBytes, "Block of " + declared + " records of " + size + " bytes, the limit is " + max + ".", at);
            ulong bytes = size * declared;
            if (bytes > (ulong)(_data.Length - _pos))
                throw Error(ctx, BJErrorCode.Truncated, "Block of " + bytes + " bytes, only " + (_data.Length - _pos) + " left.", at);
            recordSize = (int)size;
            count = (int)declared;
            total = (int)bytes;
            return CheckStructSize(ctx, id, recordSize, at, true);
        }

        /// <summary>The registered struct of <paramref name="id"/> after checking <paramref name="size"/> against it, or null if the reader does not know it.</summary>
        private BJStructType? CheckStructSize(BJReadContext ctx, int id, int size, int at, bool block)
        {
            var types = ctx.Types;
            if (types is null || !types.TryGetStruct(id, out var type))
                return null;
            if (type.Size != size)
                throw Error(ctx, BJErrorCode.StructSizeMismatch, (block ? "Block of " : "Struct ") + type + " declares " + size + " bytes per record, the layout has " + type.Size + ".", at);
            return type;
        }

        private void SkipTypedArray(BJReadContext ctx) => ValidateTypedArray(ctx, out _, out _, out _);

        /// <summary>
        /// Reads and validates a whole typed array (after its tag): element type, count and data. Leaves the position after
        /// it; <paramref name="dataStart"/> is where its data starts.
        /// </summary>
        private int ValidateTypedArray(BJReadContext ctx, out BJElementType elementType, out int count, out int dataStart)
        {
            int elementAt = _pos;
            if (_pos >= _data.Length)
                throw Error(ctx, BJErrorCode.Truncated, "Typed array without its element type.", _pos);
            byte element = _data[_pos++];
            if (element < (byte)BJElementType.Bool || element > (byte)BJElementType.Guid)
                throw Error(ctx, BJErrorCode.BadElementType, "Unknown typed array element type 0x" + element.ToString("X2") + ".", elementAt);

            int countAt = _pos;
            ulong declared = ReadVarint(ctx);
            if (declared > (ulong)ctx.Limits.MaxContainerCount)
                throw LimitError(ctx, BJLimitKind.ContainerCount, declared + " elements, the limit is " + ctx.Limits.MaxContainerCount + ".", countAt);
            int lengthAt = _pos;
            int length = ReadLength(ctx, ctx.Limits.MaxBinaryBytes, BJLimitKind.BinaryBytes, "Typed array");
            var data = _data.Slice(_pos, length);
            int n = (int)declared;

            switch ((BJElementType)element)
            {
                case BJElementType.Bool:
                    if (length != (n + 7) / 8)
                        throw LengthMismatch(ctx, n, length, lengthAt);
                    if ((n & 7) != 0 && (data[length - 1] >> (n & 7)) != 0)
                        throw Error(ctx, BJErrorCode.TypedArrayLengthMismatch, "Unused bits of the last bool byte are not zero.", _pos + length - 1);
                    break;
                case BJElementType.Float32:
                    if (length != 4L * n)
                        throw LengthMismatch(ctx, n, length, lengthAt);
                    break;
                case BJElementType.Float64:
                    if (length != 8L * n)
                        throw LengthMismatch(ctx, n, length, lengthAt);
                    break;
                case BJElementType.Guid:
                    if (length != 16L * n)
                        throw LengthMismatch(ctx, n, length, lengthAt);
                    break;
                case BJElementType.Int:
                {
                    int p = 0;
                    for (int i = 0; i < n; i++)
                    {
                        int r = BJVarint.TryRead(data, ref p, out _);
                        if (r == BJVarint.Overflow)
                            throw Error(ctx, BJErrorCode.VarintOverflow, "Varint longer than 64 bits in a typed array.", _pos + p);
                        if (r != BJVarint.Ok)
                            throw LengthMismatch(ctx, n, length, lengthAt);
                    }
                    if (p != length)
                        throw LengthMismatch(ctx, n, length, lengthAt);
                    break;
                }
                case BJElementType.String:
                {
                    int p = 0;
                    for (int i = 0; i < n; i++)
                    {
                        int r = BJVarint.TryRead(data, ref p, out ulong size);
                        if (r == BJVarint.Overflow)
                            throw Error(ctx, BJErrorCode.VarintOverflow, "Varint longer than 64 bits in a typed array.", _pos + p);
                        if (r != BJVarint.Ok)
                            throw LengthMismatch(ctx, n, length, lengthAt);
                        if (size > (ulong)ctx.Limits.MaxStringBytes)
                            throw LimitError(ctx, BJLimitKind.StringBytes, "String of " + size + " bytes, the limit is " + ctx.Limits.MaxStringBytes + ".", _pos + p);
                        if (size > (ulong)(length - p))
                            throw LengthMismatch(ctx, n, length, lengthAt);
                        if (ctx.Limits.ValidateUtf8 && !BJUtf8.IsValid(data.Slice(p, (int)size)))
                            throw Error(ctx, BJErrorCode.InvalidUtf8, "Invalid UTF-8 in a typed array string.", _pos + p);
                        p += (int)size;
                    }
                    if (p != length)
                        throw LengthMismatch(ctx, n, length, lengthAt);
                    break;
                }
            }
            elementType = (BJElementType)element;
            count = n;
            dataStart = _pos;
            _pos += length;
            return length;
        }

        // ------------------------------------------------------------------ tags and errors

        private static bool IsIntegerTag(byte tag) =>
            (tag >= BJTag.FixIntFirst && tag <= BJTag.FixIntLast) || tag >= BJTag.FixNegFirst || tag == BJTag.Int || tag == BJTag.UIntBig;

        private static bool IsStringTag(byte tag) =>
            (tag >= BJTag.FixStrFirst && tag <= BJTag.FixStrLast) || tag == BJTag.String || tag == BJTag.StringDef || tag == BJTag.StringRef;

        /// <summary>Token of a tag; <see cref="BJToken.EndOfData"/> for reserved tags.</summary>
        internal static BJToken TokenOf(byte tag)
        {
            if (tag >= BJTag.FixIntFirst)
            {
                if (tag <= BJTag.FixIntLast || tag >= BJTag.FixNegFirst) return BJToken.Integer;
                if (tag <= BJTag.FixStrLast) return BJToken.String;
                if (tag <= BJTag.FixArrayLast) return BJToken.Array;
                if (tag <= BJTag.FixObjectLast) return BJToken.Object;
                return BJToken.EndOfData;
            }
            switch (tag)
            {
                case BJTag.Null: return BJToken.Null;
                case BJTag.False:
                case BJTag.True: return BJToken.Bool;
                case BJTag.Int:
                case BJTag.UIntBig: return BJToken.Integer;
                case BJTag.Float32:
                case BJTag.Float64:
                case BJTag.Float32Integral: return BJToken.Float;
                case BJTag.String:
                case BJTag.StringRef:
                case BJTag.StringDef: return BJToken.String;
                case BJTag.Binary: return BJToken.Binary;
                case BJTag.Array: return BJToken.Array;
                case BJTag.Object: return BJToken.Object;
                case BJTag.TypedArray: return BJToken.TypedArray;
                case BJTag.Block: return BJToken.Block;
                case BJTag.Struct: return BJToken.Struct;
                case BJTag.Extension: return BJToken.Extension;
                case BJTag.Guid: return BJToken.Guid;
                case BJTag.Timestamp: return BJToken.Timestamp;
                default: return BJToken.EndOfData;
            }
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        private BJFormatException Mismatch(BJReadContext ctx, string expected, byte tag)
        {
            var token = TokenOf(tag);
            if (token == BJToken.EndOfData)
                return Error(ctx, BJErrorCode.ReservedTag, "Reserved tag 0x" + tag.ToString("X2") + ".", _pos);
            return Error(ctx, BJErrorCode.TypeMismatch, "Expected " + expected + ", found " + token + ".", _pos);
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        private BJFormatException VarintError(BJReadContext ctx, int result, int at) =>
            result == BJVarint.Overflow
                ? Error(ctx, BJErrorCode.VarintOverflow, "Varint longer than 64 bits.", at)
                : Error(ctx, BJErrorCode.Truncated, "Varint cut by the end of the data.", at);

        [MethodImpl(MethodImplOptions.NoInlining)]
        private BJFormatException LengthMismatch(BJReadContext ctx, int count, int length, int at) =>
            Error(ctx, BJErrorCode.TypedArrayLengthMismatch, "Typed array of " + count + " elements does not match its " + length + " bytes.", at);

        [MethodImpl(MethodImplOptions.NoInlining)]
        private BJFormatException LimitError(BJReadContext ctx, BJLimitKind limit, string detail, int at) =>
            new BJFormatException(BJErrorCode.LimitExceeded, detail, ctx.BaseOffset + at, BuildPath(ctx), limit);

        [MethodImpl(MethodImplOptions.NoInlining)]
        private BJFormatException Error(BJReadContext ctx, BJErrorCode code, string detail, int at) =>
            new BJFormatException(code, detail, ctx.BaseOffset + at, BuildPath(ctx));

        /// <summary>JSON-style path of the current position: <c>$</c>, <c>$.a[2].b</c>, <c>$["key with spaces"]</c>.</summary>
        internal static string BuildPath(BJReadContext ctx)
        {
            var sb = new StringBuilder("$");
            for (int i = 0; i < ctx.Depth; i++)
            {
                ref var frame = ref ctx.Frames[i];
                if (!frame.IsObject)
                {
                    sb.Append('[').Append(frame.Count - frame.Remaining).Append(']');
                }
                else if (!frame.ExpectingKey && frame.KeyIndex >= 0)
                {
                    AppendKey(sb, ctx.Keys[frame.KeyIndex]);
                }
            }
            return sb.ToString();
        }

        private static void AppendKey(StringBuilder sb, string key)
        {
            bool identifier = key.Length > 0 && (char.IsLetter(key[0]) || key[0] == '_');
            for (int i = 1; identifier && i < key.Length; i++)
                identifier = char.IsLetterOrDigit(key[i]) || key[i] == '_';
            if (identifier)
            {
                sb.Append('.').Append(key);
                return;
            }
            sb.Append("[\"");
            foreach (char c in key)
            {
                if (c == '"' || c == '\\')
                    sb.Append('\\').Append(c);
                else if (c < 0x20)
                    sb.Append("\\u").Append(((int)c).ToString("x4"));
                else
                    sb.Append(c);
            }
            sb.Append("\"]");
        }
    }
}
