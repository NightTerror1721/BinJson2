#nullable enable

using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

namespace BinJson2
{
    /// <summary>Result of <see cref="BJSelfTest.Run"/>.</summary>
    public sealed class BJSelfTestReport
    {
        internal BJSelfTestReport(int checks, string[] failures)
        {
            Checks = checks;
            Failures = failures;
        }

        public bool Passed => Failures.Count == 0;

        /// <summary>Checks run.</summary>
        public int Checks { get; }

        /// <summary>One line per failed check: vector name and what went wrong.</summary>
        public IReadOnlyList<string> Failures { get; }

        /// <summary>One line for the log, plus the first failures.</summary>
        public string Summary
        {
            get
            {
                var sb = new StringBuilder();
                sb.Append("BinJson2 ").Append(BJVersion.Library).Append(" self-test: ")
                  .Append(Checks - Failures.Count).Append('/').Append(Checks).Append(" checks passed");
                for (int i = 0; i < Failures.Count && i < 10; i++)
                    sb.Append("\n  FAIL ").Append(Failures[i]);
                if (Failures.Count > 10)
                    sb.Append("\n  … and ").Append(Failures.Count - 10).Append(" more");
                return sb.ToString();
            }
        }
    }

    /// <summary>
    /// Runs the embedded test vectors (spec/vectors) through this build's reader and writer, including typed arrays,
    /// structs and blocks of C# structs of its own and an extension with a converter. The game calls it in development
    /// builds to catch behaviour that differs between Mono in the editor and IL2CPP. Never throws.
    /// </summary>
    public static class BJSelfTest
    {
        public static BJSelfTestReport Run() => Run(null);

        /// <summary>
        /// Like <see cref="Run()"/>, and also checks every struct of <paramref name="gameTypes"/>: its layout reads and writes
        /// each field, and (for structs bound to a C# type) a record goes through the C# struct unchanged.
        /// </summary>
        public static BJSelfTestReport Run(BJTypeRegistry? gameTypes)
        {
            var failures = new List<string>();
            int checks = 0;

            checks++;
            try
            {
                BJVersion.EnsurePlatform();
            }
            catch (Exception e)
            {
                failures.Add("platform: " + e.Message);
            }

            BJTypeRegistry registry;
            try
            {
                registry = BJSelfTestVectors.Registry();
            }
            catch (Exception e)
            {
                failures.Add("vector registry: " + e.GetType().Name + ": " + e.Message);
                return new BJSelfTestReport(checks + 1, failures.ToArray());
            }

            var plain = BJWriterOptions.Default;
            var interning = new BJWriterOptions(internStrings: true);

            foreach (var v in BJSelfTestVectors.Values())
            {
                byte[] bytes;
                try
                {
                    bytes = BJHex.Decode(v.Hex);
                }
                catch (Exception e)
                {
                    checks++;
                    failures.Add(v.Name + ": bad hex: " + e.Message);
                    continue;
                }

                bool readOk = true;
                for (int pass = 0; pass < 2; pass++)
                {
                    checks++;
                    try
                    {
                        string text = BJCanonical.Dump(bytes, BJReadLimits.Default, pass == 1 ? registry : null);
                        if (text != v.Canonical)
                        {
                            failures.Add(v.Name + (pass == 1 ? ": read (registry) " : ": read ") + text + ", expected " + v.Canonical);
                            readOk = false;
                        }
                    }
                    catch (Exception e)
                    {
                        failures.Add(v.Name + ": read failed: " + e.Message);
                        readOk = false;
                    }
                }
                if (!readOk)
                    continue;

                var options = v.Intern ? interning : plain;

                // DOM: bytes -> tree -> bytes, and tree -> JSON -> tree, without and with the registry.
                for (int pass = 0; pass < 2; pass++)
                {
                    checks++;
                    var types = pass == 1 ? registry : null;
                    try
                    {
                        var tree = BJValue.Decode(bytes, BJReadLimits.Default, types);
                        if (!tree.Encode(options).AsSpan().SequenceEqual(bytes))
                            failures.Add(v.Name + ": DOM write differs");
                        var jsonOptions = types is null ? BJJsonOptions.Default : new BJJsonOptions(types: types);
                        string json;
                        try
                        {
                            json = BJJson.Serialize(tree, jsonOptions);
                        }
                        catch (InvalidOperationException)
                        {
                            json = string.Empty; // NaN or infinity: no JSON form
                        }
                        if (json.Length > 0 && !BJJson.Parse(json, default, jsonOptions).DeepEquals(tree))
                            failures.Add(v.Name + ": JSON round trip differs: " + json);
                    }
                    catch (Exception e)
                    {
                        failures.Add(v.Name + ": DOM failed: " + e.Message);
                    }
                }

                for (int pass = 0; pass < 2; pass++)
                {
                    checks++;
                    try
                    {
                        using var w = new BJWriter(options);
                        var r = new BJReader(bytes);
                        try
                        {
                            BJCanonical.Transcode(ref r, w, pass == 1);
                            r.Finish();
                        }
                        finally
                        {
                            r.Dispose();
                        }
                        if (!w.WrittenSpan.SequenceEqual(bytes))
                            failures.Add(v.Name + (pass == 1 ? ": write (unknown counts) " : ": write ") + BJHex.Encode(w.WrittenSpan) + ", expected " + v.Hex);
                    }
                    catch (Exception e)
                    {
                        failures.Add(v.Name + ": write failed: " + e.Message);
                    }
                }
            }

            foreach (var v in BJSelfTestVectors.Invalid())
            {
                checks++;
                try
                {
                    var limits = BJReadLimits.Default;
                    if (v.MaxDepth > 0)
                        limits = limits.WithMaxDepth(v.MaxDepth);
                    if (v.MaxStringBytes >= 0)
                        limits = limits.WithMaxStringBytes(v.MaxStringBytes);
                    if (v.MaxContainerCount >= 0)
                        limits = limits.WithMaxContainerCount(v.MaxContainerCount);

                    var bytes = BJHex.Decode(v.Hex);
                    using var r = new BJReader(bytes, limits, v.Registry ? registry : null);
                    r.Skip();
                    r.Finish();
                    failures.Add(v.Name + ": accepted, expected " + v.Error);
                }
                catch (BJFormatException e)
                {
                    if (e.Code != v.Error || e.Limit != v.Limit)
                        failures.Add(v.Name + ": " + e.Code + "/" + e.Limit + ", expected " + v.Error + "/" + v.Limit);
                }
                catch (Exception e)
                {
                    failures.Add(v.Name + ": " + e.GetType().Name + ": " + e.Message);
                }
            }

            RunTypedStructs(failures, ref checks);
            RunContainers(failures, ref checks);
            if (gameTypes != null)
                RunGameTypes(gameTypes, failures, ref checks);

            return new BJSelfTestReport(checks, failures.ToArray());
        }

