#nullable enable

using System;
using System.Buffers;
using System.Collections.Generic;

namespace BinJson2
{
    /// <summary>
    /// An opened and verified BinJson 2 file (<see cref="BJContainer.Decode"/>, <see cref="BJFile.Read"/>). It holds
    /// the decoded body in a pooled buffer: read it with <see cref="CreateReader()"/> or as a tree with
    /// <see cref="ReadRoot"/>, or section by section when the file has sections. <see cref="Dispose"/> returns the
    /// buffer; readers created from the document throw <see cref="ObjectDisposedException"/> afterwards.
    /// Not thread-safe.
    /// </summary>
    public sealed class BJDocument : IDisposable
    {
        private byte[]? _array;
        private readonly int _offset;
        private readonly int _length;
        private readonly BJReadLimits _limits;
        private BJSectionInfo[] _sections = Array.Empty<BJSectionInfo>();

        private readonly BJTypeRegistry? _types;

        internal BJDocument(in BJHeader header, byte[] array, int offset, int length, in BJReadLimits limits, BJTypeRegistry? types)
        {
            _types = types?.Seal();
            Header = header;
            _array = array;
            _offset = offset;
            _length = length;
            _limits = limits;
        }

        public BJHeader Header { get; }

        public BJFourCC Kind => Header.Kind;

        public uint ContentVersion => Header.ContentVersion;

        public bool HasSections => Header.HasSections;

        public BJReadLimits Limits => _limits;

        /// <summary>The registered types its readers know, or null.</summary>
        public BJTypeRegistry? Types => _types;

        public bool IsDisposed => _array is null;

        /// <summary>The decoded body: one bare value, or the section list when <see cref="HasSections"/>.</summary>
        public ReadOnlySpan<byte> Body => new ReadOnlySpan<byte>(Buffer, _offset, _length);

        // ------------------------------------------------------------------ root

        /// <summary>A reader over the root value. Only for files without sections.</summary>
        public BJReader CreateReader()
        {
            EnsureNoSections();
            return new BJReader(Body, _limits, 0, this, _types);
        }

        /// <summary>The root value as a tree. Only for files without sections.</summary>
        public BJValue ReadRoot()
        {
            EnsureNoSections();
            return ReadTree(Body, 0);
        }

        // ------------------------------------------------------------------ sections

        public int SectionCount => _sections.Length;

        /// <summary>Sections in file order.</summary>
        public BJSectionInfo GetSection(int index)
        {
            EnsureNotDisposed();
            return _sections[index];
        }

        public bool TryGetSection(string name, out BJSectionInfo section)
        {
            EnsureNotDisposed();
            foreach (var s in _sections)
            {
                if (string.Equals(s.Name, name, StringComparison.Ordinal))
                {
                    section = s;
                    return true;
                }
            }
            section = default;
            return false;
        }

        public bool HasSection(string name) => TryGetSection(name, out _);

        /// <summary>A reader over section <paramref name="name"/>; <see cref="KeyNotFoundException"/> when there is none.</summary>
        public BJReader CreateReader(string name)
        {
            var s = Find(name);
            return new BJReader(Body.Slice(s.Offset, s.Length), _limits, s.Offset, this, _types);
        }

        /// <summary>Section <paramref name="name"/> as a tree.</summary>
        public BJValue ReadSection(string name)
        {
            var s = Find(name);
            return ReadTree(Body.Slice(s.Offset, s.Length), s.Offset);
        }

        /// <summary>The bytes of section <paramref name="name"/> (one bare value), valid until the document is disposed. Used to copy a section verbatim.</summary>
        public ReadOnlySpan<byte> GetRawSection(string name)
        {
            var s = Find(name);
            return Body.Slice(s.Offset, s.Length);
        }

        public void Dispose()
        {
            var array = _array;
            if (array is null)
                return;
            _array = null;
            _sections = Array.Empty<BJSectionInfo>();
            ArrayPool<byte>.Shared.Return(array);
        }

        // ------------------------------------------------------------------ opening

