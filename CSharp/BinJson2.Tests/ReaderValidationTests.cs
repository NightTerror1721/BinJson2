#nullable enable

using System;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>Errors carry code, offset and path; typed access is checked; limits apply; misuse is InvalidOperationException.</summary>
    public sealed class ReaderValidationTests
    {
        private delegate void ReadAction(ref BJReader r);

        private static void Read(byte[] data, ReadAction action, BJReadLimits limits = default)
        {
            var r = new BJReader(data, limits);
            try
            {
                action(ref r);
            }
            finally
            {
                r.Dispose();
            }
        }

        private static BJFormatException Fails(byte[] data, ReadAction action, BJReadLimits limits = default)
        {
            var e = Assert.Throws<BJFormatException>(() => Read(data, action, limits));
            return e!;
        }

        private static byte[] Doc(Action<BJWriter> write, BJWriterOptions? options = null)
        {
            using var w = new BJWriter(options);
            write(w);
            return w.ToArray();
        }

        [Test]
        public void PathAndOffsetPointAtTheBadValue()
        {
            // {"levels":[1, 2, {"x": <truncated string>}]}
            var good = Doc(w =>
            {
                w.BeginObject();
                w.BeginArray("levels");
                w.Write(1);
                w.Write(2);
                w.BeginObject();
                w.Write("x", "abc");
                w.EndObject();
                w.EndArray();
                w.EndObject();
            });
            var bad = good.AsSpan(0, good.Length - 1).ToArray();
            var e = Fails(bad, (ref BJReader r) => r.Skip());
            Assert.AreEqual(BJErrorCode.Truncated, e.Code);
            Assert.AreEqual("$.levels[2].x", e.Path);
            Assert.AreEqual(good.Length - 4, e.Offset, "offset of the string tag");
            StringAssert.Contains("Truncated at offset", e.Message);
        }

        [Test]
        public void NonIdentifierKeysAreQuotedInPaths()
        {
            var data = Doc(w =>
            {
                w.BeginObject();
                w.Key("a \"b\"");
                w.Write(1);
                w.EndObject();
            });
            Read(data, (ref BJReader r) =>
            {
                r.BeginObject(out _);
                r.ReadKey();
                Assert.AreEqual("$[\"a \\\"b\\\"\"]", r.CurrentPath);
                r.ReadInt32();
                r.EndObject();
                r.Finish();
            });
        }

        [Test]
        public void TypeMismatchDoesNotConsume()
        {
            var data = Doc(w => w.Write("text"));
            Read(data, (ref BJReader r) =>
            {
                BJFormatException? e = null;
                try { r.ReadInt32(); } catch (BJFormatException x) { e = x; }
                Assert.AreEqual(BJErrorCode.TypeMismatch, e!.Code);
                Assert.AreEqual(0, r.Position);
                Assert.AreEqual("text", r.ReadString());
                r.Finish();
            });
        }

        [Test]
        public void IntegerRanges()
        {
            var data = Doc(w =>
            {
                w.BeginArray();
                w.Write(300);
                w.Write(-1);
                w.Write(ulong.MaxValue);
                w.Write(long.MinValue);
                w.EndArray();
            });
            Read(data, (ref BJReader r) =>
            {
                r.BeginArray(out int count);
                Assert.AreEqual(4, count);

                long before = r.Position;
                BJFormatException? e = null;
                try { r.ReadByte(); } catch (BJFormatException x) { e = x; }
                Assert.AreEqual(BJErrorCode.NumberOutOfRange, e!.Code);
                Assert.AreEqual(before, r.Position, "out-of-range value is not consumed");
                Assert.AreEqual(300, r.ReadInt16());

                e = null;
                try { r.ReadUInt32(); } catch (BJFormatException x) { e = x; }
                Assert.AreEqual(BJErrorCode.NumberOutOfRange, e!.Code);
                Assert.AreEqual(-1, r.ReadSByte());

                e = null;
                try { r.ReadInt64(); } catch (BJFormatException x) { e = x; }
                Assert.AreEqual(BJErrorCode.NumberOutOfRange, e!.Code);
                Assert.AreEqual(ulong.MaxValue, r.ReadUInt64());

                e = null;
                try { r.ReadUInt64(); } catch (BJFormatException x) { e = x; }
                Assert.AreEqual(BJErrorCode.NumberOutOfRange, e!.Code);
                Assert.AreEqual(long.MinValue, r.ReadInt64());

                r.EndArray();
                r.Finish();
            });
        }

        [Test]
        public void FloatsAcceptIntegers()
        {
            var data = Doc(w =>
            {
                w.BeginArray();
                w.Write(5);
                w.Write(2.5f);
                w.Write(0.1);
                w.Write(7f);
                w.EndArray();
            });
            Read(data, (ref BJReader r) =>
            {
                r.BeginArray(out _);
                Assert.AreEqual(5.0, r.ReadDouble());
                Assert.AreEqual(2.5f, r.ReadSingle());
                Assert.AreEqual(0.1, r.ReadDouble());
                Assert.AreEqual(7.0, r.ReadDouble());
                r.EndArray();
            });
        }

        [Test]
        public void ScalarsRoundTrip()
        {
            var guid = Guid.NewGuid();
            var time = new DateTime(2026, 10, 31, 12, 34, 56, 789, DateTimeKind.Utc);
            var data = Doc(w =>
            {
                w.BeginObject();
                w.Write("g", guid);
                w.Write("t", time);
                w.WriteBinary("b", new byte[] { 1, 2, 3 });
                w.WriteNull("n");
                w.Write("s", (string?)null);
                w.Write("yes", true);
                w.EndObject();
            });
            Read(data, (ref BJReader r) =>
            {
                r.BeginObject(out int count);
                Assert.AreEqual(6, count);
                Assert.AreEqual("g", r.ReadKey());
                Assert.AreEqual(guid, r.ReadGuid());
                Assert.AreEqual("t", r.ReadKey());
                var back = r.ReadTimestamp();
                Assert.AreEqual(time, back);
                Assert.AreEqual(DateTimeKind.Utc, back.Kind);
                r.ReadKey();
                CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, r.ReadBinaryArray());
                r.ReadKey();
                Assert.AreEqual(BJToken.Null, r.Peek());
                Assert.IsTrue(r.TryReadNull());
                r.ReadKey();
                Assert.IsNull(r.ReadStringOrNull());
                r.ReadKey();
                Assert.IsFalse(r.TryReadNull());
                Assert.IsTrue(r.ReadBool());
                Assert.AreEqual(BJToken.EndOfData, r.Peek());
                r.EndObject();
                Assert.AreEqual(BJToken.EndOfData, r.Peek());
                r.Finish();
            });
        }

        [Test]
        public void TimestampOutsideDateTime()
        {
            var data = Doc(w => w.WriteTimestamp(long.MaxValue));
            var e = Fails(data, (ref BJReader r) => r.ReadTimestamp());
            Assert.AreEqual(BJErrorCode.NumberOutOfRange, e.Code);
            Read(data, (ref BJReader r) => Assert.AreEqual(long.MaxValue, r.ReadTimestampUnixMilliseconds()));
        }

        [Test]
        public void MisuseIsInvalidOperation()
        {
            var data = Doc(w =>
            {
                w.BeginObject();
                w.BeginArray("a", 2);
                w.Write(1);
                w.Write(2);
                w.EndArray();
                w.EndObject();
            });
            Assert.Throws<InvalidOperationException>(() => Read(data, (ref BJReader r) => { r.BeginObject(out _); r.ReadInt32(); }), "value before key");
            Assert.Throws<InvalidOperationException>(() => Read(data, (ref BJReader r) => { r.BeginObject(out _); r.EndObject(); }), "fields left");
            Assert.Throws<InvalidOperationException>(() => Read(data, (ref BJReader r) => { r.BeginObject(out _); r.ReadKey(); r.ReadKey(); }), "two keys");
            Assert.Throws<InvalidOperationException>(() => Read(data, (ref BJReader r) => { r.BeginObject(out _); r.ReadKey(); r.BeginArray(out _); r.EndObject(); }), "wrong end");
            Assert.Throws<InvalidOperationException>(() => Read(data, (ref BJReader r) => { r.BeginObject(out _); r.ReadKey(); r.BeginArray(out _); r.ReadInt32(); r.ReadInt32(); r.ReadInt32(); }), "past the end");
            Assert.Throws<InvalidOperationException>(() => Read(data, (ref BJReader r) => { r.Skip(); r.Skip(); }), "second root");
            Assert.Throws<InvalidOperationException>(() => Read(data, (ref BJReader r) => r.Finish()), "finish before reading");
            Assert.Throws<InvalidOperationException>(() => Read(data, (ref BJReader r) => r.ReadKey()), "key at root");
        }

        [Test]
        public void DisposedReaderThrows()
        {
            var data = new byte[] { 0x40 };
            var r = new BJReader(data);
            r.Dispose();
            r.Dispose();
            bool threw = false;
            try { r.ReadInt32(); } catch (ObjectDisposedException) { threw = true; }
            Assert.IsTrue(threw);

            var empty = default(BJReader);
            threw = false;
            try { empty.Peek(); } catch (ObjectDisposedException) { threw = true; }
            Assert.IsTrue(threw, "default(BJReader) is unusable");
        }

        [Test]
        public void SkipRegistersKeysAndStrings()
        {
            var data = Doc(w =>
            {
                w.BeginArray();
                w.BeginObject();
                w.Write("name", "stone");
                w.EndObject();
                w.BeginObject();
                w.Write("name", "stone");
                w.EndObject();
                w.EndArray();
            }, new BJWriterOptions(internStrings: true));
            Read(data, (ref BJReader r) =>
            {
                r.BeginArray(out _);
                r.Skip();
                r.BeginObject(out _);
                Assert.AreEqual("name", r.ReadKey(), "key defined inside the skipped object");
                Assert.AreEqual("stone", r.ReadString(), "string interned inside the skipped object");
                r.EndObject();
                r.EndArray();
                r.Finish();
            });
        }

        [Test]
        public void Limits()
        {
            var deep = Doc(w =>
            {
                for (int i = 0; i < 10; i++) w.BeginArray(1);
                w.Write(1);
                for (int i = 0; i < 10; i++) w.EndArray();
            });
            Read(deep, (ref BJReader r) => r.Skip(), BJReadLimits.Default.WithMaxDepth(11));
            Read(deep, (ref BJReader r) => r.Skip(), BJReadLimits.Default.WithMaxDepth(10));
            var e = Fails(deep, (ref BJReader r) => r.Skip(), BJReadLimits.Default.WithMaxDepth(9));
            Assert.AreEqual(BJLimitKind.Depth, e.Limit);
            Assert.AreEqual(9, e.Offset);

            var many = Doc(w =>
            {
                w.BeginArray();
                for (int i = 0; i < 10; i++) w.Write(i);
                w.EndArray();
            });
            Read(many, (ref BJReader r) => r.Skip(), BJReadLimits.Default.WithMaxNodes(11));
            Assert.AreEqual(BJLimitKind.Nodes, Fails(many, (ref BJReader r) => r.Skip(), BJReadLimits.Default.WithMaxNodes(10)).Limit);

            var keys = Doc(w =>
            {
                w.BeginObject();
                for (int i = 0; i < 5; i++) w.Write("k" + i, i);
                w.EndObject();
            });
            Assert.AreEqual(BJLimitKind.Keys, Fails(keys, (ref BJReader r) => r.Skip(), BJReadLimits.Default.WithMaxKeys(4)).Limit);
            Assert.AreEqual(BJLimitKind.StringBytes, Fails(keys, (ref BJReader r) => r.Skip(), BJReadLimits.Default.WithMaxStringBytes(1)).Limit, "keys count as strings");

            var interned = Doc(w =>
            {
                w.BeginArray();
                w.Write("aaaa");
                w.Write("bbbb");
                w.EndArray();
            }, new BJWriterOptions(internStrings: true));
            Assert.AreEqual(BJLimitKind.Strings, Fails(interned, (ref BJReader r) => r.Skip(), BJReadLimits.Default.WithMaxStrings(1)).Limit);

            var bin = Doc(w => w.WriteBinary(new byte[100]));
            Assert.AreEqual(BJLimitKind.BinaryBytes, Fails(bin, (ref BJReader r) => r.ReadBinary(), BJReadLimits.Default.WithMaxBinaryBytes(99)).Limit);

            var big = new byte[100];
            big[0] = 0x40;
            var ex = Assert.Throws<BJFormatException>(() => new BJReader(big, BJReadLimits.Default.WithMaxDecodedBytes(99)).Dispose());
            Assert.AreEqual(BJLimitKind.DecodedBytes, ex!.Limit);
        }

        [Test]
        public void LimitIsCheckedBeforeTruncation()
        {
            // Array of 2^20+1 elements declared, no data: the limit wins over Truncated.
            var data = BJHex.Decode("0c81804000");
            var e = Fails(data, (ref BJReader r) => r.Skip());
            Assert.AreEqual(BJErrorCode.LimitExceeded, e.Code);
            Assert.AreEqual(BJLimitKind.ContainerCount, e.Limit);
        }

        [Test]
        public void TrustedLimitsSkipUtf8Validation()
        {
            var data = BJHex.Decode("81ff");
            Assert.AreEqual(BJErrorCode.InvalidUtf8, Fails(data, (ref BJReader r) => r.ReadString()).Code);
            Read(data, (ref BJReader r) => Assert.AreEqual(1, r.ReadString().Length), BJReadLimits.Trusted);
        }

        [Test]
        public void ReservedTagFromPeek()
        {
            var e = Fails(new byte[] { 0x20 }, (ref BJReader r) => r.Peek());
            Assert.AreEqual(BJErrorCode.ReservedTag, e.Code);
            e = Fails(new byte[] { 0xC5 }, (ref BJReader r) => r.ReadInt32());
            Assert.AreEqual(BJErrorCode.ReservedTag, e.Code);
        }

        [Test]
        public void NonMinimalCountsAreAccepted()
        {
            // The reserved 6-byte header form, as a writer without compaction would leave it.
            Read(BJHex.Decode("0c818080800040"), (ref BJReader r) =>
            {
                r.BeginArray(out int count);
                Assert.AreEqual(1, count);
                Assert.AreEqual(0, r.ReadInt32());
                r.EndArray();
                r.Finish();
            });
        }
    }
}
