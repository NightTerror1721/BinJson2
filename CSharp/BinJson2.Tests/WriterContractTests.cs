#nullable enable

using System;
using System.IO;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>The writer rejects every call out of order with InvalidOperationException and encodes edge values canonically.</summary>
    public sealed class WriterContractTests
    {
        private static string Hex(Action<BJWriter> write, BJWriterOptions? options = null)
        {
            using var w = new BJWriter(options);
            write(w);
            return BJHex.Encode(w.ToArray());
        }

        [Test]
        public void SingleRoot()
        {
            using var w = new BJWriter();
            w.Write(1);
            Assert.Throws<InvalidOperationException>(() => w.Write(2));
            w.Reset();
            w.Write(2);
            Assert.AreEqual("42", BJHex.Encode(w.ToArray()));
        }

        [Test]
        public void ObjectValuesNeedKeys()
        {
            using var w = new BJWriter();
            w.BeginObject();
            Assert.Throws<InvalidOperationException>(() => w.Write(1));
            w.Key("a");
            Assert.Throws<InvalidOperationException>(() => w.Key("b"), "two keys in a row");
            Assert.Throws<InvalidOperationException>(() => w.EndObject(), "key without value");
            w.Write(1);
            w.EndObject();
            Assert.AreEqual("b1036141", BJHex.Encode(w.ToArray()));
        }

        [Test]
        public void KeyOutsideObject()
        {
            using var w = new BJWriter();
            Assert.Throws<InvalidOperationException>(() => w.Key("a"));
            w.BeginArray();
            Assert.Throws<InvalidOperationException>(() => w.Key("a"));
        }

        [Test]
        public void DuplicateKeyInOneObject()
        {
            using var w = new BJWriter();
            w.BeginArray(2);
            w.BeginObject();
            w.Write("x", 1);
            Assert.Throws<InvalidOperationException>(() => w.Key("x"));
            w.EndObject();
            // The same key in another object is fine and becomes a reference.
            w.BeginObject();
            w.Write("x", 2);
            w.EndObject();
            w.EndArray();
            Assert.AreEqual("a2b1037841b10042", BJHex.Encode(w.ToArray()));
        }

        [Test]
        public void DuplicateKeyDetectedInLargeObjects()
        {
            using var w = new BJWriter();
            w.BeginObject();
            for (int i = 0; i < 40; i++)
                w.Write("k" + i, i);
            Assert.Throws<InvalidOperationException>(() => w.Key("k3"));
            Assert.Throws<InvalidOperationException>(() => w.Key("k39"));
            w.Write("k40", 40);
            w.EndObject();
        }

        [Test]
        public void DeclaredCountsAreEnforced()
        {
            using var w = new BJWriter();
            w.BeginArray(1);
            w.Write(1);
            Assert.Throws<InvalidOperationException>(() => w.Write(2));
            w.EndArray();

            using var w2 = new BJWriter();
            w2.BeginArray(2);
            w2.Write(1);
            Assert.Throws<InvalidOperationException>(() => w2.EndArray());

            using var w3 = new BJWriter();
            w3.BeginObject(1);
            w3.Write("a", 1);
            Assert.Throws<InvalidOperationException>(() => w3.Key("b"));
            Assert.Throws<ArgumentOutOfRangeException>(() => w3.BeginArray(-2));
        }

        [Test]
        public void MismatchedEnds()
        {
            using var w = new BJWriter();
            Assert.Throws<InvalidOperationException>(() => w.EndArray());
            w.BeginArray();
            Assert.Throws<InvalidOperationException>(() => w.EndObject());
        }

        [Test]
        public void IncompleteValueCannotBeTaken()
        {
            using var w = new BJWriter();
            Assert.Throws<InvalidOperationException>(() => w.ToArray());
            w.BeginArray();
            Assert.Throws<InvalidOperationException>(() => w.ToArray());
            Assert.Throws<InvalidOperationException>(() => w.CopyTo(new MemoryStream()));
            Assert.IsFalse(w.IsComplete);
        }

        [Test]
        public void MaxDepth()
        {
            using var w = new BJWriter(new BJWriterOptions(maxDepth: 3));
            w.BeginArray();
            w.BeginArray();
            w.BeginArray();
            Assert.Throws<InvalidOperationException>(() => w.BeginArray());
        }

        [Test]
        public void UnpairedSurrogateIsAnArgumentError()
        {
            using var w = new BJWriter();
            w.BeginObject();
            Assert.Throws<ArgumentException>(() => w.Key("a\uD800"));
            // Nothing was half-written by the failed key: the object can still be completed.
            w.Key("ok");
            Assert.Throws<ArgumentException>(() => w.Write("\uDC00x"));
            // Nor by the failed value: the key still waits for one.
            w.Write(1);
            w.EndObject();
            Assert.AreEqual("b1056f6b41", BJHex.Encode(w.ToArray()));
        }

        [Test]
        public void DisposedWriterThrows()
        {
            var w = new BJWriter();
            w.Write(1);
            w.Dispose();
            w.Dispose();
            Assert.Throws<ObjectDisposedException>(() => w.Reset());
            Assert.Throws<ObjectDisposedException>(() => w.WriteNull());
            Assert.Throws<ObjectDisposedException>(() => w.ToArray());
        }

        [Test]
        public void UnknownCountsAreCompacted()
        {
            // 200 elements: header 0C C8 01 (3 bytes) instead of the 6 reserved.
            using var known = new BJWriter();
            using var unknown = new BJWriter();
            known.BeginArray(200);
            unknown.BeginArray();
            for (int i = 0; i < 200; i++)
            {
                known.Write(i);
                unknown.Write(i);
            }
            known.EndArray();
            unknown.EndArray();
            CollectionAssert.AreEqual(known.ToArray(), unknown.ToArray());
            StringAssert.StartsWith("0cc801", BJHex.Encode(unknown.ToArray()));
        }

        [Test]
        public void NestedUnknownCounts()
        {
            string expected = Hex(w =>
            {
                w.BeginObject(2);
                w.BeginArray("a", 16);
                for (int i = 0; i < 16; i++) w.Write(i);
                w.EndArray();
                w.BeginObject("b", 0);
                w.EndObject();
                w.EndObject();
            });
            string actual = Hex(w =>
            {
                w.BeginObject();
                w.BeginArray("a");
                for (int i = 0; i < 16; i++) w.Write(i);
                w.EndArray();
                w.BeginObject("b");
                w.EndObject();
                w.EndObject();
            });
            Assert.AreEqual(expected, actual);
        }

        [Test]
        public void Floats()
        {
            Assert.AreEqual("0706", Hex(w => w.Write(3f)));
            Assert.AreEqual("0500000080", Hex(w => w.Write(-0f)), "-0 keeps its sign");
            Assert.AreEqual("0700", Hex(w => w.Write(0f)));
            Assert.AreEqual("07fdffff0f", Hex(w => w.Write(-16777215f)));
            Assert.AreEqual("05000080cb", Hex(w => w.Write(-16777216f)), "2^24 is not compacted");
            Assert.AreEqual("050000807f", Hex(w => w.Write(float.PositiveInfinity)));
            Assert.AreEqual("0500008040", Hex(w => w.Write(4f), new BJWriterOptions(compactIntegralFloats: false)));
            Assert.AreEqual("060000000000000840", Hex(w => w.Write(3d)), "f64 is never compacted");

            float nan = BitConverter.Int32BitsToSingle(0x7FC00123);
            Assert.AreEqual("052301c07f", Hex(w => w.Write(nan)), "NaN payload preserved");
        }

        [Test]
        public void Integers()
        {
            Assert.AreEqual("7f", Hex(w => w.Write((byte)63)));
            Assert.AreEqual("038001", Hex(w => w.Write((sbyte)64)));
            Assert.AreEqual("e0", Hex(w => w.Write((short)-32)));
            Assert.AreEqual("03feffffff1f", Hex(w => w.Write(uint.MaxValue)));
            Assert.AreEqual("03feffffffffffffffff01", Hex(w => w.Write((ulong)long.MaxValue)));
            Assert.AreEqual("0480808080808080808001", Hex(w => w.Write(1UL << 63)));
        }

        [Test]
        public void Timestamps()
        {
            var utc = new DateTime(2026, 10, 31, 10, 0, 0, DateTimeKind.Utc);
            Assert.AreEqual("1380f4b696b268", Hex(w => w.Write(utc)));
            Assert.AreEqual("1380f4b696b268", Hex(w => w.Write(DateTime.SpecifyKind(utc, DateTimeKind.Unspecified))), "Unspecified is UTC");
            Assert.AreEqual("1380f4b696b268", Hex(w => w.Write(utc.ToLocalTime())), "Local is converted");
            Assert.AreEqual("1380f4b696b268", Hex(w => w.Write(utc.AddTicks(9999))), "truncated to whole ms");
            Assert.AreEqual("1301", Hex(w => w.Write(new DateTime(BJTime.EpochTicks - 1, DateTimeKind.Utc))), "floor towards the past");
        }

        [Test]
        public void NullStringWritesNull()
        {
            Assert.AreEqual("00", Hex(w => w.Write((string?)null)));
            Assert.AreEqual("b1036100", Hex(w =>
            {
                w.BeginObject();
                w.Write("a", (string?)null);
                w.EndObject();
            }));
        }

        [Test]
        public void ResetReproducesTheSameBytes()
        {
            using var w = new BJWriter(new BJWriterOptions(internStrings: true));
            byte[]? first = null;
            for (int round = 0; round < 3; round++)
            {
                w.Reset();
                w.BeginObject();
                w.Write("name", "stone");
                w.Write("other", "stone");
                w.EndObject();
                var bytes = w.ToArray();
                if (first is null) first = bytes;
                else CollectionAssert.AreEqual(first, bytes, "tables are cleared by Reset");
            }
        }

        [Test]
        public void CopyToStream()
        {
            using var w = new BJWriter();
            w.Write("hola");
            var ms = new MemoryStream();
            w.CopyTo(ms);
            Assert.AreEqual("84686f6c61", BJHex.Encode(ms.ToArray()));
        }
    }
}
