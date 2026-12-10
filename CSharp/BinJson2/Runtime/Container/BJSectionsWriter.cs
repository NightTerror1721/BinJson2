#nullable enable

using System;
using System.Buffers;
using System.Collections.Generic;

namespace BinJson2
{
    /// <summary>
    /// Collects the named sections of a container body (spec/FORMAT.md, section 9.3). Each section is an independent
    /// root, so a writer can be <see cref="BJWriter.Reset"/> and reused for the next one, and a section the
    /// application does not understand can be copied verbatim with <see cref="AddRaw"/>. Encode it with
    /// <see cref="BJContainer.Encode(BJSectionsWriter, in BJEncodeOptions)"/>; <see cref="Dispose"/> returns the buffer.
    /// </summary>
    public sealed class BJSectionsWriter : IDisposable
    {
        public const int MaxNameLength = 32;

        private BJBuffer? _buffer = new BJBuffer(ArrayPool<byte>.Shared, 256);
        private readonly HashSet<string> _names = new HashSet<string>(StringComparer.Ordinal);
        private int _count;

        /// <summary>Sections added so far.</summary>
        public int Count => _count;

        /// <summary>Adds a copy of the complete value in <paramref name="content"/> as section <paramref name="name"/>.</summary>
        public void Add(string name, uint version, BJWriter content)
        {
            if (content is null) BJThrow.ArgumentNull(nameof(content));
            if (!content!.IsComplete)
                BJThrow.InvalidOperation("The writer of section \"" + name + "\" does not hold a complete value.");
            AddRaw(name, version, content.WrittenSpan);
        }

        /// <summary>Adds <paramref name="value"/> as section <paramref name="name"/>.</summary>
        public void Add(string name, uint version, in BJValue value, BJWriterOptions? options = null)
        {
            using var w = new BJWriter(options);
            w.WriteValue(value);
            AddRaw(name, version, w.WrittenSpan);
        }

        /// <summary>
        /// Adds already encoded bytes, such as a section of another file kept as it was. They must be exactly one bare
        /// value; readers reject the file otherwise.
        /// </summary>
        public void AddRaw(string name, uint version, ReadOnlySpan<byte> value)
        {
            var buffer = Buffer;
            ValidateName(name);
            if (value.IsEmpty)
                throw new ArgumentException("A section holds one value; \"" + name + "\" is empty.", nameof(value));
            if (!_names.Add(name))
                BJThrow.InvalidOperation("Section \"" + name + "\" was already added.");

            var span = buffer.GetSpan(1 + MaxNameLength + 2 * BJVarint.MaxBytes + value.Length);
            int n = BJVarint.Write(span, (ulong)name.Length);
            for (int i = 0; i < name.Length; i++)
                span[n++] = (byte)name[i];
            n += BJVarint.Write(span.Slice(n), version);
            n += BJVarint.Write(span.Slice(n), (ulong)value.Length);
            value.CopyTo(span.Slice(n));
            buffer.Advance(n + value.Length);
            _count++;
        }

        /// <summary>Empties the writer to build another body, keeping its buffer.</summary>
        public void Reset()
        {
            Buffer.Reset();
            _names.Clear();
            _count = 0;
        }

        public void Dispose()
        {
            _buffer?.Release();
            _buffer = null;
            _names.Clear();
            _count = 0;
        }

        internal int CountPrefix(Span<byte> destination) => BJVarint.Write(destination, (ulong)_count);

        internal ReadOnlySpan<byte> Entries => Buffer.WrittenSpan;

        private BJBuffer Buffer => _buffer ?? BJThrow.Disposed<BJBuffer>(nameof(BJSectionsWriter));

        /// <summary>1 to 32 characters from [a-z0-9._-].</summary>
        public static bool IsValidName(string? name)
        {
            if (name is null || name.Length == 0 || name.Length > MaxNameLength)
                return false;
            foreach (char c in name)
            {
                if (!IsNameChar(c))
                    return false;
            }
            return true;
        }

        internal static bool IsNameChar(int c) =>
            (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';

        private static void ValidateName(string name)
        {
            if (!IsValidName(name))
                throw new ArgumentException("Section names have 1 to " + MaxNameLength + " characters from [a-z0-9._-]: \"" + name + "\".", nameof(name));
        }
    }
}