        /// <summary>Parses the section list (spec/FORMAT.md, section 9.3).</summary>
        internal void IndexSections()
        {
            if (!HasSections)
                return;
            var body = Body;
            int pos = 0;
            ulong count = ReadVarint(body, ref pos);
            if (count > (ulong)_limits.MaxSections)
                throw new BJFormatException(BJErrorCode.LimitExceeded, count + " sections over the limit of " + _limits.MaxSections + ".",
                    0, "$", BJLimitKind.Sections);
            // Every section takes at least 4 bytes (name length, a name byte, version, length) plus its value.
            if (count > (ulong)(body.Length - pos) / 4)
                throw new BJFormatException(BJErrorCode.Truncated, count + " sections cannot fit in " + body.Length + " bytes.", pos, "$");

            var sections = new BJSectionInfo[(int)count];
            for (int i = 0; i < sections.Length; i++)
            {
                int start = pos;
                ulong nameLength = ReadVarint(body, ref pos);
                if (nameLength == 0 || nameLength > BJSectionsWriter.MaxNameLength)
                    throw new BJFormatException(BJErrorCode.BadSection, "Section name of " + nameLength + " bytes (1 to 32 allowed).", start, "$");
                if ((ulong)(body.Length - pos) < nameLength)
                    throw new BJFormatException(BJErrorCode.Truncated, "Section name cut short.", pos, "$");
                var nameBytes = body.Slice(pos, (int)nameLength);
                foreach (byte b in nameBytes)
                {
                    if (!BJSectionsWriter.IsNameChar(b))
                        throw new BJFormatException(BJErrorCode.BadSection, "Section name with byte 0x" + b.ToString("X2") + " (only [a-z0-9._-]).", pos, "$");
                }
                pos += (int)nameLength;
                string name = AsciiString(nameBytes);

                ulong version = ReadVarint(body, ref pos);
                if (version > uint.MaxValue)
                    throw new BJFormatException(BJErrorCode.BadSection, "Section \"" + name + "\" version over 2^32.", pos, "$");
                int lengthAt = pos;
                ulong length = ReadVarint(body, ref pos);
                if (length > (ulong)(body.Length - pos))
                    throw new BJFormatException(BJErrorCode.Truncated,
                        "Section \"" + name + "\" declares " + length + " bytes, " + (body.Length - pos) + " left.", lengthAt, "$");
                if (length == 0)
                    throw new BJFormatException(BJErrorCode.Truncated, "Section \"" + name + "\" is empty; it must hold one value.", lengthAt, "$");

                for (int j = 0; j < i; j++)
                {
                    if (string.Equals(sections[j].Name, name, StringComparison.Ordinal))
                        throw new BJFormatException(BJErrorCode.BadSection, "Section \"" + name + "\" appears twice.", start, "$");
                }
                sections[i] = new BJSectionInfo(name, (uint)version, pos, (int)length);
                pos += (int)length;
            }
            if (pos != body.Length)
                throw new BJFormatException(BJErrorCode.TrailingBytes, (body.Length - pos) + " bytes after the last section.", pos, "$");
            _sections = sections;
        }

        /// <summary>Reads every value once (skipping, without building anything), so bad data fails on open.</summary>
        internal void ValidateValues()
        {
            if (!HasSections)
            {
                Validate(Body, 0);
                return;
            }
            foreach (var s in _sections)
                Validate(Body.Slice(s.Offset, s.Length), s.Offset);
        }

        private void Validate(ReadOnlySpan<byte> value, int offset)
        {
            var r = new BJReader(value, _limits, offset, this, _types);
            try
            {
                r.Skip();
                r.Finish();
            }
            finally
            {
                r.Dispose();
            }
        }

        private BJValue ReadTree(ReadOnlySpan<byte> value, int offset)
        {
            var r = new BJReader(value, _limits, offset, this, _types);
            try
            {
                var tree = r.ReadValue();
                r.Finish();
                return tree;
            }
            finally
            {
                r.Dispose();
            }
        }

        // ------------------------------------------------------------------ helpers

        private byte[] Buffer => _array ?? BJThrow.Disposed<byte[]>(nameof(BJDocument));

        private void EnsureNotDisposed()
        {
            if (_array is null)
                BJThrow.Disposed(nameof(BJDocument));
        }

        private void EnsureNoSections()
        {
            EnsureNotDisposed();
            if (HasSections)
                BJThrow.InvalidOperation("The file has sections; read them by name.");
        }

        private BJSectionInfo Find(string name)
        {
            if (!TryGetSection(name, out var s))
                throw new KeyNotFoundException("The file has no section \"" + name + "\".");
            return s;
        }

        private static ulong ReadVarint(ReadOnlySpan<byte> data, ref int pos)
        {
            int at = pos;
            int status = BJVarint.TryRead(data, ref pos, out ulong value);
            if (status == BJVarint.Truncated)
                throw new BJFormatException(BJErrorCode.Truncated, "Section list cut short.", at, "$");
            if (status == BJVarint.Overflow)
                throw new BJFormatException(BJErrorCode.VarintOverflow, "Varint longer than 10 bytes.", at, "$");
            return value;
        }

        private static string AsciiString(ReadOnlySpan<byte> bytes)
        {
            Span<char> chars = stackalloc char[bytes.Length];
            for (int i = 0; i < bytes.Length; i++)
                chars[i] = (char)bytes[i];
            return new string(chars);
        }
    }
}
