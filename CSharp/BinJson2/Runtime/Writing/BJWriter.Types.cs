#nullable enable

using System;
using System.Buffers.Binary;
using System.Runtime.InteropServices;

namespace BinJson2
{
    // Typed arrays, registered types and converters (spec/FORMAT.md, sections 6 and 7).
    public sealed partial class BJWriter
    {
        // Writer of extension payloads, kept for the next one (payloads are independent roots).
        private BJWriter? _nested;

        // ------------------------------------------------------------------ typed arrays

        public void WriteArray(ReadOnlySpan<bool> values)
        {
            BeforeValue();
            int length = (values.Length + 7) >> 3;
            var span = TypedHeader(BJElementType.Bool, values.Length, length);
            span = span.Slice(0, length);
            span.Clear();
            for (int i = 0; i < values.Length; i++)
            {
                if (values[i])
                    span[i >> 3] |= (byte)(1 << (i & 7));
            }
            _buffer.Advance(length);
            AfterValue();
        }

        public void WriteArray(ReadOnlySpan<int> values)
        {
            BeforeValue();
            long total = 0;
            for (int i = 0; i < values.Length; i++)
                total += BJVarint.Size(BJVarint.ZigZag(values[i]));
            int length = CheckedLength(total);
            var span = TypedHeader(BJElementType.Int, values.Length, length);
            int p = 0;
            for (int i = 0; i < values.Length; i++)
                p += BJVarint.Write(span.Slice(p), BJVarint.ZigZag(values[i]));
            _buffer.Advance(length);
            AfterValue();
        }

        public void WriteArray(ReadOnlySpan<long> values)
        {
            BeforeValue();
            long total = 0;
            for (int i = 0; i < values.Length; i++)
                total += BJVarint.Size(BJVarint.ZigZag(values[i]));
            int length = CheckedLength(total);
            var span = TypedHeader(BJElementType.Int, values.Length, length);
            int p = 0;
            for (int i = 0; i < values.Length; i++)
                p += BJVarint.Write(span.Slice(p), BJVarint.ZigZag(values[i]));
            _buffer.Advance(length);
            AfterValue();
        }

        public void WriteArray(ReadOnlySpan<float> values)
        {
            BeforeValue();
            int length = CheckedLength(4L * values.Length);
            var span = TypedHeader(BJElementType.Float32, values.Length, length);
            MemoryMarshal.AsBytes(values).CopyTo(span);
            _buffer.Advance(length);
            AfterValue();
        }

        public void WriteArray(ReadOnlySpan<double> values)
        {
            BeforeValue();
            int length = CheckedLength(8L * values.Length);
            var span = TypedHeader(BJElementType.Float64, values.Length, length);
            MemoryMarshal.AsBytes(values).CopyTo(span);
            _buffer.Advance(length);
            AfterValue();
        }

        /// <summary>A typed string array (never interned). No element may be null; unpaired surrogates throw <see cref="ArgumentException"/>.</summary>
        public void WriteArray(ReadOnlySpan<string> values)
        {
            long total = 0;
            for (int i = 0; i < values.Length; i++)
            {
                var s = values[i];
                if (s is null)
                    throw new ArgumentException("A typed string array cannot hold null (element " + i + ").", nameof(values));
                int bytes = s.Length == 0 ? 0 : BJUtf8.GetByteCount(s);
                total += BJVarint.Size((ulong)bytes) + bytes;
            }
            int length = CheckedLength(total);
            BeforeValue();
            var span = TypedHeader(BJElementType.String, values.Length, length);
            int p = 0;
            for (int i = 0; i < values.Length; i++)
            {
                var s = values[i];
                int bytes = s.Length == 0 ? 0 : BJUtf8.GetByteCount(s);
                p += BJVarint.Write(span.Slice(p), (ulong)bytes);
                if (bytes > 0)
                    p += BJUtf8.Encode(s, span.Slice(p));
            }
            _buffer.Advance(length);
            AfterValue();
        }

