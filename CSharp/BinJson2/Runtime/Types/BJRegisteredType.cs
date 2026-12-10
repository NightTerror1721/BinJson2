#nullable enable

using System;
using System.Runtime.InteropServices;

namespace BinJson2
{
    /// <summary>What kind of registered type a <see cref="BJRegisteredType"/> is.</summary>
    public enum BJTypeKind : byte
    {
        /// <summary>Fixed-size record (tags 10 and, in blocks, 0F).</summary>
        Struct = 1,
        /// <summary>Variable-size payload written by a converter (tag 11).</summary>
        Extension = 2,
    }

    /// <summary>A type of a <see cref="BJTypeRegistry"/>: an id, a name and a kind. Immutable.</summary>
    public abstract class BJRegisteredType
    {
        private protected BJRegisteredType(int id, string name)
        {
            Id = id;
            Name = name;
        }

        /// <summary>Id written in the data (1 to 2^31−1). Structs and extensions share the id space.</summary>
        public int Id { get; }

        /// <summary>Name used by JSON (<c>{"$name":…}</c>): <c>[a-z0-9_]{1,32}</c>.</summary>
        public string Name { get; }

        public abstract BJTypeKind Kind { get; }

        /// <summary>The C# type it is bound to, or null for a type registered without one.</summary>
        public abstract Type? ClrType { get; }

        /// <summary>The registry it belongs to (nested payloads of extensions are written and read with it).</summary>
        public BJTypeRegistry Registry { get; internal set; } = null!;

        public override string ToString() => Kind + " " + Id + " \"" + Name + "\"";
    }

    /// <summary>A registered struct seen without its C# type: id, name and layout.</summary>
    public class BJStructType : BJRegisteredType
    {
        internal BJStructType(int id, string name, BJStructLayout layout) : base(id, name)
        {
            Layout = layout;
        }

        public BJStructLayout Layout { get; }

        /// <summary>Record size in bytes.</summary>
        public int Size => Layout.Size;

        public sealed override BJTypeKind Kind => BJTypeKind.Struct;

        public override Type? ClrType => null;

        /// <summary>For <see cref="BJSelfTest"/>: every field through the layout; null when it works, else the problem.</summary>
        internal virtual string? SelfCheck()
        {
            PatternRecord(out string? problem);
            return problem;
        }

        /// <summary>A record with a distinct valid value in every field, each read back through the layout.</summary>
        private protected byte[] PatternRecord(out string? problem)
        {
            problem = null;
            var record = new byte[Size];
            for (int i = 0; i < Layout.FieldCount; i++)
            {
                BJValue value;
                switch (Layout[i].Type)
                {
                    case BJFieldType.Int8: value = -5 - (i % 100); break;
                    case BJFieldType.UInt8: value = 250 - (i % 100); break;
                    case BJFieldType.Int16: value = -12345 - i; break;
                    case BJFieldType.UInt16: value = 54321 + i; break;
                    case BJFieldType.Int32: value = -123456789 - i; break;
                    case BJFieldType.UInt32: value = 3000000000u + (uint)i; break;
                    case BJFieldType.Int64: value = -1234567890123L - i; break;
                    case BJFieldType.UInt64: value = ulong.MaxValue - (ulong)i; break;
                    case BJFieldType.Float32: value = 1.25f + i; break;
                    case BJFieldType.Float64: value = -2.5 - i; break;
                    default: value = (i & 1) == 0; break;
                }
                Layout.SetField(record, i, value);
                if (!Layout.GetField(record, i).DeepEquals(value))
                    problem ??= "field " + Layout[i] + " reads back " + Layout.GetField(record, i);
            }
            return record;
        }
    }

    /// <summary>
    /// A registered struct bound to an unmanaged C# struct whose memory layout is exactly the record: same fields, same
    /// order, no padding (use <c>[StructLayout(LayoutKind.Sequential, Pack = 1)]</c> when the natural alignment would
    /// add padding). Registration checks the size; the field order is the caller's promise. Values are copied with
    /// <see cref="MemoryMarshal"/>, without unsafe code. Little-endian platforms only (see <see cref="BJVersion.EnsurePlatform"/>).
    /// </summary>
    public sealed class BJStructType<T> : BJStructType where T : unmanaged
    {
        internal BJStructType(int id, string name, BJStructLayout layout) : base(id, name, layout)
        {
            int size = SizeOfT();
            if (size != layout.Size)
                throw new ArgumentException("Struct " + typeof(T).Name + " takes " + size + " bytes in memory and the layout of \"" + name + "\" " + layout.Size +
                                            " (fields in another order, missing, or padding: use StructLayout Pack = 1).");
        }

        public override Type? ClrType => typeof(T);

        /// <summary>Reads one record (at least <see cref="BJStructType.Size"/> bytes; alignment does not matter).</summary>
        public T Read(ReadOnlySpan<byte> record)
        {
            if (record.Length < Size)
                throw new ArgumentException("The record has " + record.Length + " bytes, " + Name + " needs " + Size + ".", nameof(record));
            return MemoryMarshal.Read<T>(record);
        }

        /// <summary>Writes one record into <paramref name="record"/> (at least <see cref="BJStructType.Size"/> bytes).</summary>
        public void Write(Span<byte> record, in T value)
        {
            if (record.Length < Size)
                throw new ArgumentException("The record has " + record.Length + " bytes, " + Name + " needs " + Size + ".", nameof(record));
            T copy = value;
            MemoryMarshal.Write(record, ref copy);
        }

        internal override string? SelfCheck()
        {
            var record = PatternRecord(out string? problem);
            if (problem != null)
                return problem;
            var value = Read(record);
            var back = new byte[Size];
            Write(back, value);
            return back.AsSpan().SequenceEqual(record) ? null : typeof(T).Name + " does not keep the record: " + BJHex.Encode(record) + " came back " + BJHex.Encode(back);
        }

        internal static int SizeOfT()
        {
            Span<T> one = stackalloc T[1];
            return MemoryMarshal.AsBytes(one).Length;
        }
    }

    /// <summary>
    /// A registered extension without a converter: its payload is kept and written as raw bytes, and JSON shows it as
    /// <c>{"$name":{"$bin":"…"}}</c>.
    /// </summary>
    public class BJExtensionType : BJRegisteredType
    {
        internal BJExtensionType(int id, string name) : base(id, name)
        {
        }

        public sealed override BJTypeKind Kind => BJTypeKind.Extension;

        public override Type? ClrType => null;

        /// <summary>True when the payload is a bare BinJson 2 value (extensions with a converter).</summary>
        public virtual bool PayloadIsValue => false;
    }

    /// <summary>
    /// A registered extension whose payload is written and read by a <see cref="BJConverter{T}"/>, as an independent
    /// bare BinJson 2 value (own key and string tables). JSON shows that value: <c>{"$name":…}</c>.
    /// </summary>
    public sealed class BJExtensionType<T> : BJExtensionType
    {
        internal BJExtensionType(int id, string name, BJConverter<T> converter) : base(id, name)
        {
            Converter = converter;
        }

        public BJConverter<T> Converter { get; }

        public override Type? ClrType => typeof(T);

        public override bool PayloadIsValue => true;
    }
}
