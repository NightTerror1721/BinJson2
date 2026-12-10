#nullable enable

using System;
using System.Collections.Generic;
using System.IO;

namespace BinJson2.Tests
{
    /// <summary>Thrown by <see cref="MemoryFileSystem"/> to simulate the process or the machine stopping.</summary>
    public sealed class SimulatedCrash : Exception
    {
        public SimulatedCrash(int step) : base("Simulated crash at step " + step) => Step = step;
        public int Step { get; }
    }

    /// <summary>
    /// In-memory files for BJFile tests. Every operation that changes the disk is a numbered step; with
    /// <see cref="CrashAtStep"/> the system stops at that step. A crash in the middle of a write keeps the bytes
    /// written so far, the way a real disk would after a power cut.
    /// </summary>
    internal sealed class MemoryFileSystem : IBJFileSystem
    {
        private readonly Dictionary<string, List<byte>> _files = new Dictionary<string, List<byte>>(StringComparer.Ordinal);

        /// <summary>Step that throws <see cref="SimulatedCrash"/>; 0 never.</summary>
        public int CrashAtStep { get; set; }

        /// <summary>Steps done so far.</summary>
        public int Steps { get; private set; }

        /// <summary>When true, Replace throws PlatformNotSupportedException (the two-move fallback is used).</summary>
        public bool ReplaceUnsupported { get; set; }

        /// <summary>When true, every write stores one byte changed (a bad disk or driver) to test VerifyAfterWrite.</summary>
        public bool CorruptWrites { get; set; }

        public int Flushes { get; private set; }

        public IEnumerable<string> Paths => _files.Keys;

        public byte[] Get(string path) => _files[path].ToArray();

        public void Set(string path, byte[] data) => _files[path] = new List<byte>(data);

        public void Remove(string path) => _files.Remove(path);

        public MemoryFileSystem Clone()
        {
            var copy = new MemoryFileSystem();
            foreach (var pair in _files)
                copy._files[pair.Key] = new List<byte>(pair.Value);
            return copy;
        }

        private void Step()
        {
            Steps++;
            if (CrashAtStep != 0 && Steps == CrashAtStep)
                throw new SimulatedCrash(Steps);
        }

        public bool Exists(string path) => _files.ContainsKey(path);

        public long Length(string path) => _files.TryGetValue(path, out var f) ? f.Count : throw new FileNotFoundException(path);

        public Stream OpenRead(string path, bool async)
        {
            if (!_files.TryGetValue(path, out var f))
                throw new FileNotFoundException("Not found: " + path, path);
            return new MemoryStream(f.ToArray(), writable: false);
        }

        public Stream OpenWrite(string path, bool async)
        {
            Step();
            var file = new List<byte>();
            _files[path] = file;
            return new WriteStream(this, file);
        }

        public void FlushToDisk(Stream stream)
        {
            Step();
            Flushes++;
        }

        public void Replace(string source, string destination, string? backup)
        {
            if (ReplaceUnsupported)
                throw new PlatformNotSupportedException("No File.Replace here.");
            if (!_files.ContainsKey(source) || !_files.ContainsKey(destination))
                throw new FileNotFoundException("Replace needs both files.");
            Step();
            if (backup != null)
                _files[backup] = _files[destination];
            _files[destination] = _files[source];
            _files.Remove(source);
        }

        public void Move(string source, string destination)
        {
            if (!_files.ContainsKey(source))
                throw new FileNotFoundException("Not found: " + source, source);
            if (_files.ContainsKey(destination))
                throw new IOException("Destination exists: " + destination);
            Step();
            _files[destination] = _files[source];
            _files.Remove(source);
        }

        public void Delete(string path)
        {
            if (!_files.ContainsKey(path))
                return;
            Step();
            _files.Remove(path);
        }

        public void Copy(string source, string destination, bool overwrite)
        {
            if (!_files.ContainsKey(source))
                throw new FileNotFoundException("Not found: " + source, source);
            if (!overwrite && _files.ContainsKey(destination))
                throw new IOException("Destination exists: " + destination);
            Step();
            _files[destination] = new List<byte>(_files[source]);
        }

        private sealed class WriteStream : Stream
        {
            private readonly MemoryFileSystem _fs;
            private readonly List<byte> _file;

            public WriteStream(MemoryFileSystem fs, List<byte> file)
            {
                _fs = fs;
                _file = file;
            }

            public override bool CanRead => false;
            public override bool CanSeek => false;
            public override bool CanWrite => true;
            public override long Length => _file.Count;
            public override long Position { get => _file.Count; set => throw new NotSupportedException(); }

            public override void Write(byte[] buffer, int offset, int count)
            {
                // Two steps per write: a crash at the first keeps half of the bytes (a torn write).
                int half = count / 2;
                for (int i = 0; i < half; i++)
                    _file.Add(buffer[offset + i]);
                _fs.Step();
                for (int i = half; i < count; i++)
                    _file.Add(buffer[offset + i]);
                if (_fs.CorruptWrites && count > 0)
                    _file[_file.Count - 1] ^= 0x5A;
                _fs.Step();
            }

            public override void Flush()
            {
            }

            public override int Read(byte[] buffer, int offset, int count) => throw new NotSupportedException();
            public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
            public override void SetLength(long value) => throw new NotSupportedException();
        }
    }
}
