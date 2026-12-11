#nullable enable

using System;
using System.Buffers.Binary;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>
    /// Strict raw-Deflate acceptance (SPEC-001, spec/FORMAT.md section 9.4 step 7): a compressed body must end with
    /// a BFINAL=1 block even when DeflateStream happens to produce exactly the declared number of bytes. Also locks
    /// the streams that must still be accepted: stored/fixed/dynamic blocks, trailing bytes and empty input.
    /// </summary>
    public sealed class DeflateValidationTests
    {
        // The shared invalid vector: stored block with BFINAL=0, LEN=1, NLEN=FEFF, byte 40.
        private const string NoFinalBlockFile =
            "424a3200010100000000000000000000060000000100000027f8640145c95eff000100feff40";

        // Known-answer raw streams from independent encoders (Python zlib, RFC 1951 examples).
        private const string StoredAbc = "010300fcff616263";
        private const string FixedAbc = "4b4c4a0600";
        private const string FixedEmpty = "0300";
        private const string FixedHello = "f348cdc9c9d75170494dcb492c49550400";
        // 270 bytes of repeated text: a fixed-Huffman block with match copies (distance decoding).
        private const string FixedRepeat = "4bcacccb2acecf3352481a6518290000";
        private const string DynamicLorem =
            "35904b4e43310c45b7721750bd55c08c196201c6718ba5244e13bbeaf271fa60968f7d3fe7c3" +
            "a634e858d150acdac4520735f10bd8fa1276f198a0a243176bbf41aafa814f29b900d158cd0a5" +
            "cdac865edac454b7447382a7da73cc44f6941a35b2750d57bd0812f87746da98da6fbf0c82bb50b" +
            "eea10bdd96cf2890a74c562757eb885aa9b19dca7b48976ea797a48e1c8650066f99c9ce0269957" +
            "1dfb624850b74462639bb6ac79431e5477a9199c5f3e1613546da49c6c9a690b504acb5fe13ca428" +
            "16bdc941c7d07c2a099979807de9f2cc32536c66460cc249c731c430bf9dec816639a16e989786d5" +
            "269ca5107eddeb0eb5559094596ccfddbacee18b40169e2587f5ca31dbf";

        // ------------------------------------------------------------------ the regression

        [Test]
        public void RejectsTheSharedNoFinalBlockFile()
        {
            var file = BJHex.Decode(NoFinalBlockFile);
            var e = Assert.Throws<BJFormatException>(() => BJContainer.Decode(file).Dispose());
            Assert.AreEqual(BJErrorCode.DecompressionFailed, e!.Code, e.Message);
            Assert.AreEqual(32, e.Offset, "the body offset");

            Assert.IsFalse(BJContainer.TryDecode(file, BJReadLimits.Default, null, null, out var doc, out var error));
            Assert.IsNull(doc);
            Assert.AreEqual(BJErrorCode.DecompressionFailed, error!.Code);
        }

        [Test]
        public void RejectsStoredBlockWithoutFinalBlock()
        {
            // The same shape built through the header helper: 00 01 00 fe ff 40 inflates to the one byte 40.
            AssertDecompressionFailed("000100feff40", 1);
        }

        [Test]
        public void RejectsZeroLengthStoredBlockWithoutFinalBlock()
        {
            // A stored block with BFINAL=0 and LEN=0 still has no final block (the C++ port has the same case).
            AssertDecompressionFailed("00", 0);
        }

        [Test]
        public void RejectsMissingFinalBlockInFixedShape()
        {
            // Fixed-Huffman "abc" with BFINAL cleared; the remaining bits cannot form a complete final block.
            AssertScanIsNotComplete("4a4c4a0600");
        }

        [Test]
        public void RejectsMissingFinalBlockInDynamicShape()
        {
            var cleared = BJHex.Decode(DynamicLorem);
            cleared[0] &= 0xFE; // BFINAL is the first bit of the stream
            AssertScanIsNotComplete(BJHex.Encode(cleared));
        }

        // ------------------------------------------------------------------ still accepted

        [TestCase("deflate")]
        [TestCase("all_flags")]
        public void AcceptsCompressedContainerVectors(string name)
        {
            var vector = Vectors.Find("containers.json", name);
            var bytes = BJHex.Decode((string)TestJson.Get(vector, "hex")!);
            using var key = TestJson.Get(vector, "hmacKey") is string hex
                ? BJIntegrityKey.FromBytes(BJHex.Decode(hex))
                : null;
            using var doc = BJContainer.Decode(bytes, BJReadLimits.Default, key);
            Assert.IsTrue(doc.Header.IsCompressed);
        }

        [Test]
        public void AcceptsTrailingBytesAfterTheFinalBlock()
        {
            using var doc = BJContainer.Decode(Container(FixedAbc + "ffff", 3), BJReadLimits.Default, null, null,
                validateValues: false);
            CollectionAssert.AreEqual(new byte[] { (byte)'a', (byte)'b', (byte)'c' }, doc.Body.ToArray());
            AssertScanIsComplete(FixedAbc + "ffff");
        }

        [Test]
        public void AcceptsEmptyInputWithZeroDecodedLength()
        {
            // DeflateStream returns an empty document for empty input; the reference keeps that one behaviour.
            using var doc = BJContainer.Decode(Container("", 0), BJReadLimits.Default, null, null, validateValues: false);
            Assert.AreEqual(0, doc.Body.Length);

            // A real empty stream (fixed-Huffman final block with only end-of-block) is also valid.
            using var empty = BJContainer.Decode(Container(FixedEmpty, 0), BJReadLimits.Default, null, null,
                validateValues: false);
            Assert.AreEqual(0, empty.Body.Length);
        }

        // ------------------------------------------------------------------ the other rejections stay

        [Test]
        public void RejectsShortOutput()
        {
            AssertDecompressionFailed(FixedAbc, 4);
        }

        [Test]
        public void RejectsExtraOutput()
        {
            AssertDecompressionFailed(FixedAbc, 2);
        }

        [Test]
        public void RejectsTruncatedStream()
        {
            AssertDecompressionFailed("f348cd", 15);
            AssertScanIsNotComplete("f348cd");
        }

        [Test]
        public void RejectsGarbage()
        {
            AssertDecompressionFailed("ffffffff", 0);
            AssertScanIsNotComplete("ffffffff");
        }

        [Test]
        public void RejectsZlibWrappedStream()
        {
            // Raw Deflate only: Python zlib.compress(b"abc") with the zlib header is not a raw stream.
            AssertDecompressionFailed("789c4b4c4a0600024d0127", 3);
        }

        // ------------------------------------------------------------------ validator shapes

        [TestCase(StoredAbc)]
        [TestCase(FixedAbc)]
        [TestCase(FixedEmpty)]
        [TestCase(FixedHello)]
        [TestCase(FixedRepeat)]
        [TestCase(DynamicLorem)]
        public void AcceptsEveryBlockType(string hex) => AssertScanIsComplete(hex);

        [Test]
        public void AcceptsTrailingBytesAfterTheFinalBlockWhenScanning()
        {
            AssertScanIsComplete(StoredAbc + "00ff");
            AssertScanIsComplete(FixedAbc + "ffff");
        }

        [Test]
        public void ScanAcceptsACompleteStreamFollowedByGarbage()
        {
            // The scan stops at the final block, so even bytes that are not a stream are ignored.
            AssertScanIsComplete(FixedHello + "deadbeef");
        }

        // ------------------------------------------------------------------ helpers

        private static void AssertDecompressionFailed(string compressedHex, int decoded, long offset = 32)
        {
            var file = Container(compressedHex, decoded);
            var e = Assert.Throws<BJFormatException>(() =>
                BJContainer.Decode(file, BJReadLimits.Default, null, null, validateValues: false).Dispose());
            Assert.AreEqual(BJErrorCode.DecompressionFailed, e!.Code, e.Message);
            Assert.AreEqual(offset, e.Offset, e.Message);

            Assert.IsFalse(BJContainer.TryDecode(file, BJReadLimits.Default, null, null, out var doc, out var error,
                validateValues: false));
            Assert.IsNull(doc);
            Assert.AreEqual(BJErrorCode.DecompressionFailed, error!.Code);
        }

        private static void AssertScanIsComplete(string compressedHex) =>
            Assert.AreEqual(BJDeflateScanResult.Complete, BJDeflateValidator.Scan(BJHex.Decode(compressedHex)));

        private static void AssertScanIsNotComplete(string compressedHex) =>
            Assert.AreNotEqual(BJDeflateScanResult.Complete, BJDeflateValidator.Scan(BJHex.Decode(compressedHex)));

        /// <summary>A Deflate container around <paramref name="compressedHex"/>, with a valid xxHash64.</summary>
        private static byte[] Container(string compressedHex, int decoded)
        {
            var compressed = BJHex.Decode(compressedHex);
            var header = new BJHeader(BJVersion.Container, BJHeaderFlags.Deflate, BJFourCC.None, 0,
                (uint)compressed.Length, (uint)decoded, 0);
            var file = new byte[header.BodyOffset + compressed.Length];
            header.WriteWithoutHash(file);
            compressed.AsSpan().CopyTo(file.AsSpan(header.BodyOffset));

            var hash = new XxHash64(0);
            hash.Append(file.AsSpan(0, 24));
            hash.Append(file.AsSpan(header.BodyOffset));
            BinaryPrimitives.WriteUInt64LittleEndian(file.AsSpan(24), hash.Digest());
            return file;
        }
    }
}