        public void WriteArray(ReadOnlySpan<Guid> values)
        {
            BeforeValue();
            int length = CheckedLength(16L * values.Length);
            var span = TypedHeader(BJElementType.Guid, values.Length, length);
            for (int i = 0; i < values.Length; i++)
                values[i].TryWriteBytes(span.Slice(16 * i));
            _buffer.Advance(length);
            AfterValue();
        }

        /// <summary>Writes a DOM typed array.</summary>
        public void WriteTypedArray(BJTypedArray array)
        {
            if (array is null) BJThrow.ArgumentNull(nameof(array));
            switch (array!.ElementType)
            {
                case BJElementType.Bool: WriteArray(array.AsBoolSpan()); return;
                case BJElementType.Int: WriteArray(array.AsInt64Span()); return;
                case BJElementType.Float32: WriteArray(array.AsSingleSpan()); return;
                case BJElementType.Float64: WriteArray(array.AsDoubleSpan()); return;
                case BJElementType.String: WriteArray(array.AsStringSpan()); return;
                default: WriteArray(array.AsGuidSpan()); return;
            }
        }

        public void WriteArray(string key, ReadOnlySpan<bool> values) { Key(key); WriteArray(values); }
        public void WriteArray(string key, ReadOnlySpan<int> values) { Key(key); WriteArray(values); }
        public void WriteArray(string key, ReadOnlySpan<long> values) { Key(key); WriteArray(values); }
        public void WriteArray(string key, ReadOnlySpan<float> values) { Key(key); WriteArray(values); }
        public void WriteArray(string key, ReadOnlySpan<double> values) { Key(key); WriteArray(values); }
        public void WriteArray(string key, ReadOnlySpan<string> values) { Key(key); WriteArray(values); }
        public void WriteArray(string key, ReadOnlySpan<Guid> values) { Key(key); WriteArray(values); }

        // ------------------------------------------------------------------ structs and blocks

        /// <summary>Writes a struct whose type <see cref="BJWriterOptions.Types"/> has registered for <typeparamref name="T"/>.</summary>
        public void WriteStruct<T>(in T value) where T : unmanaged => WriteStruct(Registry().GetStruct<T>(), value);

        /// <summary>Writes a struct of an already resolved type (no lookup).</summary>
        public void WriteStruct<T>(BJStructType<T> type, in T value) where T : unmanaged
        {
            if (type is null) BJThrow.ArgumentNull(nameof(type));
            BeforeValue();
            int size = type!.Size;
            var span = _buffer.GetSpan(1 + 2 * BJVarint.MaxBytes + size);
            span[0] = BJTag.Struct;
            int n = 1 + BJVarint.Write(span.Slice(1), (ulong)type.Id);
            n += BJVarint.Write(span.Slice(n), (ulong)size);
            type.Write(span.Slice(n), value);
            _buffer.Advance(n + size);
            AfterValue();
        }

        /// <summary>Writes a block of structs whose type <see cref="BJWriterOptions.Types"/> has registered for <typeparamref name="T"/>.</summary>
        public void WriteBlock<T>(ReadOnlySpan<T> records) where T : unmanaged => WriteBlock(Registry().GetStruct<T>(), records);

        /// <summary>Writes a block of an already resolved type (no lookup per record).</summary>
        public void WriteBlock<T>(BJStructType<T> type, ReadOnlySpan<T> records) where T : unmanaged
        {
            if (type is null) BJThrow.ArgumentNull(nameof(type));
            WriteBlockBody(type!.Id, type.Size, records.Length, MemoryMarshal.AsBytes(records));
        }

        /// <summary>Writes a struct from its bytes (for example an opaque one being preserved).</summary>
        public void WriteRawStruct(int typeId, ReadOnlySpan<byte> data)
        {
            BJStruct.CheckId(typeId);
            CheckKnownSize(typeId, data.Length);
            BeforeValue();
            var span = _buffer.GetSpan(1 + 2 * BJVarint.MaxBytes + data.Length);
            span[0] = BJTag.Struct;
            int n = 1 + BJVarint.Write(span.Slice(1), (ulong)typeId);
            n += BJVarint.Write(span.Slice(n), (ulong)data.Length);
            data.CopyTo(span.Slice(n));
            _buffer.Advance(n + data.Length);
            AfterValue();
        }