        // ------------------------------------------------------------------ C# structs, typed arrays, converters

        [StructLayout(LayoutKind.Sequential, Pack = 1)]
        private struct SelfTestPoint
        {
            public float X, Y, Z;
        }

        [StructLayout(LayoutKind.Sequential, Pack = 1)]
        private struct SelfTestRecord
        {
            public byte Flags;
            public sbyte Kind;
            public ushort Level;
            public int Score;
            public uint TimeMs;
        }

        [StructLayout(LayoutKind.Sequential, Pack = 1)]
        private struct SelfTestAll
        {
            public sbyte A;
            public byte B;
            public short C;
            public ushort D;
            public int E;
            public uint F;
            public long G;
            public ulong H;
            public float I;
            public double J;
            public bool K;
        }

        private sealed class SelfTestTag
        {
            public string Name = string.Empty;
            public int Level;
        }

        private sealed class SelfTestTagConverter : BJConverter<SelfTestTag>
        {
            private readonly BJKeyMap _keys = new BJKeyMap("name", "level");

            public override void Write(BJWriter writer, in SelfTestTag value)
            {
                writer.BeginObject(2);
                writer.Write("name", value.Name);
                writer.Write("level", value.Level);
                writer.EndObject();
            }

            public override SelfTestTag Read(ref BJReader reader)
            {
                var tag = new SelfTestTag();
                reader.BeginObject(out int count);
                for (int i = 0; i < count; i++)
                {
                    switch (reader.ReadKey(_keys))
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

        private static byte[] VectorBytes(string name)
        {
            foreach (var v in BJSelfTestVectors.Values())
            {
                if (v.Name == name)
                    return BJHex.Decode(v.Hex);
            }
            throw new InvalidOperationException("No vector " + name + ".");
        }

        /// <summary>The struct and block vectors through C# structs (MemoryMarshal), typed arrays through spans, and a converter.</summary>
        private static void RunTypedStructs(List<string> failures, ref int checks)
        {
            BJTypeRegistry typed;
            BJStructType<SelfTestPoint> pt3;
            BJStructType<SelfTestRecord> rec;
            BJStructType<SelfTestAll> allf;
            BJExtensionType<SelfTestTag> tagType;
            checks++;
            try
            {
                var layouts = BJSelfTestVectors.Registry();
                layouts.TryGetStruct(1, out var p);
                layouts.TryGetStruct(2, out var r);
                layouts.TryGetStruct(3, out var a);
                typed = new BJTypeRegistry();
                pt3 = typed.RegisterStruct<SelfTestPoint>(1, "pt3", p.Layout);
                rec = typed.RegisterStruct<SelfTestRecord>(2, "rec", r.Layout);
                allf = typed.RegisterStruct<SelfTestAll>(3, "allf", a.Layout);
                tagType = typed.RegisterExtension(41, "self_tag", new SelfTestTagConverter());
                typed.Seal();
            }
            catch (Exception e)
            {
                failures.Add("typed registry: " + e.GetType().Name + ": " + e.Message);
                return;
            }
            var options = new BJWriterOptions(types: typed);

            Check(failures, ref checks, "struct_pt3 as C#", () =>
            {
                var bytes = VectorBytes("struct_pt3");
                var r = new BJReader(bytes, default, typed);
                SelfTestPoint point;
                try
                {
                    point = r.ReadStruct<SelfTestPoint>();
                    r.Finish();
                }
                finally
                {
                    r.Dispose();
                }
                if (point.X != 1.5f || point.Y != -2f || point.Z != 0.25f)
                    return "read " + point.X + "," + point.Y + "," + point.Z;
                using var w = new BJWriter(options);
                w.WriteStruct(point);
                return w.WrittenSpan.SequenceEqual(bytes) ? null : "wrote " + BJHex.Encode(w.WrittenSpan);
            });

            Check(failures, ref checks, "struct_allf as C#", () =>
            {
                var bytes = VectorBytes("struct_allf");
                var value = BJValue.Decode(bytes, default, typed).AsStruct().As<SelfTestAll>();
                if (value.A != -1 || value.B != 255 || value.C != -2 || value.D != 65535 || value.E != -3 || value.F != uint.MaxValue ||
                    value.G != -4 || value.H != ulong.MaxValue || value.I != 1.5f || value.J != -2.5 || !value.K)
                    return "fields differ";
                using var w = new BJWriter(options);
                w.WriteStruct(allf, value);
                return w.WrittenSpan.SequenceEqual(bytes) ? null : "wrote " + BJHex.Encode(w.WrittenSpan);
            });

            Check(failures, ref checks, "block_rec as C#", () =>
            {
                var bytes = VectorBytes("block_rec");
                var r = new BJReader(bytes, default, typed);
                SelfTestRecord[] records;
                try
                {
                    records = r.ReadBlock(rec);
                    r.Finish();
                }
                finally
                {
                    r.Dispose();
                }
                if (records.Length != 2 || records[0].Flags != 5 || records[0].Kind != -1 || records[0].Level != 156 ||
                    records[0].Score != 2500000 || records[0].TimeMs != 61234 || records[1].Level != 1)
                    return "records differ";
                using var w = new BJWriter(options);
                w.WriteBlock<SelfTestRecord>(records);
                return w.WrittenSpan.SequenceEqual(bytes) ? null : "wrote " + BJHex.Encode(w.WrittenSpan);
            });

            Check(failures, ref checks, "typed arrays through spans", () =>
            {
                var ints = VectorBytes("tarr_int");
                var floats = VectorBytes("tarr_f32");
                var r1 = new BJReader(ints);
                long[] longs;
                try
                {
                    longs = r1.ReadInt64Array();
                    r1.Finish();
                }
                finally
                {
                    r1.Dispose();
                }
                var r2 = new BJReader(floats);
                float[] singles;
                try
                {
                    singles = r2.ReadSingleArray();
                    r2.Finish();
                }
                finally
                {
                    r2.Dispose();
                }
                using var w = new BJWriter();
                w.WriteArray(longs);
                if (!w.WrittenSpan.SequenceEqual(ints))
                    return "int array wrote " + BJHex.Encode(w.WrittenSpan);
                w.Reset();
                w.WriteArray(singles);
                return w.WrittenSpan.SequenceEqual(floats) ? null : "float32 array wrote " + BJHex.Encode(w.WrittenSpan);
            });

            Check(failures, ref checks, "extension with a converter", () =>
            {
                using var w = new BJWriter(options);
                w.BeginArray(2);
                w.WriteExtension(new SelfTestTag { Name = "self-test", Level = 156 });
                w.WriteStruct(pt3, new SelfTestPoint { X = 1, Y = 2, Z = 3 });
                w.EndArray();
                var bytes = w.ToArray();
                var r = new BJReader(bytes, default, typed);
                SelfTestTag tag;
                try
                {
                    r.BeginArray(out _);
                    tag = r.ReadExtension(tagType);
                    r.Skip();
                    r.EndArray();
                    r.Finish();
                }
                finally
                {
                    r.Dispose();
                }
                if (tag.Name != "self-test" || tag.Level != 156)
                    return "read " + tag.Name + "/" + tag.Level;
                var json = new BJJsonOptions(types: typed);
                var tree = BJValue.Decode(bytes, default, typed);
                var text = BJJson.Serialize(tree, json);
                if (!BJJson.Parse(text, default, json).DeepEquals(tree))
                    return "JSON round trip differs: " + text;
                return tree.AsArray()[0].AsExtension().As<SelfTestTag>().Level == 156 ? null : "DOM extension differs";
            });
        }

        /// <summary>Every struct of the game's registry: each field through its layout, and a record through the C# struct.</summary>
        private static void RunGameTypes(BJTypeRegistry gameTypes, List<string> failures, ref int checks)
        {
            foreach (var t in gameTypes.Types)
            {
                if (!(t is BJStructType type))
                    continue;
                Check(failures, ref checks, "game type " + type, () => type.SelfCheck());
            }
        }

        private static void Check(List<string> failures, ref int checks, string name, Func<string?> check)
        {
            checks++;
            try
            {
                var problem = check();
                if (problem != null)
                    failures.Add(name + ": " + problem);
            }
            catch (Exception e)
            {
                failures.Add(name + ": " + e.GetType().Name + ": " + e.Message);
            }
        }

        /// <summary>Container vectors (xxHash64, HMAC-SHA256, Deflate, sections) and an encode/decode round trip.</summary>
        private static void RunContainers(List<string> failures, ref int checks)
        {
            foreach (var v in BJSelfTestVectors.Containers())
            {
                checks++;
                try
                {
                    using var key = v.KeyHex.Length > 0 ? BJIntegrityKey.FromBytes(BJHex.Decode(v.KeyHex)) : null;
                    using var doc = BJContainer.Decode(BJHex.Decode(v.Hex), BJReadLimits.Default, key);
                    string summary = Summary(doc);
                    if (summary != v.Summary)
                        failures.Add(v.Name + ": container read as " + summary + ", expected " + v.Summary);
                }
                catch (Exception e)
                {
                    failures.Add(v.Name + ": container failed: " + e.GetType().Name + ": " + e.Message);
                }
            }

            foreach (var v in BJSelfTestVectors.InvalidContainers())
            {
                checks++;
                try
                {
                    using var key = v.KeyHex.Length > 0 ? BJIntegrityKey.FromBytes(BJHex.Decode(v.KeyHex)) : null;
                    BJFourCC? kind = v.ExpectKind.Length > 0 ? new BJFourCC(v.ExpectKind) : (BJFourCC?)null;
                    var limits = v.Preset == "Save" ? BJReadLimits.Save : BJReadLimits.Default;
                    using var doc = BJContainer.Decode(BJHex.Decode(v.Hex), limits, key, kind);
                    failures.Add(v.Name + ": container accepted, expected " + v.Error);
                }
                catch (BJFormatException e)
                {
                    if (e.Code != v.Error || e.Limit != v.Limit)
                        failures.Add(v.Name + ": " + e.Code + "/" + e.Limit + ", expected " + v.Error + "/" + v.Limit);
                }
                catch (Exception e)
                {
                    failures.Add(v.Name + ": " + e.GetType().Name + ": " + e.Message);
                }
            }

            // Encoder: Deflate and HMAC made by this build, read back by this build.
            checks++;
            try
            {
                var tree = new BJArray();
                for (int i = 0; i < 600; i++)
                    tree.Add("self-test " + (i % 7));
                using var key = BJIntegrityKey.Generate();
                using var sections = new BJSectionsWriter();
                sections.Add("tree", 1, tree);
                sections.Add("number", 2, BJValue.FromInt64(-12345));
                var file = BJContainer.Encode(sections, new BJEncodeOptions(new BJFourCC("SELF"), 3, BJCompression.Deflate, key: key));
                using var doc = BJContainer.Decode(file, BJReadLimits.Default, key, new BJFourCC("SELF"));
                if (!doc.Header.IsCompressed || !doc.ReadSection("tree").DeepEquals(tree) || doc.ReadSection("number").AsInt64() != -12345)
                    failures.Add("container round trip: values differ");
            }
            catch (Exception e)
            {
                failures.Add("container round trip: " + e.GetType().Name + ": " + e.Message);
            }
        }

        private static string Summary(BJDocument doc)
        {
            var sb = new StringBuilder();
            uint kind = doc.Kind.Value;
            for (int i = 0; i < 4; i++)
                sb.Append(((byte)(kind >> (8 * i))).ToString("x2"));
            sb.Append('|').Append(doc.ContentVersion).Append('|').Append((int)doc.Header.Flags).Append('|');
            if (!doc.HasSections)
                return sb.Append(BJCanonical.Dump(doc.Body, doc.Limits)).ToString();
            for (int i = 0; i < doc.SectionCount; i++)
            {
                var s = doc.GetSection(i);
                if (i > 0)
                    sb.Append(';');
                sb.Append(s.Name).Append(':').Append(s.Version).Append('=').Append(BJCanonical.Dump(doc.GetRawSection(s.Name), doc.Limits));
            }
            return sb.ToString();
        }
    }
}
