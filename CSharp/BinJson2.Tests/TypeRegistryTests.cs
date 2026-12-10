#nullable enable

using System;
using System.Buffers;
using System.Runtime.InteropServices;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>Registered types (spec/FORMAT.md, section 7): registry rules, structs, blocks, extensions and converters.</summary>
    public sealed class TypeRegistryTests
    {
        public struct Vec3
        {
            public float X, Y, Z;
            public Vec3(float x, float y, float z) { X = x; Y = y; Z = z; }
        }

        [StructLayout(LayoutKind.Sequential, Pack = 1)]
        public struct Packed
        {
            public byte Flags;
            public long Big;
            public bool On;
        }

        public struct Padded
        {
            public byte Flags;
            public long Big;
        }

        public sealed class Tag
        {
            public string Name = "";
            public int Level;
        }

        public sealed class TagConverter : BJConverter<Tag>
        {
            private static readonly BJKeyMap Keys = new BJKeyMap("name", "level");

            public override void Write(BJWriter writer, in Tag value)
            {
                writer.BeginObject(2);
                writer.Write("name", value.Name);
                writer.Write("level", value.Level);
                writer.EndObject();
            }

            public override Tag Read(ref BJReader reader)
            {
                var tag = new Tag();
                reader.BeginObject(out int count);
                for (int i = 0; i < count; i++)
                {
                    switch (reader.ReadKey(Keys))
                    {
                        case 0: tag.Name = reader.ReadString(); break;
                        case 1: tag.Level = reader.ReadInt32(); break;
                        default: reader.Skip(); break;
                    }
                }
                reader.EndObject();
                return tag;
            }
        }

        private sealed class TwoValues : BJConverter<int>
        {
            public override void Write(BJWriter writer, in int value)
            {
                writer.Write(value);
                writer.Write(value);
            }

            public override int Read(ref BJReader reader) => reader.ReadInt32();
        }

        private sealed class Writable : IBJConditionalWritable
        {
            public bool ShouldWrite { get; set; } = true;
            public void WriteTo(BJWriter writer) => writer.Write("me");
        }

        private static readonly BJStructLayout Vec3Layout =
            BJStructLayout.Create(("x", BJFieldType.Float32), ("y", BJFieldType.Float32), ("z", BJFieldType.Float32));

        private static BJTypeRegistry Types(out BJStructType<Vec3> vec3, out BJExtensionType<Tag> tag)
        {
            var types = new BJTypeRegistry();
            vec3 = types.RegisterStruct<Vec3>(1, "vec3", Vec3Layout);
            tag = types.RegisterExtension(40, "tag", new TagConverter());
            types.RegisterExtension(41, "blob");
            return types.Seal();
        }

        private static BJTypeRegistry Types() => Types(out _, out _);

        // ------------------------------------------------------------------ registry

        [Test]
        public void RegistryRules()
        {
            var types = new BJTypeRegistry();
            types.RegisterStruct<Vec3>(1, "vec3", Vec3Layout);
            Assert.Throws<ArgumentException>(() => types.RegisterStruct(1, "other", Vec3Layout), "same id");
            Assert.Throws<ArgumentException>(() => types.RegisterExtension(2, "vec3"), "same name");
            Assert.Throws<ArgumentException>(() => types.RegisterStruct<Vec3>(3, "again", Vec3Layout), "same C# type");
            Assert.Throws<ArgumentOutOfRangeException>(() => types.RegisterStruct(0, "zero", Vec3Layout));
            foreach (var bad in new[] { "", "Upper", "with-dash", "bin", "guid", "time", "f64", "arr", "struct", "block", "ext", new string('a', 33) })
                Assert.Throws<ArgumentException>(() => types.RegisterExtension(10, bad), bad);
            Assert.Throws<ArgumentException>(() => types.RegisterStruct<Padded>(4, "padded",
                BJStructLayout.Create(("flags", BJFieldType.UInt8), ("big", BJFieldType.Int64))), "padding is caught by the size check");
            types.RegisterStruct<Packed>(5, "packed",
                BJStructLayout.Create(("flags", BJFieldType.UInt8), ("big", BJFieldType.Int64), ("on", BJFieldType.Bool8)));

            types.Seal();
            Assert.IsTrue(types.IsSealed);
            Assert.Throws<InvalidOperationException>(() => types.RegisterExtension(9, "late"));
            Assert.AreEqual(2, types.Count);
            Assert.IsTrue(types.TryGet(1, out var t1) && t1.Kind == BJTypeKind.Struct && t1.ClrType == typeof(Vec3));
            Assert.IsTrue(types.TryGetByName("packed", out var t5) && t5.Id == 5);
            Assert.IsFalse(types.TryGetExtension(1, out _));
            Assert.Throws<InvalidOperationException>(() => types.GetStruct<Padded>());
            Assert.Throws<InvalidOperationException>(() => types.GetExtension<Tag>());
        }

        [Test]
        public void LayoutRules()
        {
            Assert.Throws<ArgumentException>(() => BJStructLayout.Create());
            Assert.Throws<ArgumentException>(() => BJStructLayout.Create(("a", BJFieldType.Int8), ("a", BJFieldType.Int8)));
            Assert.Throws<ArgumentException>(() => BJStructLayout.Create(("1a", BJFieldType.Int8)));
            Assert.Throws<ArgumentException>(() => BJStructLayout.Create(("$a", BJFieldType.Int8)));
            var layout = BJStructLayout.Create(("a", BJFieldType.Int16), ("b", BJFieldType.Float64), ("c", BJFieldType.Bool8));
            Assert.AreEqual(11, layout.Size);
            Assert.AreEqual(2, layout[1].Offset);
            Assert.AreEqual(10, layout[2].Offset);

            var record = new byte[layout.Size];
            layout.SetField(record, "a", -300);
            layout.SetField(record, "b", 2); // integers fit float fields
            layout.SetField(record, "c", true);
            Assert.AreEqual(-300, layout.GetField(record, 0).AsInt32());
            Assert.AreEqual(2.0, layout.GetField(record, "b").AsDouble());
            Assert.IsTrue(layout.GetField(record, 2).AsBool());
            Assert.AreEqual(BJErrorCode.NumberOutOfRange, Assert.Throws<BJFormatException>(() => layout.SetField(record, 0, 40000))!.Code);
            Assert.AreEqual(BJErrorCode.TypeMismatch, Assert.Throws<BJFormatException>(() => layout.SetField(record, 0, 1.5f))!.Code);
            Assert.AreEqual(BJErrorCode.TypeMismatch, Assert.Throws<BJFormatException>(() => layout.SetField(record, 2, 1))!.Code);
            Assert.Throws<ArgumentException>(() => layout.GetField(new byte[3], 0));
        }

        // ------------------------------------------------------------------ structs

        [Test]
        public void StructRoundTrip()
        {
            var types = Types(out var vec3, out _);
            using var w = new BJWriter(new BJWriterOptions(types: types));
            w.BeginObject();
            w.WriteStruct("a", new Vec3(1.5f, -2, 0.25f));
            w.WriteStruct("b", vec3, new Vec3(3, 4, 5));
            w.EndObject();
            var bytes = w.ToArray();
            StringAssert.Contains("10010c0000c03f000000c00000803e", BJHex.Encode(bytes), "the struct_pt3 vector bytes");

            var r = new BJReader(bytes, default, types);
            try
            {
                r.BeginObject(out _);
                r.ReadKey();
                var a = r.ReadStruct<Vec3>();
                r.ReadKey();
                var b = r.ReadStruct(vec3);
                r.EndObject();
                r.Finish();
                Assert.AreEqual(new Vec3(1.5f, -2, 0.25f), a);
                Assert.AreEqual(new Vec3(3, 4, 5), b);
            }
            finally
            {
                r.Dispose();
            }

            var tree = BJValue.Decode(bytes, default, types).AsObject();
            Assert.AreEqual(new Vec3(3, 4, 5), tree["b"].AsStruct().As<Vec3>());
            Assert.AreEqual(4f, tree["b"].AsStruct()["y"].AsSingle());
            Assert.IsTrue(tree.TryGetStruct<Vec3>("a", types, out var again) && again.X == 1.5f);
        }

        [Test]
        public void StructsAreOpaqueWithoutTheRegistry()
        {
            var types = Types();
            using var w = new BJWriter(new BJWriterOptions(types: types));
            w.BeginArray(2);
            w.WriteStruct(new Vec3(1, 2, 3));
            w.WriteBlock<Vec3>(new[] { new Vec3(1, 2, 3), new Vec3(4, 5, 6) });
            w.EndArray();
            var bytes = w.ToArray();

            var tree = BJValue.Decode(bytes, default);
            var s = tree.AsArray()[0].AsStruct();
            Assert.IsNull(s.Type);
            Assert.AreEqual(BJErrorCode.UnknownType, Assert.Throws<BJFormatException>(() => s.As<Vec3>())!.Code);
            Assert.AreEqual(new Vec3(1, 2, 3), s.As<Vec3>(types));
            Assert.AreEqual(new Vec3(4, 5, 6), tree.AsArray()[1].AsBlock().ToArray<Vec3>(types)[1]);
            CollectionAssert.AreEqual(bytes, tree.Encode(), "written back unchanged");
            StringAssert.Contains("\"$struct\":{\"id\":1,\"data\":", BJJson.Serialize(tree));
            Assert.IsTrue(BJJson.Parse(BJJson.Serialize(tree)).DeepEquals(tree));
        }

        [Test]
        public void TolerantStructReads()
        {
            var types = Types(out var vec3, out _);
            foreach (var json in new[] { "[1, 2.5, -3]", "{\"z\": -3, \"x\": 1, \"y\": 2.5}" })
            {
                var bytes = BJJson.Parse(json).Encode();
                var r = new BJReader(bytes, default, types);
                try
                {
                    Assert.AreEqual(new Vec3(1, 2.5f, -3), r.ReadStruct(vec3), json);
                    r.Finish();
                }
                finally
                {
                    r.Dispose();
                }
                Assert.AreEqual(new Vec3(1, 2.5f, -3), BJJson.Parse(json).AsStruct<Vec3>(types), json);
            }
            foreach (var bad in new[] { "[1, 2]", "{\"x\":1,\"y\":2,\"w\":3}", "\"text\"" })
            {
                var bytes = BJJson.Parse(bad).Encode();
                var e = Assert.Throws<BJFormatException>(() =>
                {
                    var r = new BJReader(bytes, default, types);
                    try
                    {
                        r.ReadStruct(vec3);
                    }
                    finally
                    {
                        r.Dispose();
                    }
                });
                Assert.Contains(e!.Code, new[] { BJErrorCode.CustomTypeMismatch, BJErrorCode.TypeMismatch }, bad);
            }
        }

        [Test]
        public void StructErrors()
        {
            var types = Types(out var vec3, out _);
            byte[] Bytes(string hex) => BJHex.Decode(hex);
            void Read(byte[] bytes, BJErrorCode expected, Action<BJTypeRegistry?> read)
            {
                var e = Assert.Throws<BJFormatException>(() => read(types));
                Assert.AreEqual(expected, e!.Code, e.Message);
            }

            // Struct 1 (vec3, 12 bytes) declared with 8 bytes; struct 2 is unknown.
            var shortStruct = Bytes("100108" + "0000000000000000");
            Read(shortStruct, BJErrorCode.StructSizeMismatch, t => BJValue.Decode(shortStruct, default, t));
            Read(shortStruct, BJErrorCode.StructSizeMismatch, t =>
            {
                var r = new BJReader(shortStruct, default, t);
                try { r.Skip(); } finally { r.Dispose(); }
            });
            var other = Bytes("10020c" + "000000000000000000000000");
            Read(other, BJErrorCode.CustomTypeMismatch, t =>
            {
                var r = new BJReader(other, default, t);
                try { r.ReadStruct(vec3); } finally { r.Dispose(); }
            });
            Assert.IsNull(BJValue.Decode(other, default, types).AsStruct().Type, "unknown id: opaque");

            using var w = new BJWriter(new BJWriterOptions(types: types));
            Assert.Throws<ArgumentException>(() => w.WriteRawStruct(1, new byte[8]), "the writer checks known sizes");
            using var plain = new BJWriter();
            Assert.Throws<InvalidOperationException>(() => plain.WriteStruct(new Vec3()), "no registry");
        }

        // ------------------------------------------------------------------ blocks

        [Test]
        public void Blocks()
        {
            var types = Types(out var vec3, out _);
            var points = new Vec3[100];
            for (int i = 0; i < points.Length; i++)
                points[i] = new Vec3(i, -i, i * 0.5f);
            using var w = new BJWriter(new BJWriterOptions(types: types));
            w.BeginArray(2);
            w.WriteBlock(vec3, points);
            w.WriteBlock<Vec3>(ReadOnlySpan<Vec3>.Empty);
            w.EndArray();
            var bytes = w.ToArray();

            var r = new BJReader(bytes, default, types);
            try
            {
                r.BeginArray(out _);
                var small = new Vec3[10];
                long before = r.Position;
                Assert.Throws<ArgumentException>(() => ReadInto(bytes, types, small));
                Assert.AreEqual(before, r.Position);
                var big = new Vec3[200];
                Assert.AreEqual(100, r.ReadBlockInto(vec3, big));
                Assert.AreEqual(points[99], big[99]);
                Assert.AreEqual(0, r.ReadBlock<Vec3>().Length);
                r.EndArray();
                r.Finish();
            }
            finally
            {
                r.Dispose();
            }

            var block = BJValue.Decode(bytes, default, types).AsArray()[0].AsBlock();
            Assert.AreEqual(100, block.Count);
            Assert.AreEqual(12, block.RecordSize);
            CollectionAssert.AreEqual(points, block.ToArray<Vec3>());
            Assert.AreEqual(points[7], block.Get<Vec3>(7));
            Assert.AreEqual(-7f, block[7, "y"].AsSingle());
            Assert.AreEqual(BJErrorCode.StructSizeMismatch, Assert.Throws<BJFormatException>(() =>
                BJValue.Decode(BJHex.Decode("0f0108010000000000000000"), default, types))!.Code);
        }

        private static void ReadInto(byte[] bytes, BJTypeRegistry types, Vec3[] destination)
        {
            var r = new BJReader(bytes, default, types);
            try
            {
                r.BeginArray(out _);
                r.ReadBlockInto<Vec3>(destination);
            }
            finally
            {
                r.Dispose();
            }
        }

        // ------------------------------------------------------------------ extensions and converters

        [Test]
        public void ExtensionsWithAConverter()
        {
            var types = Types(out _, out var tagType);
            using var w = new BJWriter(new BJWriterOptions(types: types, internStrings: true));
            w.BeginArray(3);
            w.WriteExtension(new Tag { Name = "first", Level = 1 });
            w.WriteExtension(tagType, new Tag { Name = "first", Level = 2 });
            w.WriteRawExtension(41, new byte[] { 0xde, 0xad });
            w.EndArray();
            var bytes = w.ToArray();

            var r = new BJReader(bytes, default, types);
            try
            {
                r.BeginArray(out _);
                Assert.AreEqual(1, r.ReadExtension<Tag>().Level);
                var second = r.ReadExtension(tagType);
                Assert.AreEqual("first", second.Name, "the payload has its own string table");
                CollectionAssert.AreEqual(new byte[] { 0xde, 0xad }, r.ReadRawExtension(out int id).ToArray());
                Assert.AreEqual(41, id);
                r.EndArray();
                r.Finish();
            }
            finally
            {
                r.Dispose();
            }

            var tree = BJValue.Decode(bytes, default, types);
            Assert.AreEqual(2, tree.AsArray()[1].AsExtension().As<Tag>().Level);
            var json = new BJJsonOptions(types: types);
            string text = BJJson.Serialize(tree, json);
            Assert.AreEqual("[{\"$tag\":{\"name\":\"first\",\"level\":1}},{\"$tag\":{\"name\":\"first\",\"level\":2}},{\"$blob\":{\"$bin\":\"3q0=\"}}]", text);
            Assert.IsTrue(BJJson.Parse(text, default, json).DeepEquals(tree));
            StringAssert.Contains("{\"$ext\":{\"id\":40,", BJJson.Serialize(BJValue.Decode(bytes, default)), "without the registry");

            var fromValue = BJValue.FromExtension(new Tag { Name = "x", Level = 3 }, types);
            Assert.AreEqual(3, fromValue.AsExtension().As<Tag>(types).Level);
        }

        [Test]
        public void NestedExtensionPayloadsAreBounded()
        {
            // A crafted chain of extensions, each the payload of the next: showing it must stop at the depth limit
            // instead of recursing until the stack overflows.
            var types = Types();
            var bytes = new byte[] { 0x01 };
            for (int i = 0; i < 1100; i++)
            {
                using var w = new BJWriter();
                w.WriteRawExtension(40, bytes);
                bytes = w.ToArray();
            }
            var tree = BJValue.Decode(bytes, default, types);
            Assert.Throws<InvalidOperationException>(() => BJLegacyV1.Export(tree), "v1 export");
            Assert.Throws<InvalidOperationException>(() => BJJson.Serialize(tree, new BJJsonOptions(taggedExtendedTypes: false, types: types)), "untagged JSON");
            Assert.Throws<InvalidOperationException>(() => BJJson.Serialize(tree, new BJJsonOptions(types: types)), "tagged JSON");
        }

        [Test]
        public void ConvertersWriteAndReadOneValue()
        {
            var converter = new TagConverter();
            using var w = new BJWriter();
            w.BeginObject();
            w.Write("tag", new Tag { Name = "a", Level = 7 }, converter);
            w.Write("me", new Writable());
            w.Write("skipped", new Writable { ShouldWrite = false });
            w.Write("null", (IBJWritable?)null);
            w.EndObject();
            var tree = BJValue.Decode(w.ToArray(), default).AsObject();
            Assert.AreEqual(3, tree.Count);
            Assert.AreEqual("me", tree["me"].AsString());
            Assert.IsTrue(tree["null"].IsNull);
            Assert.AreEqual(7, converter.FromValue(tree["tag"]).Level);
            Assert.AreEqual(tree["tag"], converter.ToValue(new Tag { Name = "a", Level = 7 }));

            var bytes = w.ToArray();
            var r = new BJReader(bytes);
            try
            {
                r.BeginObject(out _);
                r.ReadKey();
                Assert.AreEqual(7, r.Read(converter).Level);
                r.ReadKey();
                r.Skip();
                r.ReadKey();
                r.Skip();
                r.EndObject();
            }
            finally
            {
                r.Dispose();
            }

            using var bad = new BJWriter();
            bad.BeginArray();
            Assert.Throws<InvalidOperationException>(() => bad.Write(1, new TwoValues()));
        }

        [Test]
        public void ExtensionWritersReturnTheirBuffers()
        {
            var pool = new CountingPool();
            var types = Types();
            var w = new BJWriter(new BJWriterOptions(types: types, pool: pool));
            w.BeginArray();
            for (int i = 0; i < 100; i++)
                w.WriteExtension(new Tag { Name = "tag " + i, Level = i });
            w.EndArray();
            Assert.AreEqual(2, pool.Rented - pool.Returned, "the writer and its nested payload writer");
            w.Dispose();
            Assert.AreEqual(pool.Rented, pool.Returned);
        }

        private sealed class CountingPool : ArrayPool<byte>
        {
            public int Rented;
            public int Returned;

            public override byte[] Rent(int minimumLength)
            {
                Rented++;
                return new byte[minimumLength];
            }

            public override void Return(byte[] array, bool clearArray = false) => Returned++;
        }

        [Test]
        public void DocumentsKnowTheirTypes()
        {
            var types = Types();
            var file = BJContainer.EncodeRaw(BJHex.Decode("100108" + "0000000000000000"), default);
            Assert.DoesNotThrow(() => BJContainer.Decode(file).Dispose());
            Assert.AreEqual(BJErrorCode.StructSizeMismatch,
                Assert.Throws<BJFormatException>(() => BJContainer.Decode(file, default, null, null, true, types))!.Code);
            using var doc = BJContainer.Decode(BJContainer.Encode(BJValue.FromStruct(new Vec3(1, 2, 3), types), default), default, null, null, true, types);
            Assert.AreSame(types, doc.Types);
            Assert.AreEqual(new Vec3(1, 2, 3), doc.ReadRoot().AsStruct().As<Vec3>());
        }

        [Test]
        public void SelfTestChecksGameTypes()
        {
            var report = BJSelfTest.Run(Types());
            Assert.IsTrue(report.Passed, report.Summary);
            Assert.Greater(report.Checks, BJSelfTest.Run().Checks);
        }
    }
}
