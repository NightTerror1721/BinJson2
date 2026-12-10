#nullable enable

using System;
using System.Buffers.Binary;
using System.IO;
using System.Runtime.CompilerServices;

namespace BinJson2
{
    /// <summary>
    /// Writes one bare BinJson 2 value (spec/FORMAT.md, sections 3 to 5, 8) into a buffer rented from a pool.
    /// The output is canonical: the same calls always give the same bytes. Reuse a writer with <see cref="Reset"/>,
    /// which keeps the buffer; <see cref="Dispose"/> returns it to the pool.
    /// Calls out of order (a value without a key inside an object, a count that does not match…) throw
    /// <see cref="InvalidOperationException"/>. Not thread-safe.
    /// </summary>
    public sealed partial class BJWriter : IDisposable
    {
        // Tag + 5-byte varint reserved by containers whose count is not known until they close.
        private const int ReservedHeader = 6;

        private struct Frame
        {
            public bool IsObject;
            public int Declared;      // -1 when unknown
            public int Written;
            public int HeaderPos;
            public bool ExpectingKey;
        }

        private readonly BJWriterOptions _options;
        private readonly BJBuffer _buffer;
        private readonly BJTableWriter _keys = new BJTableWriter();
        private readonly BJTableWriter? _strings;
        private readonly BJKeySetStack _keySets = new BJKeySetStack();
        private Frame[] _frames = new Frame[8];
        private int _depth;
        private bool _rootWritten;
        private bool _disposed;

        public BJWriter() : this(null)
        {
        }

        public BJWriter(BJWriterOptions? options)
        {
            _options = options ?? BJWriterOptions.Default;
            _buffer = new BJBuffer(_options.Pool, _options.InitialCapacity);
            if (_options.InternStrings)
                _strings = new BJTableWriter();
        }

        public BJWriterOptions Options => _options;

        /// <summary>Bytes written so far. Only a complete value (see <see cref="IsComplete"/>) is a valid document.</summary>
        public ReadOnlySpan<byte> WrittenSpan
        {
            get
            {
                EnsureNotDisposed();
                return _buffer.WrittenSpan;
            }
        }

        public int Length => _buffer.Length;

        /// <summary>Open arrays and objects.</summary>
        public int Depth => _depth;

        /// <summary>True when the root value has been written and every container is closed.</summary>
        public bool IsComplete => _rootWritten && _depth == 0;

        /// <summary>A copy of the complete value.</summary>
        public byte[] ToArray()
        {
            EnsureComplete();
            return _buffer.WrittenSpan.ToArray();
        }

        /// <summary>Writes the complete value to <paramref name="stream"/>.</summary>
        public void CopyTo(Stream stream)
        {
            if (stream is null) BJThrow.ArgumentNull(nameof(stream));
            EnsureComplete();
            stream!.Write(_buffer.Array, 0, _buffer.Length);
        }

        /// <summary>Empties the writer (bytes, key and string tables, open containers) and keeps its buffer for the next value.</summary>
        public void Reset()
        {
            EnsureNotDisposed();
            _buffer.Reset();
            _keys.Clear();
            _strings?.Clear();
            _keySets.Reset();
            _depth = 0;
            _rootWritten = false;
        }

        /// <summary>Returns the buffer to the pool. The writer cannot be used afterwards.</summary>
        public void Dispose()
        {
            if (_disposed)
                return;
            _disposed = true;
            _nested?.Dispose();
            _nested = null;
            _buffer.Release();
            _keys.Clear();
            _strings?.Clear();
            _keySets.Reset();
            _depth = 0;
        }

        // ------------------------------------------------------------------ scalars

        public void WriteNull()
        {
            BeforeValue();
            _buffer.WriteByte(BJTag.Null);
            AfterValue();
        }

        public void Write(bool value)
        {
            BeforeValue();
            _buffer.WriteByte(value ? BJTag.True : BJTag.False);
            AfterValue();
        }

        public void Write(sbyte value) => Write((long)value);
        public void Write(byte value) => Write((long)value);
        public void Write(short value) => Write((long)value);
        public void Write(ushort value) => Write((long)value);
        public void Write(int value) => Write((long)value);
        public void Write(uint value) => Write((long)value);

        public void Write(long value)
        {
            BeforeValue();
            WriteIntegerBody(value);
            AfterValue();
        }

        public void Write(ulong value)
        {
            if (value <= long.MaxValue)
            {
                Write((long)value);
                return;
            }
            BeforeValue();
            var span = _buffer.GetSpan(1 + BJVarint.MaxBytes);
            span[0] = BJTag.UIntBig;
            _buffer.Advance(1 + BJVarint.Write(span.Slice(1), value));
            AfterValue();
        }

