#nullable enable

using System;
using System.Linq;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>Typed arrays (spec/FORMAT.md, section 6), the JSON forms of section 13 for F4 types, BJDump and the v1 export.</summary>
    public sealed class TypedArrayTests
    {
        private static T Read<T>(byte[] bytes, Func<BJReaderBox, T> read)
        {
            var box = new BJReaderBox(bytes);
            try
            {
                var value = read(box);
                box.Finish();
                return value;
            }
            finally
            {
                box.Dispose();
            }
        }

        /// <summary>A reader in a class, so lambdas can use it (only for tests).</summary>
        public sealed class BJReaderBox
        {
            private readonly byte[] _bytes;

            public BJReaderBox(byte[] bytes) { _bytes = bytes; }

            public int[] Int32() { var r = new BJReader(_bytes); try { var v = r.ReadInt32Array(); r.Finish(); return v; } finally { r.Dispose(); } }
            public long[] Int64() { var r = new BJReader(_bytes); try { var v = r.ReadInt64Array(); r.Finish(); return v; } finally { r.Dispose(); } }
            public float[] Single() { var r = new BJReader(_bytes); try { var v = r.ReadSingleArray(); r.Finish(); return v; } finally { r.Dispose(); } }
            public double[] Double() { var r = new BJReader(_bytes); try { var v = r.ReadDoubleArray(); r.Finish(); return v; } finally { r.Dispose(); } }
            public bool[] Bool() { var r = new BJReader(_bytes); try { var v = r.ReadBoolArray(); r.Finish(); return v; } finally { r.Dispose(); } }
            public string[] String() { var r = new BJReader(_bytes); try { var v = r.ReadStringArray(); r.Finish(); return v; } finally { r.Dispose(); } }
            public Guid[] Guid() { var r = new BJReader(_bytes); try { var v = r.ReadGuidArray(); r.Finish(); return v; } finally { r.Dispose(); } }
            public void Finish() { }
            public void Dispose() { }
        }

        private static byte[] Write(Action<BJWriter> write)
        {
            using var w = new BJWriter();
            write(w);
            return w.ToArray();
        }

        [Test]
        public void EveryElementTypeRoundTrips()
        {
            var ints = new[] { 0, -1, 1, 300, int.MinValue, int.MaxValue };
            var longs = new[] { long.MinValue, 0L, long.MaxValue };
            var floats = new[] { 1f, -0f, float.NaN, float.PositiveInfinity, 3.25f };
            var doubles = new[] { 0.1, -0.0, double.Epsilon };
            var bools = Enumerable.Range(0, 17).Select(i => i % 3 == 0).ToArray();
            var strings = new[] { "", "ab", "ñ", "日本" };
            var guids = new[] { Guid.NewGuid(), Guid.Empty };

            Assert.AreEqual(ints, Read(Write(w => w.WriteArray(ints)), b => b.Int32()));
            Assert.AreEqual(ints.Select(i => (long)i).ToArray(), Read(Write(w => w.WriteArray(ints)), b => b.Int64()));
            Assert.AreEqual(longs, Read(Write(w => w.WriteArray(longs)), b => b.Int64()));
            Assert.AreEqual(floats.Select(BitConverter.SingleToInt32Bits), Read(Write(w => w.WriteArray(floats)), b => b.Single()).Select(BitConverter.SingleToInt32Bits));
            Assert.AreEqual(doubles.Select(BitConverter.DoubleToInt64Bits), Read(Write(w => w.WriteArray(doubles)), b => b.Double()).Select(BitConverter.DoubleToInt64Bits));
            Assert.AreEqual(bools, Read(Write(w => w.WriteArray(bools)), b => b.Bool()));
            Assert.AreEqual(strings, Read(Write(w => w.WriteArray(strings)), b => b.String()));
            Assert.AreEqual(guids, Read(Write(w => w.WriteArray(guids)), b => b.Guid()));

            // Numbers convert between typed arrays like the scalar readers do.
            Assert.AreEqual(new[] { 1.0, -0.5 }, Read(Write(w => w.WriteArray(new[] { 1f, -0.5f })), b => b.Double()));
            Assert.AreEqual(new[] { 3f, -4f }, Read(Write(w => w.WriteArray(new[] { 3, -4 })), b => b.Single()));

            Assert.Throws<ArgumentException>(() => Write(w => w.WriteArray(new string[] { "a", null! })));
        }

        [Test]
        public void NormalArraysAreAcceptedToo()
        {
            var bytes = BJJson.Parse("[1, -2, 3]").Encode();
            Assert.AreEqual(new[] { 1, -2, 3 }, Read(bytes, b => b.Int32()));
            Assert.AreEqual(new[] { 1f, -2f, 3f }, Read(bytes, b => b.Single()));
            Assert.AreEqual(new[] { "a", "b" }, Read(BJJson.Parse("[\"a\",\"b\"]").Encode(), b => b.String()));
            Assert.AreEqual(new[] { true, false }, Read(BJJson.Parse("[true,false]").Encode(), b => b.Bool()));
        }

        [Test]
        public void RangeAndTypeErrors()
        {
            var big = Write(w => w.WriteArray(new[] { 1L, 1L << 40 }));
            Assert.AreEqual(BJErrorCode.NumberOutOfRange, Assert.Throws<BJFormatException>(() => Read(big, b => b.Int32()))!.Code);
            var strings = Write(w => w.WriteArray(new[] { "x" }));
            Assert.AreEqual(BJErrorCode.TypeMismatch, Assert.Throws<BJFormatException>(() => Read(strings, b => b.Int64()))!.Code);
            Assert.AreEqual(BJErrorCode.TypeMismatch, Assert.Throws<BJFormatException>(() => Read(strings, b => b.Double()))!.Code);
        }

        [Test]
        public void IntoVariantsDoNotAllocateAndCheckRoom()
        {
            var bytes = Write(w =>
            {
                w.BeginArray(4);
                w.WriteArray(new[] { 1, 2, 3 });
                w.WriteArray(new[] { 1f, 2f });
                w.BeginArray(2);
                w.Write(5);
                w.Write(6);
                w.EndArray();
                w.WriteArray(new[] { 7, 8 });
                w.EndArray();
            });
            var r = new BJReader(bytes);
            try
            {
                r.BeginArray(out _);
                // A span over an array (pooled in real code): C# 9 does not let a stackalloc span reach a ref struct's method.
                Span<int> ints = new int[3];
                Assert.AreEqual(3, r.ReadInt32ArrayInto(ints));
                Assert.AreEqual(3, ints[2]);
                Span<float> floats = new float[4];
                Assert.AreEqual(2, r.ReadSingleArrayInto(floats));
                Assert.AreEqual(2f, floats[1]);
                Assert.AreEqual(2, r.ReadInt32ArrayInto(ints));
                Assert.AreEqual(6, ints[1]);
                long before = r.Position;
                bool threw = false;
                try
                {
                    r.ReadInt32ArrayInto(ints.Slice(0, 1));
                }
                catch (ArgumentException)
                {
                    threw = true;
                }
                Assert.IsTrue(threw);
                Assert.AreEqual(before, r.Position, "nothing consumed");
                Assert.AreEqual(2, r.ReadInt32ArrayInto(ints));
                r.EndArray();
                r.Finish();
            }
            finally
            {
                r.Dispose();
            }
        }

        [Test]
        public void DomTypedArrays()
        {
            var a = BJTypedArray.FromInt32(new[] { 1, 2, 3 });
            var b = BJTypedArray.FromInt64(new[] { 1L, 2, 3 });
            Assert.AreEqual(a, b);
            Assert.AreEqual(a.GetHashCode(), b.GetHashCode());
            Assert.AreNotEqual(BJValue.FromTypedArray(a), BJValue.FromArray(a.ToArray()), "a typed array is not a normal array");
            Assert.AreEqual(2, a[1].AsInt32());
            Assert.AreNotEqual(BJTypedArray.FromSingle(new[] { 0f }), BJTypedArray.FromSingle(new[] { -0f }), "floats compare by bits");
            Assert.AreEqual(BJTypedArray.FromDouble(new[] { double.NaN }), BJTypedArray.FromDouble(new[] { double.NaN }));
            Assert.AreEqual(BJErrorCode.TypeMismatch, Assert.Throws<BJFormatException>(() => a.AsSingleSpan().ToArray())!.Code);
            var value = BJValue.FromTypedArray(a);
            Assert.AreEqual(value, BJValue.Decode(value.Encode(), default));
        }

        [Test]
        public void JsonForms()
        {
            Assert.AreEqual("{\"$arr\":{\"t\":\"int\",\"v\":[1,-2]}}", BJJson.Serialize(BJTypedArray.FromInt32(new[] { 1, -2 })));
            Assert.AreEqual("{\"$arr\":{\"t\":\"float64\",\"v\":[0.1,2.0]}}", BJJson.Serialize(BJTypedArray.FromDouble(new[] { 0.1, 2.0 })));
            Assert.AreEqual("{\"$arr\":{\"t\":\"float32\",\"v\":[0.1]}}", BJJson.Serialize(BJTypedArray.FromSingle(new[] { 0.1f })));
            var guid = new Guid("00112233-4455-6677-8899-aabbccddeeff");
            Assert.AreEqual("{\"$arr\":{\"t\":\"guid\",\"v\":[\"00112233-4455-6677-8899-aabbccddeeff\"]}}", BJJson.Serialize(BJTypedArray.FromGuid(new[] { guid })));
            Assert.AreEqual("[true,false]", BJJson.Serialize(BJTypedArray.FromBool(new[] { true, false }), new BJJsonOptions(taggedExtendedTypes: false)));

            var parsed = BJJson.Parse("{\"$arr\":{\"v\":[0.1,2],\"t\":\"float64\"}}").AsTypedArray();
            Assert.AreEqual(new[] { 0.1, 2.0 }, parsed.AsDoubleSpan().ToArray(), "inside $arr floats are read at the declared precision");

            var indented = BJJson.Serialize(BJValue.FromTypedArray(BJTypedArray.FromString(new[] { "a" })), new BJJsonOptions(indent: 2));
            Assert.IsTrue(BJJson.Parse(indented).DeepEquals(BJTypedArray.FromString(new[] { "a" })), indented);

            var types = new BJTypeRegistry();
            types.RegisterStruct(2, "rec", BJStructLayout.Create(("flags", BJFieldType.UInt8), ("level", BJFieldType.UInt16), ("time", BJFieldType.Float64)));
            var json = new BJJsonOptions(types: types);
            var block = BJJson.Parse("{\"$rec[]\":[{\"flags\":5,\"level\":156,\"time\":0.1},{\"flags\":0,\"level\":1,\"time\":2}]}", default, json);
            Assert.AreEqual(2, block.AsBlock().Count);
            Assert.AreEqual(0.1, block.AsBlock()[0, "time"].AsDouble());
            Assert.AreEqual("{\"$rec[]\":[{\"flags\":5,\"level\":156,\"time\":0.1},{\"flags\":0,\"level\":1,\"time\":2.0}]}", BJJson.Serialize(block, json));
            StringAssert.StartsWith("{\"$rec[]\":", BJJson.Serialize(block), "a block keeps the type it was read with");
            StringAssert.StartsWith("{\"$block\":{\"id\":2,\"size\":11,\"data\":", BJJson.Serialize(BJBlock.FromRaw(2, 11, 2, block.AsBlock().Data)));

            foreach (var bad in new[] { "{\"$rec\":{\"flags\":1}}", "{\"$rec\":{\"flags\":1,\"level\":2,\"time\":3,\"x\":4}}", "{\"$nope\":{}}", "{\"$rec[]\":{}}" })
                Assert.Throws<BJFormatException>(() => BJJson.Parse(bad, default, json), bad);
            Assert.AreEqual(BJErrorCode.NumberOutOfRange, Assert.Throws<BJFormatException>(() =>
                BJJson.Parse("{\"$rec\":{\"flags\":300,\"level\":2,\"time\":3}}", default, json))!.Code);
            Assert.AreEqual(BJErrorCode.JsonSyntax, Assert.Throws<BJFormatException>(() => BJJson.Parse("{\"$rec\":{\"flags\":1,\"level\":2,\"time\":3}}"))!.Code,
                "a named form needs the registry");
        }

        [Test]
        public void RawFormsWithZeroSizeRecords()
        {
            var block = BJValue.FromBlock(BJBlock.FromRaw(9, 0, 5, ReadOnlySpan<byte>.Empty));
            string text = BJJson.Serialize(block);
            Assert.AreEqual("{\"$block\":{\"id\":9,\"size\":0,\"count\":5,\"data\":\"\"}}", text);
            Assert.IsTrue(BJJson.Parse(text).DeepEquals(block));
            CollectionAssert.AreEqual(block.Encode(), BJJson.Parse(text).Encode());
        }

        [Test]
        public void DumpAndMeasure()
        {
            var bytes = Write(w =>
            {
                w.BeginObject();
                w.Write("name", "Marc");
                w.WriteArray("scores", new[] { 1, 2, 3 });
                w.BeginArray("list", 2);
                w.Write(1.5f);
                w.WriteRawStruct(7, new byte[] { 1, 2 });
                w.EndArray();
                w.EndObject();
            });
            string dump = BJDump.Annotate(bytes);
            StringAssert.Contains("object{3}", dump);
            StringAssert.Contains("key def \"name\"", dump);
            StringAssert.Contains("string \"Marc\"   $.name", dump);
            StringAssert.Contains("typedarray", dump);
            StringAssert.Contains("float32 1.5", dump);
            StringAssert.Contains("$.list[1]", dump);
            StringAssert.Contains("ERROR Truncated", BJDump.Annotate(bytes.AsSpan(0, bytes.Length - 1)));
            StringAssert.Contains("more bytes", BJDump.Annotate(bytes, 4));

            var stats = BJDump.Measure(bytes);
            Assert.AreEqual(bytes.Length, stats.TotalBytes);
            Assert.AreEqual(stats.TotalBytes, stats.KeyBytes + stats.StringBytes + stats.NumberBytes + stats.ContainerBytes +
                                             stats.BinaryBytes + stats.TypedArrayBytes + stats.RegisteredBytes + stats.OtherBytes);
            Assert.AreEqual(3, stats.KeyDefinitions);
            Assert.AreEqual(1, stats.Count(BJType.Struct));
            Assert.AreEqual(3, stats.MaxDepth);
            Assert.AreEqual(6, stats.Values);
            StringAssert.Contains("typed arrays", stats.ToString());
        }

        [Test]
        public void LegacyExport()
        {
            var types = new BJTypeRegistry();
            types.RegisterStruct(1, "pt", BJStructLayout.Create(("x", BJFieldType.Int32), ("y", BJFieldType.Int32)));
            var record = new byte[8];
            record[0] = 1;
            record[4] = 2;
            var obj = new BJObject();
            obj.Add("ints", BJTypedArray.FromInt32(new[] { 1, 2 }));
            obj.Add("known", BJValue.Decode(BJValue.FromStruct(BJStruct.FromRaw(1, record)).Encode(), default, types));
            obj.Add("opaque", BJStruct.FromRaw(3, new byte[] { 9 }));
            var back = BJLegacyV1.Import(BJLegacyV1.Export(obj), default).AsObject();
            Assert.AreEqual(2, back["ints"].AsArray()[1].AsInt32());
            Assert.AreEqual(2, back["known"].AsObject()["y"].AsInt32());
            CollectionAssert.AreEqual(new byte[] { 9 }, back["opaque"].AsBinary().ToArray());
        }
    }
}
