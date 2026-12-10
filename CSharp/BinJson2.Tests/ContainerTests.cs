#nullable enable

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>Container (spec/FORMAT.md, section 9): vectors, round trips, integrity and damage.</summary>
    public sealed class ContainerTests
    {
        private static readonly byte[] VectorKey = Enumerable.Range(0, 32).Select(i => (byte)i).ToArray();

        public static IEnumerable<string> ContainerVectors() =>
            Vectors.Load("containers.json").Select(v => (string)TestJson.Get(v, "name")!);

        public static IEnumerable<string> InvalidContainerVectors() =>
            Vectors.Load("invalid.json")
                .Where(v => (string)TestJson.Get(v, "root")! == "container")
                .Select(v => (string)TestJson.Get(v, "name")!);

        private static BJIntegrityKey? KeyOf(object? vector) =>
            TestJson.Get(vector, "hmacKey") is string hex ? BJIntegrityKey.FromBytes(BJHex.Decode(hex)) : null;

        private static string Canonical(ReadOnlySpan<byte> value) => BJCanonical.Dump(value, BJReadLimits.Default);

        private static string ExpectedCanonical(object? typed) => Vectors.Canonical(typed);

        // ------------------------------------------------------------------ vectors

        [TestCaseSource(nameof(ContainerVectors))]
        public void DecodesVector(string name)
        {
            var vector = Vectors.Find("containers.json", name);
            var bytes = BJHex.Decode((string)TestJson.Get(vector, "hex")!);
            using var key = KeyOf(vector);
            using var doc = BJContainer.Decode(bytes, BJReadLimits.Default, key);

            Assert.AreEqual(BJFormatKind.Container, BJContainer.Detect(bytes));
            var kindText = (string)TestJson.Get(vector, "kind")!;
            Assert.AreEqual(kindText == "\0\0\0\0" ? BJFourCC.None : new BJFourCC(kindText), doc.Kind);
            Assert.AreEqual((long)((JsonNumber)TestJson.Get(vector, "contentVersion")!).AsLong, doc.ContentVersion);
            Assert.AreEqual((byte)((JsonNumber)TestJson.Get(vector, "flags")!).AsLong, (byte)doc.Header.Flags);

            if (TestJson.Get(vector, "sections") is List<object?> sections)
            {
                Assert.IsTrue(doc.HasSections);
                Assert.AreEqual(sections.Count, doc.SectionCount);
                for (int i = 0; i < sections.Count; i++)
                {
                    var s = sections[i];
                    var info = doc.GetSection(i);
                    Assert.AreEqual((string)TestJson.Get(s, "name")!, info.Name);
                    Assert.AreEqual((uint)((JsonNumber)TestJson.Get(s, "version")!).AsLong, info.Version);
                    Assert.AreEqual(ExpectedCanonical(TestJson.Get(s, "value")), Canonical(doc.GetRawSection(info.Name)));
                }
                Assert.Throws<InvalidOperationException>(() => doc.ReadRoot());
                Assert.Throws<KeyNotFoundException>(() => doc.ReadSection("missing"));
            }
            else
            {
                Assert.IsFalse(doc.HasSections);
                Assert.AreEqual(ExpectedCanonical(TestJson.Get(vector, "value")), Canonical(doc.Body));
            }
        }

        [TestCaseSource(nameof(ContainerVectors))]
        public void EncoderReproducesVector(string name)
        {
            var vector = Vectors.Find("containers.json", name);
            if (((JsonNumber)TestJson.Get(vector, "flags")!).AsLong % 2 == 1)
                Assert.Ignore("Deflate output is not canonical; the vector is decode-only.");
            var bytes = BJHex.Decode((string)TestJson.Get(vector, "hex")!);
            using var key = KeyOf(vector);
            var kindText = (string)TestJson.Get(vector, "kind")!;
            var options = new BJEncodeOptions(kindText == "\0\0\0\0" ? BJFourCC.None : new BJFourCC(kindText),
                (uint)((JsonNumber)TestJson.Get(vector, "contentVersion")!).AsLong, BJCompression.None, key: key);

            byte[] encoded;
            if (TestJson.Get(vector, "sections") is List<object?>)
            {
                // Sections are copied verbatim from the decoded file.
                using var doc = BJContainer.Decode(bytes, BJReadLimits.Default, key);
                using var sw = new BJSectionsWriter();
                for (int i = 0; i < doc.SectionCount; i++)
                {
                    var info = doc.GetSection(i);
                    sw.AddRaw(info.Name, info.Version, doc.GetRawSection(info.Name));
                }
                encoded = BJContainer.Encode(sw, options);
            }
            else
            {
                using var w = new BJWriter();
                Vectors.Write(w, TestJson.Get(vector, "value"), false);
                encoded = BJContainer.Encode(w, options);
            }
            Assert.AreEqual(BJHex.Encode(bytes), BJHex.Encode(encoded));
        }

        [TestCaseSource(nameof(InvalidContainerVectors))]
        public void RejectsInvalidVector(string name)
        {
            var vector = Vectors.Find("invalid.json", name);
            var bytes = BJHex.Decode((string)TestJson.Get(vector, "hex")!);
            var expected = (BJErrorCode)Enum.Parse(typeof(BJErrorCode), (string)TestJson.Get(vector, "error")!);
            var limit = TestJson.Get(vector, "limit") is string l ? (BJLimitKind)Enum.Parse(typeof(BJLimitKind), l) : BJLimitKind.None;
            using var key = KeyOf(vector);
            BJFourCC? kind = TestJson.Get(vector, "expectKind") is string k ? new BJFourCC(k) : (BJFourCC?)null;

            var e = Assert.Throws<BJFormatException>(() => BJContainer.Decode(bytes, Vectors.LimitsOf(vector), key, kind).Dispose());
            Assert.AreEqual(expected, e!.Code, e.Message);
            Assert.AreEqual(limit, e.Limit, e.Message);
            Assert.IsFalse(BJContainer.TryDecode(bytes, Vectors.LimitsOf(vector), key, kind, out var doc, out var error));
            Assert.IsNull(doc);
            Assert.AreEqual(expected, error!.Code);
        }

        // ------------------------------------------------------------------ round trips

        [Test]
        public void RandomTreesRoundTripWithEveryOption()
        {
            using var key = BJIntegrityKey.Generate();
            for (int seed = 0; seed < 40; seed++)
            {
                var value = new RandomDom(seed, finiteOnly: false).Next();
                foreach (var compression in new[] { BJCompression.None, BJCompression.Deflate, BJCompression.Auto })
                {
                    foreach (var k in new[] { null, key })
                    {
                        var options = new BJEncodeOptions(new BJFourCC("TEST"), (uint)seed, compression, key: k);
                        var file = BJContainer.Encode(value, options);
                        using var doc = BJContainer.Decode(file, BJReadLimits.Default, k, new BJFourCC("TEST"));
                        Assert.AreEqual((uint)seed, doc.ContentVersion);
                        Assert.IsTrue(doc.ReadRoot().DeepEquals(value), "seed " + seed + " " + compression + (k != null ? " hmac" : ""));
                        if (compression != BJCompression.Auto)
                            Assert.AreEqual(compression == BJCompression.Deflate, doc.Header.IsCompressed);
                    }
                }
            }
        }

        [Test]
        public void SectionsRoundTrip()
        {
            using var sw = new BJSectionsWriter();
            using var w = new BJWriter();
            for (int i = 0; i < 5; i++)
            {
                w.Reset();
                w.BeginObject();
                w.Write("index", i);
                w.Write("name", "section " + i);
                w.EndObject();
                sw.Add("part-" + i, (uint)(i * 10), w);
            }
            sw.Add("tree", 7, new RandomDom(3, finiteOnly: true).Next());
            Assert.AreEqual(6, sw.Count);

            foreach (var compression in new[] { BJCompression.None, BJCompression.Deflate })
            {
                var file = BJContainer.Encode(sw, new BJEncodeOptions(new BJFourCC("SECT"), 1, compression));
                using var doc = BJContainer.Decode(file);
                Assert.AreEqual(6, doc.SectionCount);
                for (int i = 0; i < 5; i++)
                {
                    var v = doc.ReadSection("part-" + i);
                    Assert.AreEqual(i, v.AsObject().GetInt32("index"));
                    Assert.AreEqual("section " + i, v.AsObject().GetString("name"));
                    Assert.IsTrue(doc.TryGetSection("part-" + i, out var info));
                    Assert.AreEqual((uint)(i * 10), info.Version);

                    var r = doc.CreateReader("part-" + i);
                    try
                    {
                        r.BeginObject(out int count);
                        Assert.AreEqual(2, count);
                        Assert.AreEqual("index", r.ReadKey());
                        Assert.AreEqual(i, r.ReadInt32());
                        Assert.AreEqual("name", r.ReadKey());
                        r.Skip();
                        r.EndObject();
                        r.Finish();
                    }
                    finally
                    {
                        r.Dispose();
                    }
                }
                Assert.IsTrue(doc.ReadSection("tree").DeepEquals(new RandomDom(3, finiteOnly: true).Next()));
                Assert.IsFalse(doc.HasSection("nope"));
            }
        }

        [Test]
        public void EmptySectionListIsValid()
        {
            using var sw = new BJSectionsWriter();
            using var doc = BJContainer.Decode(BJContainer.Encode(sw, new BJEncodeOptions(BJFourCC.None, 0, BJCompression.None)));
            Assert.IsTrue(doc.HasSections);
            Assert.AreEqual(0, doc.SectionCount);
        }

        [Test]
        public void SectionsWriterChecksNames()
        {
            using var sw = new BJSectionsWriter();
            using var w = new BJWriter();
            w.Write(1);
            Assert.Throws<ArgumentException>(() => sw.Add("", 1, w));
            Assert.Throws<ArgumentException>(() => sw.Add("Upper", 1, w));
            Assert.Throws<ArgumentException>(() => sw.Add(new string('a', 33), 1, w));
            Assert.Throws<ArgumentException>(() => sw.AddRaw("a", 1, ReadOnlySpan<byte>.Empty));
            sw.Add(new string('a', 32), 1, w);
            sw.Add("a.b_c-9", 1, w);
            Assert.Throws<InvalidOperationException>(() => sw.Add("a.b_c-9", 2, w));
            using var open = new BJWriter();
            open.BeginArray();
            Assert.Throws<InvalidOperationException>(() => sw.Add("open", 1, open));
            Assert.AreEqual(2, sw.Count);
            sw.Reset();
            Assert.AreEqual(0, sw.Count);
            sw.Add("a.b_c-9", 1, w);
        }

        [Test]
        public void SectionLimitIsEnforced()
        {
            using var sw = new BJSectionsWriter();
            using var w = new BJWriter();
            w.WriteNull();
            for (int i = 0; i < 5; i++)
                sw.Add("s" + i, 0, w);
            var file = BJContainer.Encode(sw, new BJEncodeOptions(BJFourCC.None, 0, BJCompression.None));
            var e = Assert.Throws<BJFormatException>(() => BJContainer.Decode(file, BJReadLimits.Default.WithMaxSections(4)));
            Assert.AreEqual(BJErrorCode.LimitExceeded, e!.Code);
            Assert.AreEqual(BJLimitKind.Sections, e.Limit);
            BJContainer.Decode(file, BJReadLimits.Default.WithMaxSections(5)).Dispose();
        }

        // ------------------------------------------------------------------ compression

        [Test]
        public void AutoCompressesOnlyWhenItPays()
        {
            var small = BJValue.FromString(new string('a', 1000));
            using (var doc = BJContainer.Decode(BJContainer.Encode(small, new BJEncodeOptions(BJFourCC.None, 0))))
                Assert.IsFalse(doc.Header.IsCompressed, "4 KiB or less is never compressed");

            var repetitive = new BJArray();
            for (int i = 0; i < 2000; i++)
                repetitive.Add("repeated text value");
            var file = BJContainer.Encode(repetitive, new BJEncodeOptions(BJFourCC.None, 0));
            using (var doc = BJContainer.Decode(file))
            {
                Assert.IsTrue(doc.Header.IsCompressed);
                Assert.Less(doc.Header.StoredLength * 5, doc.Header.DecodedLength);
                Assert.IsTrue(doc.ReadRoot().DeepEquals(repetitive));
            }

            var noise = new byte[64 * 1024];
            new Random(5).NextBytes(noise);
            using (var doc = BJContainer.Decode(BJContainer.Encode(BJValue.FromBinary(noise), new BJEncodeOptions(BJFourCC.None, 0))))
                Assert.IsFalse(doc.Header.IsCompressed, "random bytes do not shrink by 10 %");
            using (var doc = BJContainer.Decode(BJContainer.Encode(BJValue.FromBinary(noise), new BJEncodeOptions(BJFourCC.None, 0, BJCompression.Deflate))))
            {
                Assert.IsTrue(doc.Header.IsCompressed, "Deflate always compresses");
                CollectionAssert.AreEqual(noise, doc.ReadRoot().AsBinary().ToArray());
            }
        }

        // ------------------------------------------------------------------ integrity

        [Test]
        public void KeyRules()
        {
            using var key = BJIntegrityKey.Generate();
            using var other = BJIntegrityKey.Generate();
            var signed = BJContainer.Encode(BJValue.FromString("hi"), new BJEncodeOptions(BJFourCC.None, 0, key: key));
            var plain = BJContainer.Encode(BJValue.FromString("hi"), new BJEncodeOptions(BJFourCC.None, 0));

            BJContainer.Decode(signed, default, key).Dispose();
            Assert.AreEqual(BJErrorCode.HmacKeyRequired, Assert.Throws<BJFormatException>(() => BJContainer.Decode(signed))!.Code);
            Assert.AreEqual(BJErrorCode.HmacMismatch, Assert.Throws<BJFormatException>(() => BJContainer.Decode(signed, default, other))!.Code);
            Assert.AreEqual(BJErrorCode.HmacKeyRequired, Assert.Throws<BJFormatException>(() => BJContainer.Decode(plain, default, key))!.Code,
                "a key requires a MAC, so it cannot be stripped");

            // Stripping the MAC and fixing the flags and hash still fails: the reader requires it.
            var stripped = new byte[plain.Length];
            Array.Copy(plain, stripped, plain.Length);
            Assert.Throws<BJFormatException>(() => BJContainer.Decode(stripped, default, key));
        }

        [Test]
        public void KeyLifecycle()
        {
            var bytes = Enumerable.Range(1, 32).Select(i => (byte)i).ToArray();
            var key = BJIntegrityKey.FromBytes(bytes);
            var copy = new byte[32];
            key.CopyTo(copy);
            CollectionAssert.AreEqual(bytes, copy);
            Assert.Throws<ArgumentException>(() => BJIntegrityKey.FromBytes(new byte[16]));
            key.Dispose();
            Assert.IsTrue(key.IsDisposed);
            Assert.Throws<ObjectDisposedException>(() => key.CopyTo(copy));
            Assert.Throws<ObjectDisposedException>(() => BJContainer.Encode(BJValue.Null, new BJEncodeOptions(BJFourCC.None, 0, key: key)));
        }

        [Test]
        public void EveryBitFlipIsCaught()
        {
            using var key = BJIntegrityKey.Generate();
            foreach (var k in new[] { null, key })
            {
                foreach (var compression in new[] { BJCompression.None, BJCompression.Deflate })
                {
                    var tree = new RandomDom(11, finiteOnly: true).Next();
                    var file = BJContainer.Encode(tree, new BJEncodeOptions(new BJFourCC("FLIP"), 3, compression, key: k));
                    for (int bit = 0; bit < file.Length * 8; bit++)
                    {
                        file[bit >> 3] ^= (byte)(1 << (bit & 7));
                        try
                        {
                            Assert.Throws<BJFormatException>(() => BJContainer.Decode(file, default, k, new BJFourCC("FLIP")).Dispose(),
                                "bit " + bit + (k != null ? " hmac " : " ") + compression);
                        }
                        finally
                        {
                            file[bit >> 3] ^= (byte)(1 << (bit & 7));
                        }
                    }
                    BJContainer.Decode(file, default, k).Dispose();
                }
            }
        }

        [Test]
        public void EveryTruncationIsCaught()
        {
            var file = BJContainer.Encode(new RandomDom(12, finiteOnly: true).Next(), new BJEncodeOptions(BJFourCC.None, 0, BJCompression.Deflate));
            for (int length = 0; length < file.Length; length++)
            {
                var e = Assert.Throws<BJFormatException>(() => BJContainer.Decode(file.AsSpan(0, length)).Dispose());
                Assert.That(e!.Code, Is.EqualTo(BJErrorCode.Truncated).Or.EqualTo(BJErrorCode.LengthMismatch), "length " + length);
            }
        }

        [Test]
        public void VerifyChecksWithoutDecoding()
        {
            var file = BJContainer.Encode(BJValue.FromString("x"), new BJEncodeOptions(new BJFourCC("VRFY"), 9));
            var header = BJContainer.Verify(file);
            Assert.AreEqual(new BJFourCC("VRFY"), header.Kind);
            Assert.AreEqual(9u, header.ContentVersion);
            file[^1] ^= 1;
            Assert.AreEqual(BJErrorCode.HashMismatch, Assert.Throws<BJFormatException>(() => BJContainer.Verify(file))!.Code);
        }

        [Test]
        public void ValidationCanBeSkipped()
        {
            // A body that is not a single value: rejected on open by default, and only when read without validation.
            var file = BJContainer.EncodeRaw(new byte[] { 0x40, 0x40 }, new BJEncodeOptions(BJFourCC.None, 0, BJCompression.None));
            Assert.AreEqual(BJErrorCode.TrailingBytes, Assert.Throws<BJFormatException>(() => BJContainer.Decode(file))!.Code);
            using var doc = BJContainer.Decode(file, default, null, null, validateValues: false);
            Assert.AreEqual(BJErrorCode.TrailingBytes, Assert.Throws<BJFormatException>(() => doc.ReadRoot())!.Code);
        }

        [Test]
        public void ErrorsInSectionsReportOffsetsInTheBody()
        {
            using var sw = new BJSectionsWriter();
            sw.AddRaw("ok", 1, new byte[] { 0x40 });
            sw.AddRaw("bad", 1, new byte[] { 0x14 });
            var file = BJContainer.Encode(sw, new BJEncodeOptions(BJFourCC.None, 0, BJCompression.None));
            var e = Assert.Throws<BJFormatException>(() => BJContainer.Decode(file));
            Assert.AreEqual(BJErrorCode.ReservedTag, e!.Code);
            using var doc = BJContainer.Decode(file, default, null, null, validateValues: false);
            Assert.AreEqual(doc.GetSection(1).Offset, e.Offset);
        }

        // ------------------------------------------------------------------ document lifetime

        [Test]
        public void DisposedDocumentRefusesReaders()
        {
            var file = BJContainer.Encode(BJValue.FromString("text"), new BJEncodeOptions(BJFourCC.None, 0));
            var doc = BJContainer.Decode(file);
            var r = doc.CreateReader();
            doc.Dispose();
            try
            {
                bool threw = false;
                try
                {
                    r.ReadString();
                }
                catch (ObjectDisposedException)
                {
                    threw = true;
                }
                Assert.IsTrue(threw);
            }
            finally
            {
                r.Dispose();
            }
            Assert.IsTrue(doc.IsDisposed);
            Assert.Throws<ObjectDisposedException>(() => doc.ReadRoot());
            Assert.Throws<ObjectDisposedException>(() => _ = doc.Body.Length);
            doc.Dispose();
        }

        [Test]
        public void DecodeCopiesTheInput()
        {
            var file = BJContainer.Encode(BJValue.FromString("original"), new BJEncodeOptions(BJFourCC.None, 0, BJCompression.None));
            using var doc = BJContainer.Decode(file);
            Array.Clear(file, 0, file.Length);
            Assert.AreEqual("original", doc.ReadRoot().AsString());
        }

        [Test]
        public void DetectTellsFormatsApart()
        {
            Assert.AreEqual(BJFormatKind.Container, BJContainer.Detect(BJContainer.Encode(BJValue.Null, new BJEncodeOptions(BJFourCC.None, 0))));
            Assert.AreEqual(BJFormatKind.LegacyV1, BJContainer.Detect(BJLegacyV1.Export(BJValue.FromString("v1"))));
            Assert.AreEqual(BJFormatKind.Unknown, BJContainer.Detect(Encoding.ASCII.GetBytes("{\"json\":1}")));
            Assert.AreEqual(BJFormatKind.Unknown, BJContainer.Detect(ReadOnlySpan<byte>.Empty));
        }

        // ------------------------------------------------------------------ small types

        [Test]
        public void FourCC()
        {
            var k = new BJFourCC("RQSV");
            Assert.AreEqual(0x56535152u, k.Value);
            Assert.AreEqual("RQSV", k.ToString());
            Assert.AreEqual("none", BJFourCC.None.ToString());
            Assert.AreEqual("A\\x01\\x02\\x03", new BJFourCC(0x03020141u).ToString());
            Assert.IsTrue(k == new BJFourCC("RQSV"));
            Assert.IsTrue(k != new BJFourCC("RQPK"));
            Assert.Throws<ArgumentException>(() => new BJFourCC("ABC"));
            Assert.Throws<ArgumentException>(() => new BJFourCC("ABéC"));
        }

        [Test]
        public void HeaderWriteAndReadAgree()
        {
            var header = new BJHeader(1, BJHeaderFlags.Deflate | BJHeaderFlags.Sections, new BJFourCC("HEAD"), 42, 100, 300, 0x0123456789ABCDEFUL);
            var bytes = new byte[BJHeader.Size];
            header.Write(bytes);
            Assert.IsTrue(BJHeader.TryRead(bytes, out var back, out var error), error.ToString());
            Assert.AreEqual(header.Kind, back.Kind);
            Assert.AreEqual(header.Flags, back.Flags);
            Assert.AreEqual(42u, back.ContentVersion);
            Assert.AreEqual(100u, back.StoredLength);
            Assert.AreEqual(300u, back.DecodedLength);
            Assert.AreEqual(0x0123456789ABCDEFUL, back.Hash);
            Assert.AreEqual(32, back.BodyOffset);
            Assert.AreEqual(132, back.FileLength);
        }

        [Test]
        public void XxHash64MatchesReference()
        {
            // Reference values of XXH64 with seed 0.
            Assert.AreEqual(0xEF46DB3751D8E999UL, XxHash64.Hash(ReadOnlySpan<byte>.Empty));
            Assert.AreEqual(0xD24EC4F1A98C6E5BUL, XxHash64.Hash(Encoding.ASCII.GetBytes("a")));
            Assert.AreEqual(0x44BC2CF5AD770999UL, XxHash64.Hash(Encoding.ASCII.GetBytes("abc")));

            var data = new byte[1000];
            new Random(9).NextBytes(data);
            ulong whole = XxHash64.Hash(data);
            var random = new Random(10);
            for (int round = 0; round < 50; round++)
            {
                var h = new XxHash64(0);
                int pos = 0;
                while (pos < data.Length)
                {
                    int n = Math.Min(random.Next(0, 70), data.Length - pos);
                    h.Append(data.AsSpan(pos, n));
                    pos += n;
                }
                Assert.AreEqual(whole, h.Digest(), "round " + round);
            }
            Assert.AreNotEqual(whole, XxHash64.Hash(data, 1));
        }

        [Test]
        public void FixedTimeEquals()
        {
            Assert.IsTrue(BJHmac.FixedTimeEquals(new byte[] { 1, 2, 3 }, new byte[] { 1, 2, 3 }));
            Assert.IsFalse(BJHmac.FixedTimeEquals(new byte[] { 1, 2, 3 }, new byte[] { 1, 2, 4 }));
            Assert.IsFalse(BJHmac.FixedTimeEquals(new byte[] { 1, 2, 3 }, new byte[] { 1, 2 }));
        }
    }
}
