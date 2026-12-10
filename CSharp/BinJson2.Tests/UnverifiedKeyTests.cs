#nullable enable

using System;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary><see cref="BJIntegrityKey.Unverified"/> reads signed and unsigned files by their hash alone, and never writes.</summary>
    public sealed class UnverifiedKeyTests
    {
        private static readonly BJFourCC Kind = new BJFourCC("TEST");

        private static byte[] Signed(BJIntegrityKey key) =>
            BJContainer.Encode((BJValue)"data", new BJEncodeOptions(Kind, 1, key: key));

        [Test]
        public void ReadsAFileSignedWithALostKey()
        {
            using var lost = BJIntegrityKey.Generate();
            var file = Signed(lost);
            using var other = BJIntegrityKey.Generate();
            var e = Assert.Throws<BJFormatException>(() => BJContainer.Decode(file, default, other, Kind).Dispose());
            Assert.AreEqual(BJErrorCode.HmacMismatch, e!.Code);

            using var doc = BJContainer.Decode(file, default, BJIntegrityKey.Unverified, Kind);
            Assert.AreEqual("data", doc.ReadRoot().AsString());
        }

        [Test]
        public void StillRejectsADamagedFile()
        {
            using var key = BJIntegrityKey.Generate();
            var file = Signed(key);
            file[file.Length - 1] ^= 1;
            var e = Assert.Throws<BJFormatException>(() => BJContainer.Decode(file, default, BJIntegrityKey.Unverified, Kind).Dispose());
            Assert.AreEqual(BJErrorCode.HashMismatch, e!.Code);
        }

        [Test]
        public void CannotWriteAndSurvivesDispose()
        {
            Assert.Throws<ArgumentException>(() => Signed(BJIntegrityKey.Unverified));
            BJIntegrityKey.Unverified.Dispose();
            Assert.IsFalse(BJIntegrityKey.Unverified.IsDisposed);
        }
    }
}
