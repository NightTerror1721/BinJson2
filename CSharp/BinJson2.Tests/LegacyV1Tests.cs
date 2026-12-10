#nullable enable

using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>The legacy format, built here byte by byte as the old BinJson wrote it.</summary>
    public sealed class LegacyV1Tests
    {
        private sealed class V1
        {
            private readonly MemoryStream _ms = new MemoryStream();
            private readonly BinaryWriter _w;

            public V1() => _w = new BinaryWriter(_ms, Encoding.UTF8, leaveOpen: true);

            public V1 Type(byte t) { _w.Write(t); return this; }
            public V1 I32(int v) { _w.Write(v); return this; }
            public V1 Raw(params byte[] b) { _w.Write(b); return this; }
            public V1 Text(string s) { var b = Encoding.UTF8.GetBytes(s); _w.Write(b.Length); _w.Write(b); return this; }
            public V1 Str(string s) => Type(0x0D).Text(s);
            public byte[] Bytes() { _w.Flush(); return _ms.ToArray(); }
        }

        [Test]
        public void ImportsEveryType()
        {
            var v1 = new V1().Type(0x0F).I32(15)
                .Text("null").Type(0x00)
                .Text("f").Type(0x01)
                .Text("t").Type(0x02)
                .Text("i8").Type(0x03).Raw(0xFF)
                .Text("i16").Type(0x04).Raw(0x00, 0x80)
                .Text("i32").Type(0x05).I32(-5)
                .Text("i64").Type(0x06).Raw(BitConverter.GetBytes(long.MinValue))
                .Text("u8").Type(0x07).Raw(0xFF)
                .Text("u16").Type(0x08).Raw(0xFF, 0xFF)
                .Text("u32").Type(0x09).Raw(0xFF, 0xFF, 0xFF, 0xFF)
                .Text("u64").Type(0x0A).Raw(BitConverter.GetBytes(ulong.MaxValue))
                .Text("f32").Type(0x0B).Raw(BitConverter.GetBytes(1.5f))
                .Text("f64").Type(0x0C).Raw(BitConverter.GetBytes(0.1))
                .Text("s").Str("ñandú")
                .Text("list").Type(0x0E).I32(2).Type(0x10).I32(2).Raw(7, 8).Str("")
                .Bytes();

            Assert.IsTrue(BJLegacyV1.IsLegacy(v1));
            var obj = BJLegacyV1.Import(v1, default).AsObject();
            Assert.AreEqual(15, obj.Count);
            Assert.IsTrue(obj["null"].IsNull);
            Assert.IsFalse(obj["f"].AsBool());
            Assert.IsTrue(obj["t"].AsBool());
            Assert.AreEqual(-1, obj["i8"].AsInt32());
            Assert.AreEqual(short.MinValue, obj["i16"].AsInt32());
            Assert.AreEqual(-5, obj["i32"].AsInt32());
            Assert.AreEqual(long.MinValue, obj["i64"].AsInt64());
            Assert.AreEqual(255, obj["u8"].AsInt32());
            Assert.AreEqual(65535, obj["u16"].AsInt32());
            Assert.AreEqual(uint.MaxValue, obj["u32"].AsUInt32());
            Assert.AreEqual(ulong.MaxValue, obj["u64"].AsUInt64());
            Assert.AreEqual(BJNumberKind.Float32, obj["f32"].NumberKind);
            Assert.AreEqual(BJNumberKind.Float64, obj["f64"].NumberKind);
            Assert.AreEqual("ñandú", obj["s"].AsString());
            var list = obj["list"].AsArray();
            CollectionAssert.AreEqual(new byte[] { 7, 8 }, list[0].AsBinary().ToArray());
            Assert.AreEqual("", list[1].AsString());
        }

        [Test]
        public void DuplicateKeysKeepTheLastValueAndAreCounted()
        {
            var v1 = new V1().Type(0x0F).I32(3).Text("a").Type(0x05).I32(1).Text("b").Type(0x05).I32(2).Text("a").Type(0x05).I32(3).Bytes();
            var obj = BJLegacyV1.Import(v1, default, out int duplicates).AsObject();
            Assert.AreEqual(1, duplicates);
            Assert.AreEqual(2, obj.Count);
            Assert.AreEqual("a", obj.KeyAt(0), "first position kept, as the old Dictionary did");
            Assert.AreEqual(3, obj["a"].AsInt32());
        }

        [Test]
        public void NegativeLengthsMeanEmpty()
        {
            var v1 = new V1().Type(0x0E).I32(2).Type(0x0D).I32(-1).Type(0x0E).I32(-7).Bytes();
            var list = BJLegacyV1.Import(v1, default).AsArray();
            Assert.AreEqual("", list[0].AsString());
            Assert.AreEqual(0, list[1].AsArray().Count);
        }

        [Test]
        public void BadInputIsRejectedWithLimits()
        {
            Assert.AreEqual(BJErrorCode.Truncated, Assert.Throws<BJFormatException>(() => BJLegacyV1.Import(new byte[0], default))!.Code);
            Assert.AreEqual(BJErrorCode.LegacyFormat, Assert.Throws<BJFormatException>(() => BJLegacyV1.Import(new byte[] { 0x42 }, default))!.Code);
            Assert.AreEqual(BJErrorCode.Truncated, Assert.Throws<BJFormatException>(() => BJLegacyV1.Import(new V1().Type(0x05).Raw(1, 2).Bytes(), default))!.Code);
            Assert.AreEqual(BJLimitKind.ContainerCount, Assert.Throws<BJFormatException>(() => BJLegacyV1.Import(new V1().Type(0x0E).I32(int.MaxValue).Bytes(), default))!.Limit);
            Assert.AreEqual(BJErrorCode.Truncated, Assert.Throws<BJFormatException>(() => BJLegacyV1.Import(new V1().Type(0x0E).I32(1000).Type(0).Bytes(), default))!.Code);
            Assert.AreEqual(BJErrorCode.TrailingBytes, Assert.Throws<BJFormatException>(() => BJLegacyV1.Import(new V1().Type(0).Type(0).Bytes(), default))!.Code);
            Assert.AreEqual(BJErrorCode.InvalidUtf8, Assert.Throws<BJFormatException>(() => BJLegacyV1.Import(new V1().Type(0x0D).I32(1).Raw(0xFF).Bytes(), default))!.Code);

            var deep = new V1();
            for (int i = 0; i < 10; i++) deep.Type(0x0E).I32(1);
            deep.Type(0);
            Assert.AreEqual(BJLimitKind.Depth, Assert.Throws<BJFormatException>(() => BJLegacyV1.Import(deep.Bytes(), BJReadLimits.Default.WithMaxDepth(9)))!.Limit);
            Assert.AreEqual(BJLimitKind.StringBytes, Assert.Throws<BJFormatException>(() => BJLegacyV1.Import(new V1().Str("abcdef").Bytes(), BJReadLimits.Default.WithMaxStringBytes(5)))!.Limit);
        }

        [Test]
        public void FuzzedLegacyOnlyFailsWithFormatErrors()
        {
            var original = BJLegacyV1.Export(new RandomDom(7, finiteOnly: false).Next());
            var random = new Random(3);
            for (int i = 0; i < 2000; i++)
            {
                var data = (byte[])original.Clone();
                if (data.Length == 0) break;
                for (int m = 0; m < 1 + random.Next(3); m++)
                    data[random.Next(data.Length)] = (byte)random.Next(256);
                try
                {
                    BJLegacyV1.Import(data, BJReadLimits.Save);
                }
                catch (BJFormatException)
                {
                }
            }
        }

        [Test]
        public void ExportThenImport()
        {
            for (int seed = 0; seed < 200; seed++)
            {
                var value = new RandomDom(seed, finiteOnly: false).Next();
                var back = BJLegacyV1.Import(BJLegacyV1.Export(value), default);
                Assert.IsTrue(Lossy(value).DeepEquals(back), "seed " + seed);
            }
        }

        [Test]
        public void ExportUsesInt32WhenItFits()
        {
            CollectionAssert.AreEqual(new V1().Type(0x05).I32(7).Bytes(), BJLegacyV1.Export(7));
            CollectionAssert.AreEqual(new V1().Type(0x06).Raw(BitConverter.GetBytes(1L << 40)).Bytes(), BJLegacyV1.Export(1L << 40));
            CollectionAssert.AreEqual(new V1().Type(0x0A).Raw(BitConverter.GetBytes(ulong.MaxValue)).Bytes(), BJLegacyV1.Export(ulong.MaxValue));
        }

        /// <summary>What survives v1: guids become strings, timestamps Int64 milliseconds, typed arrays arrays, opaque registered types binary.</summary>
        private static BJValue Lossy(in BJValue value)
        {
            switch (value.Type)
            {
                case BJType.TypedArray: return Lossy(value.AsTypedArray().ToArray());
                case BJType.Struct: return BJValue.FromBinary(value.AsStruct().Data);
                case BJType.Block: return BJValue.FromBinary(value.AsBlock().Data);
                case BJType.Extension: return BJValue.FromBinary(value.AsExtension().Payload);
                case BJType.Guid: return value.AsGuid().ToString("D");
                case BJType.Timestamp: return value.AsTimestamp();
                case BJType.Array:
                {
                    var copy = new BJArray();
                    foreach (var item in value.AsArray()) copy.Add(Lossy(item));
                    return copy;
                }
                case BJType.Object:
                {
                    var copy = new BJObject();
                    foreach (var pair in value.AsObject()) copy.Add(pair.Key, Lossy(pair.Value));
                    return copy;
                }
                default: return value;
            }
        }
    }
}
