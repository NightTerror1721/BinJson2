#nullable enable

using System;
using System.IO;

namespace BinJson2
{
    /// <summary>
    /// The file operations <see cref="BJFile"/> uses. Tests replace it with an in-memory system that can fail at any
    /// step, to prove that an interrupted atomic write always leaves a readable copy.
    /// </summary>
    internal interface IBJFileSystem
    {
        bool Exists(string path);
        long Length(string path);
        Stream OpenRead(string path, bool async);
        /// <summary>Creates or truncates.</summary>
        Stream OpenWrite(string path, bool async);
        /// <summary>Writes buffered data through to the disk (FileStream.Flush(true)).</summary>
        void FlushToDisk(Stream stream);
        /// <summary>File.Replace: <paramref name="source"/> becomes <paramref name="destination"/>, whose old content moves to <paramref name="backup"/> (deleted when null).</summary>
        void Replace(string source, string destination, string? backup);
        /// <summary>Fails if <paramref name="destination"/> exists.</summary>
        void Move(string source, string destination);
        /// <summary>Does nothing when the file does not exist.</summary>
        void Delete(string path);
        void Copy(string source, string destination, bool overwrite);
    }

    /// <summary>The real file system (System.IO).</summary>
    internal sealed class BJPhysicalFileSystem : IBJFileSystem
    {
        private const int BufferSize = 64 * 1024;

        public bool Exists(string path) => File.Exists(path);

        public long Length(string path) => new FileInfo(path).Length;

        public Stream OpenRead(string path, bool async) =>
            new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, BufferSize,
                async ? FileOptions.Asynchronous | FileOptions.SequentialScan : FileOptions.SequentialScan);

        public Stream OpenWrite(string path, bool async) =>
            new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None, BufferSize,
                async ? FileOptions.Asynchronous : FileOptions.None);

        public void FlushToDisk(Stream stream)
        {
            if (stream is FileStream fs)
                fs.Flush(true);
            else
                stream.Flush();
        }

        public void Replace(string source, string destination, string? backup) =>
            File.Replace(source, destination, backup, ignoreMetadataErrors: true);

        public void Move(string source, string destination) => File.Move(source, destination);

        public void Delete(string path)
        {
            if (File.Exists(path))
                File.Delete(path);
        }

        public void Copy(string source, string destination, bool overwrite) => File.Copy(source, destination, overwrite);
    }
}