        public void Write(float value)
        {
            BeforeValue();
            if (_options.CompactIntegralFloats && value > -16777216f && value < 16777216f)
            {
                int asInt = (int)value;
                if (asInt == value && BitConverter.SingleToInt32Bits(value) != int.MinValue)
                {
                    var compact = _buffer.GetSpan(1 + BJVarint.MaxBytes);
                    compact[0] = BJTag.Float32Integral;
                    _buffer.Advance(1 + BJVarint.Write(compact.Slice(1), BJVarint.ZigZag(asInt)));
                    AfterValue();
                    return;
                }
            }
            var span = _buffer.GetSpan(5);
            span[0] = BJTag.Float32;
            BinaryPrimitives.WriteInt32LittleEndian(span.Slice(1), BitConverter.SingleToInt32Bits(value));
            _buffer.Advance(5);
            AfterValue();
        }

        public void Write(double value)
        {
            BeforeValue();
            var span = _buffer.GetSpan(9);
            span[0] = BJTag.Float64;
            BinaryPrimitives.WriteInt64LittleEndian(span.Slice(1), BitConverter.DoubleToInt64Bits(value));
            _buffer.Advance(9);
            AfterValue();
        }

        /// <summary>Writes a string; null writes Null. Throws <see cref="ArgumentException"/> for unpaired surrogates.</summary>
        public void Write(string? value)
        {
            if (value is null)
            {
                WriteNull();
                return;
            }
            int byteCount = value.Length == 0 ? 0 : BJUtf8.GetByteCount(value);
            BeforeValue();
            var strings = _strings;
            if (strings != null && byteCount >= _options.InternMinBytes && byteCount <= _options.InternMaxBytes)
            {
                if (strings.TryGet(value, out int index))
                {
                    var span = _buffer.GetSpan(1 + BJVarint.MaxBytes);
                    span[0] = BJTag.StringRef;
                    _buffer.Advance(1 + BJVarint.Write(span.Slice(1), (ulong)index));
                }
                else
                {
                    strings.Add(value);
                    WriteText(BJTag.StringDef, value, byteCount);
                }
            }
            else if (byteCount <= BJTag.MaxFixStrBytes)
            {
                var span = _buffer.GetSpan(1 + byteCount);
                span[0] = (byte)(BJTag.FixStrFirst + byteCount);
                if (byteCount > 0)
                    BJUtf8.Encode(value, span.Slice(1));
                _buffer.Advance(1 + byteCount);
            }
            else
            {
                WriteText(BJTag.String, value, byteCount);
            }
            AfterValue();
        }

        /// <summary>Writes binary data (tag 0B).</summary>
        public void WriteBinary(ReadOnlySpan<byte> data)
        {
            BeforeValue();
            var span = _buffer.GetSpan(1 + BJVarint.MaxBytes + data.Length);
            span[0] = BJTag.Binary;
            int n = 1 + BJVarint.Write(span.Slice(1), (ulong)data.Length);
            data.CopyTo(span.Slice(n));
            _buffer.Advance(n + data.Length);
            AfterValue();
        }

        public void Write(Guid value)
        {
            BeforeValue();
            var span = _buffer.GetSpan(17);
            span[0] = BJTag.Guid;
            value.TryWriteBytes(span.Slice(1));
            _buffer.Advance(17);
            AfterValue();
        }

        /// <summary>
        /// Writes a timestamp (tag 13). Local times are converted to UTC; <see cref="DateTimeKind.Unspecified"/> is taken
        /// as UTC. Sub-millisecond ticks are dropped (rounded towards the past).
        /// </summary>
        public void Write(DateTime value) => WriteTimestamp(BJTime.ToUnixMilliseconds(value));

        /// <summary>Writes a timestamp given in milliseconds since 1970-01-01T00:00:00Z.</summary>
        public void WriteTimestamp(long unixMilliseconds)
        {
            BeforeValue();
            var span = _buffer.GetSpan(1 + BJVarint.MaxBytes);
            span[0] = BJTag.Timestamp;
            _buffer.Advance(1 + BJVarint.Write(span.Slice(1), BJVarint.ZigZag(unixMilliseconds)));
            AfterValue();
        }

        /// <summary>Writes a DOM tree (always with known counts).</summary>
        public void WriteValue(in BJValue value) => BJDomWriter.Write(this, value, 0);

        public void WriteValue(string key, in BJValue value) { Key(key); WriteValue(value); }

