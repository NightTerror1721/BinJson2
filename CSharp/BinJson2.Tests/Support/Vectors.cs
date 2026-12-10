#nullable enable

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>Loads the shared vectors in spec/vectors and turns their typed notation into canonical text or writer calls.</summary>
    public static class Vectors
    {
        private static string? s_dir;

        public static string Directory => s_dir ??= Locate();

        private static readonly Dictionary<string, List<object?>> s_files = new Dictionary<string, List<object?>>();

        public static List<object?> Load(string file)
        {
            if (!s_files.TryGetValue(file, out var vectors))
            {
                var root = TestJson.Parse(File.ReadAllText(Path.Combine(Directory, file), Encoding.UTF8));
                vectors = (List<object?>)TestJson.Get(root, "vectors")!;
                s_files[file] = vectors;
            }
            return vectors;
        }

        public static object? Find(string file, string name) =>
            Load(file).First(v => (string)TestJson.Get(v, "name")! == name);

        private static string Locate()
        {
            // CI or a custom build can point directly at the shared vectors.
            var fromEnvironment = Environment.GetEnvironmentVariable("BINJSON2_VECTORS");
            if (!string.IsNullOrEmpty(fromEnvironment) && File.Exists(Path.Combine(fromEnvironment, "values.json")))
                return fromEnvironment;

            var starts = new[] { TestContext.CurrentContext.TestDirectory, System.IO.Directory.GetCurrentDirectory() };
            foreach (var start in starts)
            {
                // The test project copies spec/vectors next to the test assembly.
                var copied = Path.Combine(start, "vectors");
                if (File.Exists(Path.Combine(copied, "values.json")))
                    return copied;

                for (var dir = new DirectoryInfo(start); dir != null; dir = dir.Parent)
                {
                    foreach (var candidate in new[]
                    {
                        Path.Combine(dir.FullName, "spec", "vectors"),
                        // Unity projects may keep the package and the format spec under Assets.
                        Path.Combine(dir.FullName, "Assets", "BinJson2", "spec", "vectors"),
                        Path.Combine(dir.FullName, "Assets", "Libraries", "BinJson2", "spec", "vectors"),
                        // Layouts used before the repository reorganization.
                        Path.Combine(dir.FullName, "BinJson2", "Docs", "vectors"),
                        Path.Combine(dir.FullName, "CSharp", "BinJson2", "Docs", "vectors"),
                        Path.Combine(dir.FullName, "Assets", "Libraries", "BinJson2", "Docs", "vectors"),
                        Path.Combine(dir.FullName, "Assets", "BinJson2", "Docs", "vectors"),
                    })
                    {
                        if (File.Exists(Path.Combine(candidate, "values.json")))
                            return candidate;
                    }
                }
            }
            throw new DirectoryNotFoundException(
                "spec/vectors not found above " + string.Join(", ", starts) +
                ". Set BINJSON2_VECTORS to the directory that contains values.json.");
        }

        public static string Kind(object? typed) => (string)((List<object?>)typed!)[0]!;

        private static BJTypeRegistry? s_registry;

        /// <summary>The registry of the vectors ("registry" and "extensions" of values.json): structs without a C# type, raw extensions.</summary>
        public static BJTypeRegistry Registry => s_registry ??= BuildRegistry();

        private static BJTypeRegistry BuildRegistry()
        {
            var root = TestJson.Parse(File.ReadAllText(Path.Combine(Directory, "values.json"), Encoding.UTF8));
            var types = new BJTypeRegistry();
            foreach (var entry in (List<KeyValuePair<string, object?>>)TestJson.Get(root, "registry")!)
            {
                var fields = ((List<object?>)TestJson.Get(entry.Value, "fields")!).Select(f =>
                {
                    Assert.IsTrue(BJFieldTypes.TryParse((string)TestJson.Get(f, "type")!, out var type));
                    return ((string)TestJson.Get(f, "name")!, type);
                }).ToArray();
                types.RegisterStruct(int.Parse(entry.Key, CultureInfo.InvariantCulture), (string)TestJson.Get(entry.Value, "name")!, BJStructLayout.Create(fields));
            }
            foreach (var entry in (List<KeyValuePair<string, object?>>)TestJson.Get(root, "extensions")!)
                types.RegisterExtension(int.Parse(entry.Key, CultureInfo.InvariantCulture), (string)entry.Value!);
            return types.Seal();
        }

        /// <summary>The record bytes of a struct given as an object of JSON numbers and bools.</summary>
        public static byte[] StructBytes(int typeId, object? fields)
        {
            Assert.IsTrue(Registry.TryGetStruct(typeId, out var type), "type " + typeId);
            var record = new byte[type.Size];
            foreach (var pair in (List<KeyValuePair<string, object?>>)fields!)
                type.Layout.SetField(record, type.Layout.IndexOf(pair.Key), ValueOf(pair.Value));
            return record;
        }

        /// <summary>A plain JSON value of the vector notation (number, bool, string) as a DOM value.</summary>
        public static BJValue ValueOf(object? json)
        {
            switch (json)
            {
                case bool b: return b;
                case string text: return text;
                case JsonNumber n:
                    if (n.Text.IndexOfAny(new[] { '.', 'e', 'E' }) >= 0)
                        return n.AsDouble;
                    if (n.Text.StartsWith("-", StringComparison.Ordinal))
                        return long.Parse(n.Text, CultureInfo.InvariantCulture);
                    return ulong.Parse(n.Text, CultureInfo.InvariantCulture);
                default: throw new NotSupportedException(json?.GetType().Name);
            }
        }

        /// <summary>Canonical text (see BJCanonical) of a typed-notation value.</summary>
        public static string Canonical(object? typed)
        {
            var list = (List<object?>)typed!;
            var arg = list.Count > 1 ? list[1] : null;
            switch ((string)list[0]!)
            {
                case "null": return "null";
                case "bool": return (bool)arg! ? "true" : "false";
                case "int": return "i:" + ((JsonNumber)arg!).Text;
                case "f32":
                    return "f:" + (arg is string h32 ? h32 : BJHex.Encode(BitConverter.GetBytes((float)((JsonNumber)arg!).AsDouble)));
                case "f64":
                    return "d:" + (arg is string h64 ? h64 : BJHex.Encode(BitConverter.GetBytes(((JsonNumber)arg!).AsDouble)));
                case "str": return "s:" + BJHex.Encode(Encoding.UTF8.GetBytes((string)arg!));
                case "bin": return "b:" + (string)arg!;
                case "guid": return "g:" + (string)arg!;
                case "time": return "t:" + ((JsonNumber)arg!).Text;
                case "arr": return "[" + string.Join(",", ((List<object?>)arg!).Select(Canonical)) + "]";
                case "obj":
                    return "{" + string.Join(",", ((List<object?>)arg!).Select(p =>
                    {
                        var pair = (List<object?>)p!;
                        return BJHex.Encode(Encoding.UTF8.GetBytes((string)pair[0]!)) + "=" + Canonical(pair[1]);
                    })) + "}";
                case "tarr":
                {
                    var t = (string)arg!;
                    return "ta:" + t + "[" + string.Join(",", ((List<object?>)list[2]!).Select(x => Element(t, x))) + "]";
                }
                case "struct":
                {
                    int id = (int)((JsonNumber)arg!).AsLong;
                    return "st:" + id + ":" + BJHex.Encode(StructBytes(id, list[2]));
                }
                case "block":
                {
                    int id = (int)((JsonNumber)arg!).AsLong;
                    Registry.TryGetStruct(id, out var type);
                    var records = (List<object?>)list[2]!;
                    return "bl:" + id + ":" + type.Size + ":" + records.Count + ":" + string.Concat(records.Select(r => BJHex.Encode(StructBytes(id, r))));
                }
                case "ext":
                    return "ex:" + ((JsonNumber)arg!).AsLong + ":" + (string)list[2]!;
                default: throw new NotSupportedException((string)list[0]!);
            }
        }

        private static string Element(string t, object? x)
        {
            switch (t)
            {
                case "bool": return (bool)x! ? "true" : "false";
                case "int": return "i:" + ((JsonNumber)x!).Text;
                case "float32": return "f:" + BJHex.Encode(BitConverter.GetBytes((float)((JsonNumber)x!).AsDouble));
                case "float64": return "d:" + BJHex.Encode(BitConverter.GetBytes(((JsonNumber)x!).AsDouble));
                case "string": return "s:" + BJHex.Encode(Encoding.UTF8.GetBytes((string)x!));
                case "guid": return "g:" + Guid.Parse((string)x!).ToString("D");
                default: throw new NotSupportedException(t);
            }
        }

        /// <summary>Writes a typed-notation value with direct writer calls (independent of the reader).</summary>
        public static void Write(BJWriter w, object? typed, bool unknownCounts)
        {
            var list = (List<object?>)typed!;
            var arg = list.Count > 1 ? list[1] : null;
            switch ((string)list[0]!)
            {
                case "null": w.WriteNull(); break;
                case "bool": w.Write((bool)arg!); break;
                case "int":
                {
                    var text = ((JsonNumber)arg!).Text;
                    if (text.StartsWith("-", StringComparison.Ordinal))
                        w.Write(long.Parse(text, CultureInfo.InvariantCulture));
                    else
                        w.Write(ulong.Parse(text, CultureInfo.InvariantCulture));
                    break;
                }
                case "f32":
                    w.Write(arg is string h32 ? BitConverter.ToSingle(BJHex.Decode(h32), 0) : (float)((JsonNumber)arg!).AsDouble);
                    break;
                case "f64":
                    w.Write(arg is string h64 ? BitConverter.ToDouble(BJHex.Decode(h64), 0) : ((JsonNumber)arg!).AsDouble);
                    break;
                case "str": w.Write((string)arg!); break;
                case "bin": w.WriteBinary(BJHex.Decode((string)arg!)); break;
                case "guid": w.Write(Guid.Parse((string)arg!)); break;
                case "time": w.WriteTimestamp(((JsonNumber)arg!).AsLong); break;
                case "arr":
                {
                    var items = (List<object?>)arg!;
                    w.BeginArray(unknownCounts ? -1 : items.Count);
                    foreach (var item in items)
                        Write(w, item, unknownCounts);
                    w.EndArray();
                    break;
                }
                case "obj":
                {
                    var fields = (List<object?>)arg!;
                    w.BeginObject(unknownCounts ? -1 : fields.Count);
                    foreach (var f in fields)
                    {
                        var pair = (List<object?>)f!;
                        w.Key((string)pair[0]!);
                        Write(w, pair[1], unknownCounts);
                    }
                    w.EndObject();
                    break;
                }
                case "tarr":
                {
                    var items = (List<object?>)list[2]!;
                    switch ((string)arg!)
                    {
                        case "bool": w.WriteArray(items.Select(x => (bool)x!).ToArray().AsSpan()); break;
                        case "int": w.WriteArray(items.Select(x => ((JsonNumber)x!).AsLong).ToArray().AsSpan()); break;
                        case "float32": w.WriteArray(items.Select(x => (float)((JsonNumber)x!).AsDouble).ToArray().AsSpan()); break;
                        case "float64": w.WriteArray(items.Select(x => ((JsonNumber)x!).AsDouble).ToArray().AsSpan()); break;
                        case "string": w.WriteArray(items.Select(x => (string)x!).ToArray().AsSpan()); break;
                        case "guid": w.WriteArray(items.Select(x => Guid.Parse((string)x!)).ToArray().AsSpan()); break;
                        default: throw new NotSupportedException((string)arg!);
                    }
                    break;
                }
                case "struct":
                {
                    int id = (int)((JsonNumber)arg!).AsLong;
                    w.WriteRawStruct(id, StructBytes(id, list[2]));
                    break;
                }
                case "block":
                {
                    int id = (int)((JsonNumber)arg!).AsLong;
                    Registry.TryGetStruct(id, out var type);
                    var records = (List<object?>)list[2]!;
                    var data = records.SelectMany(r => StructBytes(id, r)).ToArray();
                    w.WriteRawBlock(id, type.Size, records.Count, data);
                    break;
                }
                case "ext":
                    w.WriteRawExtension((int)((JsonNumber)arg!).AsLong, BJHex.Decode((string)list[2]!));
                    break;
                default: throw new NotSupportedException((string)list[0]!);
            }
        }

        public static BJReadLimits LimitsOf(object? vector)
        {
            var limits = BJReadLimits.Default;
            var spec = TestJson.Get(vector, "limits");
            if (spec is null)
                return limits;
            if (TestJson.Get(spec, "preset") is string preset)
            {
                limits = preset switch
                {
                    "Save" => BJReadLimits.Save,
                    "Trusted" => BJReadLimits.Trusted,
                    _ => BJReadLimits.Pack,
                };
            }
            if (TestJson.Get(spec, "maxDepth") is JsonNumber depth)
                limits = limits.WithMaxDepth((int)depth.AsLong);
            if (TestJson.Get(spec, "maxStringBytes") is JsonNumber strings)
                limits = limits.WithMaxStringBytes((int)strings.AsLong);
            if (TestJson.Get(spec, "maxContainerCount") is JsonNumber count)
                limits = limits.WithMaxContainerCount((int)count.AsLong);
            return limits;
        }
    }
}