        /// <summary>Writes a block from its bytes: <paramref name="count"/> records of <paramref name="recordSize"/> bytes.</summary>
        public void WriteRawBlock(int typeId, int recordSize, int count, ReadOnlySpan<byte> data)
        {
            BJStruct.CheckId(typeId);
            if (recordSize < 0) BJThrow.ArgumentOutOfRange(nameof(recordSize), "The record size cannot be negative.");
            if (count < 0) BJThrow.ArgumentOutOfRange(nameof(count), "The count cannot be negative.");
            if ((long)recordSize * count != data.Length)
                throw new ArgumentException(count + " records of " + recordSize + " bytes are not " + data.Length + " bytes.", nameof(data));
            CheckKnownSize(typeId, recordSize);
            WriteBlockBody(typeId, recordSize, count, data);
        }

        /// <summary>Writes a DOM struct, block or extension unchanged.</summary>
        public void WriteStruct(BJStruct value)
        {
            if (value is null) BJThrow.ArgumentNull(nameof(value));
            WriteRawStruct(value!.TypeId, value.Data);
        }

        public void WriteBlock(BJBlock value)
        {
            if (value is null) BJThrow.ArgumentNull(nameof(value));
            WriteRawBlock(value!.TypeId, value.RecordSize, value.Count, value.Data);
        }

        public void WriteExtension(BJExtension value)
        {
            if (value is null) BJThrow.ArgumentNull(nameof(value));
            WriteRawExtension(value!.TypeId, value.Payload);
        }

        public void WriteStruct<T>(string key, in T value) where T : unmanaged { Key(key); WriteStruct(value); }
        public void WriteStruct<T>(string key, BJStructType<T> type, in T value) where T : unmanaged { Key(key); WriteStruct(type, value); }
        public void WriteBlock<T>(string key, ReadOnlySpan<T> records) where T : unmanaged { Key(key); WriteBlock(records); }
        public void WriteBlock<T>(string key, BJStructType<T> type, ReadOnlySpan<T> records) where T : unmanaged { Key(key); WriteBlock(type, records); }

        // ------------------------------------------------------------------ extensions

        /// <summary>Writes an extension whose type <see cref="BJWriterOptions.Types"/> has registered for <typeparamref name="T"/>.</summary>
        public void WriteExtension<T>(in T value) => WriteExtension(Registry().GetExtension<T>(), value);

        /// <summary>
        /// Writes an extension of an already resolved type. Its converter writes the payload into a nested writer, as an
        /// independent root with its own key and string tables (canonical, never interned).
        /// </summary>
        public void WriteExtension<T>(BJExtensionType<T> type, in T value)
        {
            if (type is null) BJThrow.ArgumentNull(nameof(type));
            BeforeValue();
            var nested = _nested;
            if (nested is null || nested._options.Types != type!.Registry)
            {
                nested?.Dispose();
                _nested = nested = new BJWriter(BJWriterOptions.ForPayload(type!.Registry, _options.Pool));
            }
            else
            {
                nested.Reset();
            }
            WritePayload(nested, type!, value);
            WriteExtensionBody(type!.Id, nested.WrittenSpan);
            nested.Reset();
            AfterValue();
        }

        /// <summary>Writes an extension from its payload (for example an opaque one being preserved).</summary>
        public void WriteRawExtension(int typeId, ReadOnlySpan<byte> payload)
        {
            BJStruct.CheckId(typeId);
            BeforeValue();
            WriteExtensionBody(typeId, payload);
            AfterValue();
        }

        public void WriteExtension<T>(string key, in T value) { Key(key); WriteExtension(value); }
        public void WriteExtension<T>(string key, BJExtensionType<T> type, in T value) { Key(key); WriteExtension(type, value); }

        /// <summary>Runs the converter of <paramref name="type"/> on an empty writer and checks it wrote one complete value.</summary>
        internal static void WritePayload<T>(BJWriter w, BJExtensionType<T> type, in T value)
        {
            type.Converter.Write(w, value);
            if (!w.IsComplete)
                BJThrow.InvalidOperation("The converter of " + type + " did not write one complete value.");
        }

        // ------------------------------------------------------------------ converters and self-writing types