        // ------------------------------------------------------------------ containers

        /// <summary>Opens an array. With a known <paramref name="count"/> the header is final; with -1 it is patched by <see cref="EndArray"/>.</summary>
        public void BeginArray(int count = -1) => BeginContainer(false, count);

        public void EndArray() => EndContainer(false);

        /// <summary>Opens an object. Each field is <see cref="Key"/> followed by one value.</summary>
        public void BeginObject(int count = -1) => BeginContainer(true, count);

        public void EndObject() => EndContainer(true);

        /// <summary>Writes the key of the next field of the current object. A key may appear only once per object.</summary>
        public void Key(string key)
        {
            if (key is null) BJThrow.ArgumentNull(nameof(key));
            EnsureNotDisposed();
            if (_depth == 0 || !_frames[_depth - 1].IsObject)
                BJThrow.InvalidOperation("Key() is only valid inside an object.");
            ref Frame frame = ref _frames[_depth - 1];
            if (!frame.ExpectingKey)
                BJThrow.InvalidOperation("The previous key has no value yet.");
            if (frame.Declared >= 0 && frame.Written >= frame.Declared)
                BJThrow.InvalidOperation("The object already has the " + frame.Declared + " fields it declared.");

            if (_keys.TryGet(key!, out int index))
            {
                if (!_keySets.Add(index))
                    BJThrow.InvalidOperation("Duplicate key \"" + key + "\" in the same object.");
                var span = _buffer.GetSpan(BJVarint.MaxBytes);
                _buffer.Advance(BJVarint.Write(span, (ulong)index << 1));
            }
            else
            {
                int byteCount = key!.Length == 0 ? 0 : BJUtf8.GetByteCount(key);
                index = _keys.Add(key);
                _keySets.Add(index);
                var span = _buffer.GetSpan(BJVarint.MaxBytes + byteCount);
                int n = BJVarint.Write(span, ((ulong)byteCount << 1) | 1);
                if (byteCount > 0)
                    BJUtf8.Encode(key, span.Slice(n));
                _buffer.Advance(n + byteCount);
            }
            frame.ExpectingKey = false;
        }

        // ------------------------------------------------------------------ key + value shortcuts

        public void WriteNull(string key) { Key(key); WriteNull(); }
        public void Write(string key, bool value) { Key(key); Write(value); }
        public void Write(string key, int value) { Key(key); Write((long)value); }
        public void Write(string key, uint value) { Key(key); Write((long)value); }
        public void Write(string key, long value) { Key(key); Write(value); }
        public void Write(string key, ulong value) { Key(key); Write(value); }
        public void Write(string key, float value) { Key(key); Write(value); }
        public void Write(string key, double value) { Key(key); Write(value); }
        public void Write(string key, string? value) { Key(key); Write(value); }
        public void Write(string key, Guid value) { Key(key); Write(value); }
        public void Write(string key, DateTime value) { Key(key); Write(value); }
        public void WriteBinary(string key, ReadOnlySpan<byte> data) { Key(key); WriteBinary(data); }
        public void BeginArray(string key, int count = -1) { Key(key); BeginArray(count); }
        public void BeginObject(string key, int count = -1) { Key(key); BeginObject(count); }

        // ------------------------------------------------------------------ internals

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private void WriteIntegerBody(long value)
        {
            if (value >= 0 && value <= BJTag.MaxFixInt)
            {
                _buffer.WriteByte((byte)(BJTag.FixIntFirst + value));
            }
            else if (value < 0 && value >= BJTag.MinFixNeg)
            {
                _buffer.WriteByte((byte)(value + 256));
            }
            else
            {
                var span = _buffer.GetSpan(1 + BJVarint.MaxBytes);
                span[0] = BJTag.Int;
                _buffer.Advance(1 + BJVarint.Write(span.Slice(1), BJVarint.ZigZag(value)));
            }
        }

        private void WriteText(byte tag, string value, int byteCount)
        {
            var span = _buffer.GetSpan(1 + BJVarint.MaxBytes + byteCount);
            span[0] = tag;
            int n = 1 + BJVarint.Write(span.Slice(1), (ulong)byteCount);
            if (byteCount > 0)
                BJUtf8.Encode(value, span.Slice(n));
            _buffer.Advance(n + byteCount);
        }

