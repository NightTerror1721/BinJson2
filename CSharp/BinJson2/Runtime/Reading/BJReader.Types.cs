#nullable enable

using System;
using System.Buffers.Binary;
using System.Runtime.InteropServices;

namespace BinJson2
{
    // Typed arrays, registered types and converters (spec/FORMAT.md, sections 6 and 7).
    public ref partial struct BJReader
    {
        // ------------------------------------------------------------------ typed arrays

        /// <summary>Reads a typed array into the DOM.</summary>
        public BJTypedArray ReadTypedArray()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.TypedArray)
                throw Mismatch(ctx, "a typed array", tag);
            _pos++;
            ValidateTypedArray(ctx, out var elementType, out int count, out int dataStart);
            var data = _data.Slice(dataStart, _pos - dataStart);
            Array array;
            switch (elementType)
            {
                case BJElementType.Bool:
                {
                    var bools = new bool[count];
                    for (int i = 0; i < count; i++)
                        bools[i] = (data[i >> 3] & (1 << (i & 7))) != 0;
                    array = bools;
                    break;
                }
                case BJElementType.Int:
                {
                    var longs = new long[count];
                    int p = 0;
                    for (int i = 0; i < count; i++)
                    {
                        BJVarint.TryRead(data, ref p, out ulong v);
                        longs[i] = BJVarint.UnZigZag(v);
                    }
                    array = longs;
                    break;
                }
                case BJElementType.Float32:
                {
                    var floats = new float[count];
                    data.CopyTo(MemoryMarshal.AsBytes(floats.AsSpan()));
                    array = floats;
                    break;
                }
                case BJElementType.Float64:
                {
                    var doubles = new double[count];
                    data.CopyTo(MemoryMarshal.AsBytes(doubles.AsSpan()));
                    array = doubles;
                    break;
                }
                case BJElementType.String:
                    array = DecodeStrings(data, count);
                    break;
                default:
                {
                    var guids = new Guid[count];
                    for (int i = 0; i < count; i++)
                        guids[i] = new Guid(data.Slice(16 * i, 16));
                    array = guids;
                    break;
                }
            }
            EndScalarAt(ctx, start);
            return BJTypedArray.Wrap(elementType, array);
        }

        /// <summary>A typed int array, or a normal array of integers, as ints (range checked).</summary>
        public int[] ReadInt32Array()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag == BJTag.TypedArray)
            {
                var data = TypedData(ctx, BJElementType.Int, out int count);
                var result = new int[count];
                DecodeInt32(ctx, data, result, start);
                EndScalarAt(ctx, start);
                return result;
            }
            BeginArray(out int n);
            var items = new int[n];
            for (int i = 0; i < n; i++)
                items[i] = ReadInt32();
            EndArray();
            return items;
        }

        /// <summary>Like <see cref="ReadInt32Array"/> into <paramref name="destination"/>, without allocating. Returns the count;
        /// throws <see cref="ArgumentException"/>, consuming nothing, when it does not fit. Pass a span over an array (for
        /// example a pooled one): C# 9 does not let a <c>stackalloc</c> span be passed to a method of a ref struct.</summary>
        public int ReadInt32ArrayInto(Span<int> destination)
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag == BJTag.TypedArray)
            {
                var data = TypedData(ctx, BJElementType.Int, out int count);
                if (count > destination.Length)
                {
                    _pos = start;
                    throw new ArgumentException("The array has " + count + " elements, the destination room for " + destination.Length + ".", nameof(destination));
                }
                DecodeInt32(ctx, data, destination.Slice(0, count), start);
                EndScalarAt(ctx, start);
                return count;
            }
            int n = PeekArrayCount(ctx, tag);
            if (n > destination.Length)
                throw new ArgumentException("The array has " + n + " elements, the destination room for " + destination.Length + ".", nameof(destination));
            BeginArray(out n);
            for (int i = 0; i < n; i++)
                destination[i] = ReadInt32();
            EndArray();
            return n;
        }

        /// <summary>A typed int array, or a normal array of integers, as longs.</summary>
        public long[] ReadInt64Array()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag == BJTag.TypedArray)
            {
                var data = TypedData(ctx, BJElementType.Int, out int count);
                var result = new long[count];
                int p = 0;
                for (int i = 0; i < count; i++)
                {
                    BJVarint.TryRead(data, ref p, out ulong v);
                    result[i] = BJVarint.UnZigZag(v);
                }
                EndScalarAt(ctx, start);
                return result;
            }
            BeginArray(out int n);
            var items = new long[n];
            for (int i = 0; i < n; i++)
                items[i] = ReadInt64();
            EndArray();
            return items;
        }

        /// <summary>A typed float32, float64 or int array, or a normal array of numbers, as floats (64-bit values are rounded).</summary>
        public float[] ReadSingleArray()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag == BJTag.TypedArray)
            {
                var result = new float[PeekTypedCount(ctx)];
                ReadSingleTyped(ctx, result, start);
                return result;
            }
            BeginArray(out int n);
            var items = new float[n];
            for (int i = 0; i < n; i++)
                items[i] = ReadSingle();
            EndArray();
            return items;
        }

        /// <summary>Like <see cref="ReadSingleArray"/> into <paramref name="destination"/>, without allocating. Returns the count;
        /// throws <see cref="ArgumentException"/>, consuming nothing, when it does not fit.</summary>
        public int ReadSingleArrayInto(Span<float> destination)
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            int n = tag == BJTag.TypedArray ? PeekTypedCount(ctx) : PeekArrayCount(ctx, tag);
            if (n > destination.Length)
                throw new ArgumentException("The array has " + n + " elements, the destination room for " + destination.Length + ".", nameof(destination));
            if (tag == BJTag.TypedArray)
                return ReadSingleTyped(ctx, destination.Slice(0, n), start);
            BeginArray(out n);
            for (int i = 0; i < n; i++)
                destination[i] = ReadSingle();
            EndArray();
            return n;
        }

        /// <summary>A typed float64, float32 or int array, or a normal array of numbers, as doubles.</summary>
        public double[] ReadDoubleArray()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag == BJTag.TypedArray)
            {
                _pos++;
                ValidateTypedArray(ctx, out var elementType, out int count, out int dataStart);
                var data = _data.Slice(dataStart, _pos - dataStart);
                var result = new double[count];
                switch (elementType)
                {
                    case BJElementType.Float64:
                        data.CopyTo(MemoryMarshal.AsBytes(result.AsSpan()));
                        break;
                    case BJElementType.Float32:
                        for (int i = 0; i < count; i++)
                            result[i] = BitConverter.Int32BitsToSingle(BinaryPrimitives.ReadInt32LittleEndian(data.Slice(4 * i)));
                        break;
                    case BJElementType.Int:
                    {
                        int p = 0;
                        for (int i = 0; i < count; i++)
                        {
                            BJVarint.TryRead(data, ref p, out ulong v);
                            result[i] = BJVarint.UnZigZag(v);
                        }
                        break;
                    }
                    default:
                        _pos = start;
                        throw Error(ctx, BJErrorCode.TypeMismatch, "Expected numbers, found a typed " + BJElementTypes.NameOf(elementType) + " array.", start);
                }
                EndScalarAt(ctx, start);
                return result;
            }
            BeginArray(out int n);
            var items = new double[n];
            for (int i = 0; i < n; i++)
                items[i] = ReadDouble();
            EndArray();
            return items;
        }

        /// <summary>A typed bool array, or a normal array of bools.</summary>
        public bool[] ReadBoolArray()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag == BJTag.TypedArray)
            {
                var data = TypedData(ctx, BJElementType.Bool, out int count);
                var result = new bool[count];
                for (int i = 0; i < count; i++)
                    result[i] = (data[i >> 3] & (1 << (i & 7))) != 0;
                EndScalarAt(ctx, start);
                return result;
            }
            BeginArray(out int n);
            var items = new bool[n];
            for (int i = 0; i < n; i++)
                items[i] = ReadBool();
            EndArray();
            return items;
        }

        /// <summary>A typed string array, or a normal array of strings.</summary>
        public string[] ReadStringArray()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag == BJTag.TypedArray)
            {
                var data = TypedData(ctx, BJElementType.String, out int count);
                var result = DecodeStrings(data, count);
                EndScalarAt(ctx, start);
                return result;
            }
            BeginArray(out int n);
            var items = new string[n];
            for (int i = 0; i < n; i++)
                items[i] = ReadString();
            EndArray();
            return items;
        }

        /// <summary>A typed guid array, or a normal array of guids.</summary>
        public Guid[] ReadGuidArray()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag == BJTag.TypedArray)
            {
                var data = TypedData(ctx, BJElementType.Guid, out int count);
                var result = new Guid[count];
                for (int i = 0; i < count; i++)
                    result[i] = new Guid(data.Slice(16 * i, 16));
                EndScalarAt(ctx, start);
                return result;
            }
            BeginArray(out int n);
            var items = new Guid[n];
            for (int i = 0; i < n; i++)
                items[i] = ReadGuid();
            EndArray();
            return items;
        }

        // ------------------------------------------------------------------ structs and blocks

        /// <summary>Reads a struct of the type <see cref="Types"/> has registered for <typeparamref name="T"/> (see <see cref="ReadStruct{T}(BJStructType{T})"/>).</summary>
        public T ReadStruct<T>() where T : unmanaged => ReadStruct(Registry(Ctx).GetStruct<T>());

        /// <summary>
        /// Reads a struct of an already resolved type. Also accepts an object with exactly the layout fields or an array
        /// with one number (or bool) per field, as hand-written JSON gives. Another id is
        /// <see cref="BJErrorCode.CustomTypeMismatch"/>, another size <see cref="BJErrorCode.StructSizeMismatch"/>.
        /// </summary>
        public T ReadStruct<T>(BJStructType<T> type) where T : unmanaged
        {
            if (type is null) BJThrow.ArgumentNull(nameof(type));
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag == BJTag.Struct)
            {
                _pos++;
                int id = ReadTypeId(ctx);
                if (id != type!.Id)
                    throw Error(ctx, BJErrorCode.CustomTypeMismatch, "Expected struct " + type + ", found type " + id + ".", start);
                int at = _pos;
                int length = ReadLength(ctx, ctx.Limits.MaxBinaryBytes, BJLimitKind.BinaryBytes, "Struct");
                if (length != type.Size)
                    throw Error(ctx, BJErrorCode.StructSizeMismatch, "Struct " + type + " of " + length + " bytes, the layout has " + type.Size + ".", at);
                var value = type.Read(_data.Slice(_pos, length));
                _pos += length;
                EndScalarAt(ctx, start);
                return value;
            }
            if (TokenOf(tag) != BJToken.Array && TokenOf(tag) != BJToken.Object)
                throw Mismatch(ctx, "a struct", tag);
            // Hand-written data only: a small array (C# 9 cannot pass a stackalloc span to a method of this ref struct).
            var record = new byte[type!.Size];
            ReadRecordInto(ctx, type.Layout, record, tag, start);
            return type.Read(record);
        }

        /// <summary>Reads a block of the type <see cref="Types"/> has registered for <typeparamref name="T"/>.</summary>
        public T[] ReadBlock<T>() where T : unmanaged => ReadBlock(Registry(Ctx).GetStruct<T>());

        /// <summary>Reads a block of an already resolved type (one copy, no lookup per record).</summary>
        public T[] ReadBlock<T>(BJStructType<T> type) where T : unmanaged
        {
            var ctx = Ctx;
            int start = _pos;
            int count = BlockOf(ctx, type, out int dataStart, out int total);
            var result = new T[count];
            _data.Slice(dataStart, total).CopyTo(MemoryMarshal.AsBytes(result.AsSpan()));
            _pos = dataStart + total;
            EndScalarAt(ctx, start);
            return result;
        }

        public int ReadBlockInto<T>(Span<T> destination) where T : unmanaged => ReadBlockInto(Registry(Ctx).GetStruct<T>(), destination);

        /// <summary>Reads a block into <paramref name="destination"/> without allocating. Returns the count; throws
        /// <see cref="ArgumentException"/>, consuming nothing, when it does not fit.</summary>
        public int ReadBlockInto<T>(BJStructType<T> type, Span<T> destination) where T : unmanaged
        {
            var ctx = Ctx;
            int start = _pos;
            int count = BlockOf(ctx, type, out int dataStart, out int total);
            if (count > destination.Length)
            {
                _pos = start;
                throw new ArgumentException("The block has " + count + " records, the destination room for " + destination.Length + ".", nameof(destination));
            }
            _data.Slice(dataStart, total).CopyTo(MemoryMarshal.AsBytes(destination));
            _pos = dataStart + total;
            EndScalarAt(ctx, start);
            return count;
        }

        /// <summary>A struct without interpreting it: its type id and a view of its bytes (valid while the input is).</summary>
        public ReadOnlySpan<byte> ReadRawStruct(out int typeId)
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Struct)
                throw Mismatch(ctx, "a struct", tag);
            _pos++;
            typeId = ReadTypeId(ctx);
            int at = _pos;
            int length = ReadLength(ctx, ctx.Limits.MaxBinaryBytes, BJLimitKind.BinaryBytes, "Struct");
            CheckStructSize(ctx, typeId, length, at, false);
            var view = _data.Slice(_pos, length);
            _pos += length;
            EndScalarAt(ctx, start);
            return view;
        }

        /// <summary>A block without interpreting it: type id, record size, count and a view of the records.</summary>
        public ReadOnlySpan<byte> ReadRawBlock(out int typeId, out int recordSize, out int count)
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Block)
                throw Mismatch(ctx, "a block", tag);
            _pos++;
            ReadBlockHeader(ctx, out typeId, out recordSize, out count, out int total);
            var view = _data.Slice(_pos, total);
            _pos += total;
            EndScalarAt(ctx, start);
            return view;
        }

        // ------------------------------------------------------------------ extensions

        /// <summary>Reads an extension of the type <see cref="Types"/> has registered for <typeparamref name="T"/>.</summary>
        public T ReadExtension<T>() => ReadExtension(Registry(Ctx).GetExtension<T>());

        /// <summary>Reads an extension of an already resolved type: its converter reads the payload with a nested reader.</summary>
        public T ReadExtension<T>(BJExtensionType<T> type)
        {
            if (type is null) BJThrow.ArgumentNull(nameof(type));
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Extension)
                throw Mismatch(ctx, "an extension", tag);
            _pos++;
            int id = ReadTypeId(ctx);
            if (id != type!.Id)
                throw Error(ctx, BJErrorCode.CustomTypeMismatch, "Expected extension " + type + ", found type " + id + ".", start);
            int length = ReadLength(ctx, ctx.Limits.MaxBinaryBytes, BJLimitKind.BinaryBytes, "Extension");
            int payloadAt = _pos;
            var nested = new BJReader(_data.Slice(payloadAt, length), ctx.Limits, ctx.BaseOffset + payloadAt, ctx.Owner, type.Registry);
            T value;
            try
            {
                value = type.Converter.Read(ref nested);
                nested.Finish();
            }
            finally
            {
                nested.Dispose();
            }
            _pos = payloadAt + length;
            EndScalarAt(ctx, start);
            return value;
        }

        /// <summary>An extension without interpreting it: its type id and a view of its payload.</summary>
        public ReadOnlySpan<byte> ReadRawExtension(out int typeId)
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Extension)
                throw Mismatch(ctx, "an extension", tag);
            _pos++;
            typeId = ReadTypeId(ctx);
            int length = ReadLength(ctx, ctx.Limits.MaxBinaryBytes, BJLimitKind.BinaryBytes, "Extension");
            var view = _data.Slice(_pos, length);
            _pos += length;
            EndScalarAt(ctx, start);
            return view;
        }

        // ------------------------------------------------------------------ converters

        /// <summary>Reads one value with <paramref name="converter"/>, which must read exactly one value.</summary>
        public T Read<T>(BJConverter<T> converter)
        {
            if (converter is null) BJThrow.ArgumentNull(nameof(converter));
            var ctx = Ctx;
            int depth = ctx.Depth;
            int remaining = depth == 0 ? (ctx.RootRead ? 0 : 1) : ctx.Frames[depth - 1].Remaining;
            var value = converter!.Read(ref this);
            ctx = Ctx;
            int after = depth == 0 ? (ctx.RootRead ? 0 : 1) : ctx.Frames[depth - 1].Remaining;
            if (ctx.Depth != depth || after != remaining - 1)
                BJThrow.InvalidOperation(converter.GetType().Name + " must read exactly one complete value.");
            return value;
        }

        // ------------------------------------------------------------------ DOM

        internal BJStruct ReadStructValue()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Struct)
                throw Mismatch(ctx, "a struct", tag);
            _pos++;
            int id = ReadTypeId(ctx);
            int at = _pos;
            int length = ReadLength(ctx, ctx.Limits.MaxBinaryBytes, BJLimitKind.BinaryBytes, "Struct");
            var type = CheckStructSize(ctx, id, length, at, false);
            var data = _data.Slice(_pos, length).ToArray();
            _pos += length;
            EndScalarAt(ctx, start);
            return BJStruct.Wrap(id, data, type);
        }

        internal BJBlock ReadBlockValue()
        {
            var ctx = Ctx;
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Block)
                throw Mismatch(ctx, "a block", tag);
            _pos++;
            var type = ReadBlockHeader(ctx, out int id, out int recordSize, out int count, out int total);
            var data = _data.Slice(_pos, total).ToArray();
            _pos += total;
            EndScalarAt(ctx, start);
            return BJBlock.Wrap(id, recordSize, count, data, type);
        }

        internal BJExtension ReadExtensionValue()
        {
            var ctx = Ctx;
            var payload = ReadRawExtension(out int id).ToArray();
            BJExtensionType? type = null;
            ctx.Types?.TryGetExtension(id, out type);
            return BJExtension.Wrap(id, payload, type);
        }

        // ------------------------------------------------------------------ internals

        private static BJTypeRegistry Registry(BJReadContext ctx) =>
            ctx.Types ?? BJThrow.InvalidOperation<BJTypeRegistry>("This reader has no BJTypeRegistry: create it with one, or pass a resolved type.");

        /// <summary>Validates a typed array of <paramref name="expected"/> elements (at its tag) and returns its data; the position ends after it.</summary>
        private ReadOnlySpan<byte> TypedData(BJReadContext ctx, BJElementType expected, out int count)
        {
            int start = _pos;
            _pos++;
            ValidateTypedArray(ctx, out var elementType, out count, out int dataStart);
            if (elementType != expected)
            {
                _pos = start;
                throw Error(ctx, BJErrorCode.TypeMismatch, "Expected a typed " + BJElementTypes.NameOf(expected) + " array, found " + BJElementTypes.NameOf(elementType) + ".", start);
            }
            return _data.Slice(dataStart, _pos - dataStart);
        }

        private void DecodeInt32(BJReadContext ctx, ReadOnlySpan<byte> data, Span<int> result, int start)
        {
            int p = 0;
            for (int i = 0; i < result.Length; i++)
            {
                BJVarint.TryRead(data, ref p, out ulong v);
                long x = BJVarint.UnZigZag(v);
                if (x < int.MinValue || x > int.MaxValue)
                {
                    _pos = start;
                    throw Error(ctx, BJErrorCode.NumberOutOfRange, x + " (element " + i + ") does not fit in an int.", start);
                }
                result[i] = (int)x;
            }
        }

        /// <summary>Reads a typed numeric array (at its tag) as floats into <paramref name="result"/>, which has its exact count.</summary>
        private int ReadSingleTyped(BJReadContext ctx, Span<float> result, int start)
        {
            _pos++;
            ValidateTypedArray(ctx, out var elementType, out int count, out int dataStart);
            var data = _data.Slice(dataStart, _pos - dataStart);
            switch (elementType)
            {
                case BJElementType.Float32:
                    data.CopyTo(MemoryMarshal.AsBytes(result));
                    break;
                case BJElementType.Float64:
                    for (int i = 0; i < count; i++)
                        result[i] = (float)BitConverter.Int64BitsToDouble(BinaryPrimitives.ReadInt64LittleEndian(data.Slice(8 * i)));
                    break;
                case BJElementType.Int:
                {
                    int p = 0;
                    for (int i = 0; i < count; i++)
                    {
                        BJVarint.TryRead(data, ref p, out ulong v);
                        result[i] = BJVarint.UnZigZag(v);
                    }
                    break;
                }
                default:
                    _pos = start;
                    throw Error(ctx, BJErrorCode.TypeMismatch, "Expected numbers, found a typed " + BJElementTypes.NameOf(elementType) + " array.", start);
            }
            EndScalarAt(ctx, start);
            return count;
        }

        /// <summary>Element count of the typed array at the position (its header is checked; nothing is consumed).</summary>
        private int PeekTypedCount(BJReadContext ctx)
        {
            int start = _pos;
            _pos++;
            try
            {
                ValidateTypedArray(ctx, out _, out int count, out _);
                return count;
            }
            finally
            {
                _pos = start;
            }
        }

        /// <summary>Element count of the array at the position (nothing is consumed).</summary>
        private int PeekArrayCount(BJReadContext ctx, byte tag)
        {
            if (tag >= BJTag.FixArrayFirst && tag <= BJTag.FixArrayLast)
                return tag - BJTag.FixArrayFirst;
            if (tag != BJTag.Array)
                throw Mismatch(ctx, "an array", tag);
            int start = _pos;
            _pos++;
            int at = _pos;
            ulong declared = ReadVarint(ctx);
            int count = CheckCount(ctx, declared, at);
            _pos = start;
            return count;
        }

        private string[] DecodeStrings(ReadOnlySpan<byte> data, int count)
        {
            var result = new string[count];
            int p = 0;
            for (int i = 0; i < count; i++)
            {
                BJVarint.TryRead(data, ref p, out ulong size);
                result[i] = BJUtf8.TryDecode(data.Slice(p, (int)size), false) ?? string.Empty;
                p += (int)size;
            }
            return result;
        }

        /// <summary>Checks the block at the position against <paramref name="type"/>; returns its count and where its records are (nothing is consumed).</summary>
        private int BlockOf<T>(BJReadContext ctx, BJStructType<T> type, out int dataStart, out int total) where T : unmanaged
        {
            if (type is null) BJThrow.ArgumentNull(nameof(type));
            int start = _pos;
            byte tag = StartValue(ctx);
            if (tag != BJTag.Block)
                throw Mismatch(ctx, "a block", tag);
            _pos++;
            ReadBlockHeader(ctx, out int id, out int recordSize, out int count, out total);
            if (id != type!.Id)
                throw Error(ctx, BJErrorCode.CustomTypeMismatch, "Expected a block of " + type + ", found type " + id + ".", start);
            if (recordSize != type.Size)
                throw Error(ctx, BJErrorCode.StructSizeMismatch, "Block of " + type + " with records of " + recordSize + " bytes, the layout has " + type.Size + ".", start);
            dataStart = _pos;
            _pos = start;
            return count;
        }

        /// <summary>Fills a record from an array of numbers or an object with the layout fields (at its tag).</summary>
        private void ReadRecordInto(BJReadContext ctx, BJStructLayout layout, Span<byte> record, byte tag, int start)
        {
            record.Clear();
            if (TokenOf(tag) == BJToken.Array)
            {
                BeginArray(out int n);
                if (n != layout.FieldCount)
                    throw Error(ctx, BJErrorCode.CustomTypeMismatch, "An array of " + n + " numbers for a struct of " + layout.FieldCount + " fields.", start);
                for (int i = 0; i < n; i++)
                    ReadFieldInto(layout[i], record);
                EndArray();
                return;
            }
            BeginObject(out int count);
            if (count != layout.FieldCount)
                throw Error(ctx, BJErrorCode.CustomTypeMismatch, "An object of " + count + " fields for a struct of " + layout.FieldCount + ".", start);
            for (int i = 0; i < count; i++)
            {
                int keyAt = _pos;
                string key = ReadKey();
                int field = layout.IndexOf(key);
                if (field < 0)
                    throw Error(ctx, BJErrorCode.CustomTypeMismatch, "The struct has no field \"" + key + "\".", keyAt);
                // Keys are unique in an object and the counts match, so every field is set once.
                ReadFieldInto(layout[field], record);
            }
            EndObject();
        }

        private void ReadFieldInto(in BJField f, Span<byte> record)
        {
            var b = record.Slice(f.Offset);
            switch (f.Type)
            {
                case BJFieldType.Int8: b[0] = (byte)ReadSByte(); return;
                case BJFieldType.UInt8: b[0] = ReadByte(); return;
                case BJFieldType.Bool8: b[0] = ReadBool() ? (byte)1 : (byte)0; return;
                case BJFieldType.Int16: BinaryPrimitives.WriteInt16LittleEndian(b, ReadInt16()); return;
                case BJFieldType.UInt16: BinaryPrimitives.WriteUInt16LittleEndian(b, ReadUInt16()); return;
                case BJFieldType.Int32: BinaryPrimitives.WriteInt32LittleEndian(b, ReadInt32()); return;
                case BJFieldType.UInt32: BinaryPrimitives.WriteUInt32LittleEndian(b, ReadUInt32()); return;
                case BJFieldType.Int64: BinaryPrimitives.WriteInt64LittleEndian(b, ReadInt64()); return;
                case BJFieldType.UInt64: BinaryPrimitives.WriteUInt64LittleEndian(b, ReadUInt64()); return;
                case BJFieldType.Float32: BinaryPrimitives.WriteInt32LittleEndian(b, BitConverter.SingleToInt32Bits(ReadSingle())); return;
                default: BinaryPrimitives.WriteInt64LittleEndian(b, BitConverter.DoubleToInt64Bits(ReadDouble())); return;
            }
        }
    }
}
