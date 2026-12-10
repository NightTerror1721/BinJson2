#nullable enable

using System;
using System.Security.Cryptography;

namespace BinJson2
{
    /// <summary>
    /// 32-byte key of the container HMAC (spec/FORMAT.md, section 9.2). Where it is kept is the application's business;
    /// the library only uses it. <see cref="Dispose"/> overwrites the bytes with zeros.
    /// </summary>
    public sealed class BJIntegrityKey : IDisposable
    {
        public const int Size = 32;

        private readonly byte[] _key;
        private bool _disposed;

        private BJIntegrityKey(byte[] key) => _key = key;

        private static readonly BJIntegrityKey s_unverified = new BJIntegrityKey(new byte[Size]) { _skipsMac = true };
        private bool _skipsMac;

        /// <summary>
        /// Not a key: readers given it accept a file whether it is signed or not, checking only its xxHash64. For
        /// recovering files signed with a key that was lost (a reinstalled game); never for normal reads. It cannot
        /// be used to write.
        /// </summary>
        public static BJIntegrityKey Unverified => s_unverified;

        /// <summary>True for <see cref="Unverified"/>.</summary>
        public bool SkipsVerification => _skipsMac;

        /// <summary>A copy of <paramref name="key"/>, which must be exactly 32 bytes.</summary>
        public static BJIntegrityKey FromBytes(ReadOnlySpan<byte> key)
        {
            if (key.Length != Size)
                throw new ArgumentException("An integrity key has " + Size + " bytes, not " + key.Length + ".", nameof(key));
            return new BJIntegrityKey(key.ToArray());
        }

        /// <summary>A new random key from the system's cryptographic generator.</summary>
        public static BJIntegrityKey Generate()
        {
            var bytes = new byte[Size];
            using (var rng = RandomNumberGenerator.Create())
                rng.GetBytes(bytes);
            return new BJIntegrityKey(bytes);
        }

        /// <summary>Copies the key to <paramref name="destination"/> (32 bytes), so the application can store it.</summary>
        public void CopyTo(Span<byte> destination)
        {
            if (destination.Length < Size)
                throw new ArgumentException("The destination needs " + Size + " bytes.", nameof(destination));
            KeyBytes.CopyTo(destination);
        }

        public bool IsDisposed => _disposed;

        internal byte[] KeyBytes => _disposed ? BJThrow.Disposed<byte[]>(nameof(BJIntegrityKey)) : _key;

        public void Dispose()
        {
            if (_disposed || _skipsMac)
                return;
            _disposed = true;
            Array.Clear(_key, 0, _key.Length);
        }
    }
}