        private void BeginContainer(bool isObject, int count)
        {
            if (count < -1)
                BJThrow.ArgumentOutOfRange(nameof(count), "Count must be -1 (unknown) or at least 0.");
            BeforeValue();
            if (_depth >= _options.MaxDepth)
                BJThrow.InvalidOperation("More than " + _options.MaxDepth + " nested arrays/objects (BJWriterOptions.MaxDepth).");

            if (_depth == _frames.Length)
                Array.Resize(ref _frames, _depth * 2);

            int headerPos = _buffer.Length;
            if (count >= 0)
            {
                WriteContainerHeader(isObject, count);
            }
            else
            {
                var span = _buffer.GetSpan(ReservedHeader);
                span[0] = isObject ? BJTag.Object : BJTag.Array;
                span[1] = 0x80;
                span[2] = 0x80;
                span[3] = 0x80;
                span[4] = 0x80;
                span[5] = 0x00;
                _buffer.Advance(ReservedHeader);
            }

            ref Frame frame = ref _frames[_depth++];
            frame.IsObject = isObject;
            frame.Declared = count;
            frame.Written = 0;
            frame.HeaderPos = headerPos;
            frame.ExpectingKey = isObject;
            if (isObject)
                _keySets.Push();
        }

        private void WriteContainerHeader(bool isObject, int count)
        {
            if (count <= BJTag.MaxFixContainerCount)
            {
                _buffer.WriteByte((byte)((isObject ? BJTag.FixObjectFirst : BJTag.FixArrayFirst) + count));
                return;
            }
            var span = _buffer.GetSpan(1 + BJVarint.MaxBytes);
            span[0] = isObject ? BJTag.Object : BJTag.Array;
            _buffer.Advance(1 + BJVarint.Write(span.Slice(1), (ulong)count));
        }

        private void EndContainer(bool isObject)
        {
            EnsureNotDisposed();
            string name = isObject ? "object" : "array";
            if (_depth == 0 || _frames[_depth - 1].IsObject != isObject)
                BJThrow.InvalidOperation("End" + (isObject ? "Object" : "Array") + "() without an open " + name + ".");
            ref Frame frame = ref _frames[_depth - 1];
            if (isObject && !frame.ExpectingKey)
                BJThrow.InvalidOperation("The last key of the object has no value.");
            if (frame.Declared >= 0 && frame.Written != frame.Declared)
                BJThrow.InvalidOperation("The " + name + " declared " + frame.Declared + " entries and has " + frame.Written + ".");

            if (frame.Declared < 0)
            {
                // Patch the reserved header with the canonical one and move the content back.
                int count = frame.Written;
                var array = _buffer.Array;
                int pos = frame.HeaderPos;
                int headerSize;
                if (count <= BJTag.MaxFixContainerCount)
                {
                    array[pos] = (byte)((isObject ? BJTag.FixObjectFirst : BJTag.FixArrayFirst) + count);
                    headerSize = 1;
                }
                else
                {
                    array[pos] = isObject ? BJTag.Object : BJTag.Array;
                    headerSize = 1 + BJVarint.Write(new Span<byte>(array, pos + 1, ReservedHeader - 1), (ulong)count);
                }
                _buffer.Remove(pos + headerSize, ReservedHeader - headerSize);
            }

            if (isObject)
                _keySets.Pop();
            _depth--;
            AfterValue();
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private void BeforeValue()
        {
            if (_disposed)
                BJThrow.Disposed(nameof(BJWriter));
            if (_depth == 0)
            {
                if (_rootWritten)
                    BJThrow.InvalidOperation("A BinJson 2 value has a single root; call Reset() to write another one.");
                return;
            }
            ref Frame frame = ref _frames[_depth - 1];
            if (frame.IsObject)
            {
                if (frame.ExpectingKey)
                    BJThrow.InvalidOperation("Inside an object every value needs a Key() first.");
            }
            else if (frame.Declared >= 0 && frame.Written >= frame.Declared)
            {
                BJThrow.InvalidOperation("The array already has the " + frame.Declared + " elements it declared.");
            }
        }

        [MethodImpl(MethodImplOptions.AggressiveInlining)]
        private void AfterValue()
        {
            if (_depth == 0)
            {
                _rootWritten = true;
                return;
            }
            ref Frame frame = ref _frames[_depth - 1];
            frame.Written++;
            if (frame.IsObject)
                frame.ExpectingKey = true;
        }

        private void EnsureNotDisposed()
        {
            if (_disposed)
                BJThrow.Disposed(nameof(BJWriter));
        }

        private void EnsureComplete()
        {
            EnsureNotDisposed();
            if (!IsComplete)
                BJThrow.InvalidOperation(_depth > 0 ? "There are " + _depth + " arrays/objects still open." : "Nothing has been written.");
        }
    }
}
