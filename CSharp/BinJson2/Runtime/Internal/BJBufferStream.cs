#nullable enable

using System;
using System.IO;

namespace BinJson2
{
    /// <summary>Write-only stream into a pooled <see cref="BJBuffer"/> (the Deflate output), so compressing does not grow a MemoryStream.</summary>
    internal sealed class BJBufferStream : Stream
    {
        private readonly BJBuffer _buffer;

        public BJBufferStream(BJBuffer buffer) => _buffer = buffer;

        public override bool CanRead => false;
        public override bool CanSeek => false;
        public override bool CanWrite => true;
        public override long Length => _buffer.Length;

        public override long Position
        {
            get => _buffer.Length;
            set => throw new NotSupportedException();
        }

        public override void Write(byte[] buffer, int offset, int count) => Write(new ReadOnlySpan<byte>(buffer, offset, count));

        public override void Write(ReadOnlySpan<byte> buffer)
        {
            buffer.CopyTo(_buffer.GetSpan(buffer.Length));
            _buffer.Advance(buffer.Length);
        }

        public override void WriteByte(byte value) => _buffer.WriteByte(value);

        public override void Flush()
        {
        }

        public override int Read(byte[] buffer, int offset, int count) => throw new NotSupportedException();
        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
        public override void SetLength(long value) => throw new NotSupportedException();
    }
}