        /// <summary>Writes <paramref name="value"/> with <paramref name="converter"/>, which must write exactly one value.</summary>
        public void Write<T>(in T value, BJConverter<T> converter)
        {
            if (converter is null) BJThrow.ArgumentNull(nameof(converter));
            int depth = _depth;
            int mark = ValueMark();
            converter!.Write(this, value);
            CheckOneValue(depth, mark, converter.GetType().Name);
        }

        /// <summary>Writes a type that writes itself (one value); null writes Null.</summary>
        public void Write(IBJWritable? value)
        {
            if (value is null)
            {
                WriteNull();
                return;
            }
            int depth = _depth;
            int mark = ValueMark();
            value.WriteTo(this);
            CheckOneValue(depth, mark, value.GetType().Name);
        }

        public void Write<T>(string key, in T value, BJConverter<T> converter) { Key(key); Write(value, converter); }

        /// <summary>Key and value; an <see cref="IBJConditionalWritable"/> whose ShouldWrite is false writes neither.</summary>
        public void Write(string key, IBJWritable? value)
        {
            if (value is IBJConditionalWritable conditional && !conditional.ShouldWrite)
                return;
            Key(key);
            Write(value);
        }

        // ------------------------------------------------------------------ internals

        private BJTypeRegistry Registry() =>
            _options.Types ?? BJThrow.InvalidOperation<BJTypeRegistry>("BJWriterOptions.Types is null: pass the registry, or a resolved type, to write registered types.");

        private void CheckKnownSize(int typeId, int size)
        {
            var types = _options.Types;
            if (types != null && types.TryGetStruct(typeId, out var known) && known.Size != size)
                throw new ArgumentException("Struct " + known + " is " + known.Size + " bytes, not " + size + ".");
        }

        /// <summary>Writes tag, element type, count and length, and returns the free span for the data (Advance is the caller's).</summary>
        private Span<byte> TypedHeader(BJElementType elementType, int count, int length)
        {
            var span = _buffer.GetSpan(2 + 2 * BJVarint.MaxBytes + length);
            span[0] = BJTag.TypedArray;
            span[1] = (byte)elementType;
            int n = 2 + BJVarint.Write(span.Slice(2), (ulong)count);
            n += BJVarint.Write(span.Slice(n), (ulong)length);
            _buffer.Advance(n);
            return span.Slice(n);
        }

        private void WriteBlockBody(int typeId, int recordSize, int count, ReadOnlySpan<byte> data)
        {
            BeforeValue();
            var span = _buffer.GetSpan(1 + 3 * BJVarint.MaxBytes + data.Length);
            span[0] = BJTag.Block;
            int n = 1 + BJVarint.Write(span.Slice(1), (ulong)typeId);
            n += BJVarint.Write(span.Slice(n), (ulong)recordSize);
            n += BJVarint.Write(span.Slice(n), (ulong)count);
            data.CopyTo(span.Slice(n));
            _buffer.Advance(n + data.Length);
            AfterValue();
        }

        private void WriteExtensionBody(int typeId, ReadOnlySpan<byte> payload)
        {
            var span = _buffer.GetSpan(1 + 2 * BJVarint.MaxBytes + payload.Length);
            span[0] = BJTag.Extension;
            int n = 1 + BJVarint.Write(span.Slice(1), (ulong)typeId);
            n += BJVarint.Write(span.Slice(n), (ulong)payload.Length);
            payload.CopyTo(span.Slice(n));
            _buffer.Advance(n + payload.Length);
        }

        private static int CheckedLength(long length)
        {
            if (length > int.MaxValue - 64)
                throw new ArgumentException("Typed array of " + length + " bytes, over 2 GB.");
            return (int)length;
        }

        /// <summary>Values written so far at the current level (the root counts as one).</summary>
        private int ValueMark() => _depth == 0 ? (_rootWritten ? 1 : 0) : _frames[_depth - 1].Written;

        private void CheckOneValue(int depth, int mark, string who)
        {
            if (_depth != depth || ValueMark() != mark + 1)
                BJThrow.InvalidOperation(who + " must write exactly one complete value.");
        }
    }
}
