#nullable enable

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace BinJson2.Benchmarks
{
    /// <summary>
    /// PERF-001 / ADR 0017 benchmark harness for the C# reference implementation.
    /// <para>
    /// Reads <c>spec/benchmarks/corpus.json</c> (the same fixture as the C++ harness), measures the
    /// operations listed in <c>README.md</c> on the named documents and writes the shared CSV to
    /// stdout. The machine header and diagnostics go to stderr so stdout stays a clean CSV.
    /// </para>
    /// <para>
    /// The corpus is a fixture: it is never generated or modified here. A missing or malformed
    /// document is reported as a short error and a non-zero exit code, not an exception dump.
    /// </para>
    /// </summary>
    internal static class Program
    {
        /// <summary>The limits every decode uses (<see cref="BJReadLimits.Default"/> is the Pack preset).</summary>
        private static readonly BJReadLimits s_limits = BJReadLimits.Default;

        /// <summary>The container kind of the corpus (<c>BENC</c>, content version 1).</summary>
        private static readonly BJFourCC s_kind = new BJFourCC("BENC");

        /// <summary>Consumes the return of every timed call so the JIT cannot discard the work.</summary>
        private static long s_sink;

        private static int Main(string[] args)
        {
            CultureInfo.CurrentCulture = CultureInfo.InvariantCulture;
            CultureInfo.CurrentUICulture = CultureInfo.InvariantCulture;
            CultureInfo.DefaultThreadCurrentCulture = CultureInfo.InvariantCulture;
            CultureInfo.DefaultThreadCurrentUICulture = CultureInfo.InvariantCulture;
            try
            {
                return Run(args);
            }
            catch (BenchmarkException e)
            {
                Console.Error.WriteLine("binjson2_bench: error: " + e.Message);
                return 2;
            }
            catch (Exception e)
            {
                Console.Error.WriteLine("binjson2_bench: error: " + e.GetType().Name + ": " + e.Message);
                Console.Error.WriteLine(e.StackTrace);
                return 2;
            }
        }

        private static int Run(string[] args)
        {
            var options = Options.Parse(args);
            if (options.Help)
            {
                PrintUsage(Console.Out);
                return 0;
            }

            string corpusPath = CorpusLocator.Find(options.CorpusPath);
            Corpus corpus = Corpus.Load(corpusPath);
            BJTypeRegistry registry = BuildRegistry(corpus);

            PrintMachineHeader(corpus, options);

            var rows = new List<Row>();
            using (var harness = new Harness(corpus, registry, options, rows))
            {
                harness.Run();
            }

            // Sorted so two runs (and the C++ harness) can be compared row by row.
            var ordered = rows
                .OrderBy(r => r.Metric, StringComparer.Ordinal)
                .ThenBy(r => r.Document, StringComparer.Ordinal)
                .ToList();

            Console.Out.WriteLine("metric,document,median_ms,min_ms,max_ms,mb_per_s");
            foreach (var row in ordered)
                Console.Out.WriteLine(row.ToCsv());
            Console.Out.Flush();

            Console.Error.WriteLine("# checksum: " + s_sink.ToString(CultureInfo.InvariantCulture));
            Console.Error.WriteLine("# rows: " + ordered.Count.ToString(CultureInfo.InvariantCulture));
            return 0;
        }

        // ------------------------------------------------------------------ corpus registry

        /// <summary>Registers the vector registry (types 1, 2, 3 and extension 40) and asserts its names and sizes.</summary>
        private static BJTypeRegistry BuildRegistry(Corpus corpus)
        {
            var registry = new BJTypeRegistry();
            try
            {
                foreach (var type in corpus.Types)
                {
                    var fields = new (string Name, BJFieldType Type)[type.Fields.Count];
                    for (int i = 0; i < fields.Length; i++)
                        fields[i] = (type.Fields[i].Name, type.Fields[i].Type);
                    registry.RegisterStruct(type.Id, type.Name, BJStructLayout.Create(fields));
                }
                foreach (var extension in corpus.Extensions)
                    registry.RegisterExtension(extension.Id, extension.Name);
                registry.Seal();
            }
            catch (Exception e) when (e is ArgumentException || e is InvalidOperationException)
            {
                throw new BenchmarkException("corpus: cannot build the type registry: " + e.Message);
            }

            AssertStruct(registry, 1, "pt3", 12);
            AssertStruct(registry, 2, "rec", 12);
            AssertStruct(registry, 3, "allf", 43);
            if (!registry.TryGetExtension(40, out var blob) || blob is null || blob.Name != "blob")
                throw new BenchmarkException("corpus: extension 40 must be registered as \"blob\".");
            return registry;
        }

        private static void AssertStruct(BJTypeRegistry registry, int id, string name, int size)
        {
            if (!registry.TryGetStruct(id, out var type))
                throw new BenchmarkException("corpus: registry type " + id + " (" + name + ") is missing.");
            if (type.Name != name)
                throw new BenchmarkException("corpus: registry type " + id + " is \"" + type.Name + "\", expected \"" + name + "\".");
            if (type.Size != size)
                throw new BenchmarkException("corpus: registry type " + id + " (" + name + ") is " + type.Size + " bytes, expected " + size + ".");
        }

        // ------------------------------------------------------------------ machine header

        private static void PrintMachineHeader(Corpus corpus, Options options)
        {
            string cpu = Environment.GetEnvironmentVariable("PROCESSOR_IDENTIFIER") ?? "unknown";
            Console.Error.WriteLine("# binjson2_bench (C#, PERF-001, ADR 0017)");
            Console.Error.WriteLine("# runtime: " + RuntimeInformation.FrameworkDescription + " (" + RuntimeInformation.ProcessArchitecture + ")");
            Console.Error.WriteLine("# os: " + RuntimeInformation.OSDescription + " (" + RuntimeInformation.OSArchitecture + ")");
            Console.Error.WriteLine("# cpu: " + Environment.ProcessorCount.ToString(CultureInfo.InvariantCulture) + " logical processors; " + cpu);
            Console.Error.WriteLine("# commit: " + Commit(corpus.Path));
            Console.Error.WriteLine("# corpus: " + corpus.Path);
            Console.Error.WriteLine("# corpus_fnv1a64: " + corpus.Hash.ToString("x16", CultureInfo.InvariantCulture));
            Console.Error.WriteLine("# warmup: " + options.Warmup.ToString(CultureInfo.InvariantCulture)
                + ", iterations: " + options.Iterations.ToString(CultureInfo.InvariantCulture)
                + ", filter: " + (options.Filter ?? "(none)"));
        }

        private static string Commit(string corpusPath)
        {
            string? fromEnvironment = Environment.GetEnvironmentVariable("BINJSON2_COMMIT");
            if (!string.IsNullOrWhiteSpace(fromEnvironment))
                return fromEnvironment!;
            try
            {
                string? root = FindGitRoot(Path.GetDirectoryName(corpusPath));
                if (root == null)
                    return "unknown";
                var startInfo = new ProcessStartInfo("git")
                {
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    UseShellExecute = false,
                    CreateNoWindow = true,
                };
                startInfo.ArgumentList.Add("-C");
                startInfo.ArgumentList.Add(root);
                startInfo.ArgumentList.Add("rev-parse");
                startInfo.ArgumentList.Add("--short");
                startInfo.ArgumentList.Add("HEAD");
                using var process = Process.Start(startInfo);
                if (process == null)
                    return "unknown";
                string text = process.StandardOutput.ReadToEnd().Trim();
                process.WaitForExit(2000);
                return text.Length > 0 ? text : "unknown";
            }
            catch (Exception)
            {
                // Git is optional for the harness: a missing binary or a non-repository checkout
                // only makes the header less specific.
                return "unknown";
            }
        }

        private static string? FindGitRoot(string? start)
        {
            if (string.IsNullOrEmpty(start))
                return null;
            DirectoryInfo? directory = new DirectoryInfo(start!);
            while (directory != null)
            {
                string dotGit = Path.Combine(directory.FullName, ".git");
                if (Directory.Exists(dotGit) || File.Exists(dotGit))
                    return directory.FullName;
                directory = directory.Parent;
            }
            return null;
        }

        private static void PrintUsage(TextWriter output)
        {
            output.WriteLine("BinJson2 benchmark harness (PERF-001, ADR 0017)");
            output.WriteLine();
            output.WriteLine("Usage:");
            output.WriteLine("  dotnet run -c Release --project CSharp/BinJson2.Benchmarks -- [options]");
            output.WriteLine();
            output.WriteLine("Options:");
            output.WriteLine("  --corpus <path>     Corpus JSON (default: spec/benchmarks/corpus.json found upward).");
            output.WriteLine("  --iterations <n>    Measured iterations per metric (default 7, at least 1).");
            output.WriteLine("  --warmup <n>        Warm-up iterations per metric (default 3).");
            output.WriteLine("  --filter <text>     Only rows whose metric or document contains <text>.");
            output.WriteLine("  --help, -h          This help.");
            output.WriteLine();
            output.WriteLine("Output: CSV on stdout (metric,document,median_ms,min_ms,max_ms,mb_per_s);");
            output.WriteLine("the machine header and diagnostics go to stderr. Use --no-build (after a");
            output.WriteLine("Release build) when stdout must contain only the CSV.");
        }

        // ------------------------------------------------------------------ harness

        private sealed class Harness : IDisposable
        {
            private static readonly string[] s_bareDocuments = { "values", "numbers", "strings", "save_small", "save_large" };
            private static readonly string[] s_requiredDocuments =
            {
                "values", "numbers", "strings", "save_small", "save_large",
                "container_plain", "container_deflate", "container_hmac_sections",
            };

            private readonly BJTypeRegistry _registry;
            private readonly Options _options;
            private readonly List<Row> _rows;
            private readonly Dictionary<string, CorpusDocument> _documents = new Dictionary<string, CorpusDocument>(StringComparer.Ordinal);
            private readonly Dictionary<string, BJValue> _dom = new Dictionary<string, BJValue>(StringComparer.Ordinal);
            private readonly Dictionary<string, string> _jsonText = new Dictionary<string, string>(StringComparer.Ordinal);
            private readonly Dictionary<string, int> _jsonBytes = new Dictionary<string, int>(StringComparer.Ordinal);
            private readonly Dictionary<string, BJIntegrityKey> _keys = new Dictionary<string, BJIntegrityKey>(StringComparer.Ordinal);
            private readonly BJWriterOptions _writerOptions;
            private readonly BJWriterOptions _internedWriterOptions;
            private readonly BJJsonOptions _jsonOptions;
            private string _tempPath = string.Empty;

            public Harness(Corpus corpus, BJTypeRegistry registry, Options options, List<Row> rows)
            {
                _registry = registry;
                _options = options;
                _rows = rows;
                _writerOptions = new BJWriterOptions(types: registry);
                _internedWriterOptions = new BJWriterOptions(internStrings: true, types: registry);
                _jsonOptions = new BJJsonOptions(nonFinite: BJNonFinite.AsString, types: registry);

                foreach (var document in corpus.Documents)
                    _documents[document.Name] = document;

                foreach (var name in s_requiredDocuments)
                {
                    if (!_documents.ContainsKey(name))
                        throw new BenchmarkException("corpus: required document \"" + name + "\" is missing.");
                }

                // Decode and serialize once: only the operation under test is timed afterwards.
                foreach (var name in s_bareDocuments)
                {
                    var document = _documents[name];
                    BJValue value;
                    try
                    {
                        value = BJValue.Decode(document.Data, s_limits, registry);
                    }
                    catch (BJFormatException e)
                    {
                        throw new BenchmarkException("corpus: document \"" + name + "\" does not decode: " + e.Message);
                    }
                    _dom[name] = value;
                    string text = BJJson.Serialize(value, _jsonOptions);
                    _jsonText[name] = text;
                    _jsonBytes[name] = Encoding.UTF8.GetByteCount(text);
                }

                foreach (var document in corpus.Documents)
                {
                    if (document.HmacKey != null)
                        _keys[document.Name] = BJIntegrityKey.FromBytes(document.HmacKey);
                }
            }

            public void Run()
            {
                _tempPath = Path.Combine(Path.GetTempPath(), "binjson2_bench_" + Guid.NewGuid().ToString("N") + ".bj2");
                RunBareMetrics();
                RunContainerDecodeMetrics();
                RunContainerEncodeMetrics();
                RunFileMetrics();
            }

            public void Dispose()
            {
                foreach (var key in _keys.Values)
                    key.Dispose();
                _keys.Clear();

                if (_tempPath.Length > 0)
                {
                    DeleteFile(_tempPath);
                    DeleteFile(BJFile.TempPath(_tempPath));
                    DeleteFile(BJFile.Backup1Path(_tempPath));
                    DeleteFile(BJFile.Backup2Path(_tempPath));
                    _tempPath = string.Empty;
                }
            }

            private static void DeleteFile(string path)
            {
                try
                {
                    File.Delete(path);
                }
                catch (IOException)
                {
                }
                catch (UnauthorizedAccessException)
                {
                }
            }

            // -------------------------------------------------------------- metrics

            private void RunBareMetrics()
            {
                foreach (var name in s_bareDocuments)
                {
                    var document = _documents[name];
                    var value = _dom[name];
                    long size = document.Data.Length;

                    Measure("stream_decode", name, size, () =>
                    {
                        var reader = new BJReader(document.Data, s_limits, _registry);
                        try
                        {
                            reader.Skip();
                            reader.Finish();
                        }
                        finally
                        {
                            reader.Dispose();
                        }
                        return (int)size;
                    });

                    Measure("dom_decode", name, size, () =>
                    {
                        var decoded = BJValue.Decode(document.Data, s_limits, _registry);
                        return decoded.IsArray ? decoded.AsArray().Count : 1;
                    });

                    long encoded = EncodeSize(value, _writerOptions);
                    Measure("encode", name, encoded, () => value.Encode(_writerOptions).Length);

                    long interned = EncodeSize(value, _internedWriterOptions);
                    Measure("encode_interned", name, interned, () => value.Encode(_internedWriterOptions).Length);

                    int jsonBytes = _jsonBytes[name];
                    string json = _jsonText[name];

                    Measure("json_serialize", name, jsonBytes, () => BJJson.Serialize(value, _jsonOptions).Length);
                    Measure("json_parse", name, jsonBytes, () =>
                    {
                        var parsed = BJJson.Parse(json, s_limits, _jsonOptions);
                        return parsed.IsArray ? 1 : 0;
                    });
                }
            }

            private void RunContainerDecodeMetrics()
            {
                foreach (var name in new[] { "container_plain", "container_deflate", "container_hmac_sections" })
                {
                    var document = _documents[name];
                    BJIntegrityKey? key = _keys.TryGetValue(name, out var found) ? found : null;
                    long size = document.Data.Length;
                    Measure("container_decode", name, size, () =>
                    {
                        using var opened = BJContainer.Decode(document.Data, s_limits, key, s_kind, validateValues: true, types: _registry);
                        return opened.Body.Length;
                    });
                }
            }

            private void RunContainerEncodeMetrics()
            {
                var large = _documents["save_large"];
                var plainOptions = new BJEncodeOptions(s_kind, 1, BJCompression.None);
                var deflateOptions = new BJEncodeOptions(s_kind, 1, BJCompression.Deflate);

                // The C++ harness wraps the already encoded save_large body; EncodeRaw matches that
                // and keeps the DOM encode out of the container metric.
                long plain = EncodeRawSize(large.Data, plainOptions);
                Measure("container_encode_plain", "save_large", plain, () => BJContainer.EncodeRaw(large.Data, plainOptions).Length);

                long deflated = EncodeRawSize(large.Data, deflateOptions);
                Measure("container_encode_deflate", "save_large", deflated, () => BJContainer.EncodeRaw(large.Data, deflateOptions).Length);

                var sectioned = _documents["container_hmac_sections"];
                if (sectioned.Sections.Count != 2 || sectioned.Sections[0].Name != "save_small" || sectioned.Sections[1].Name != "numbers")
                    throw new BenchmarkException(
                        "corpus: document \"container_hmac_sections\" must have the sections \"save_small\" and \"numbers\".");

                var sections = new List<(string Name, uint Version, byte[] Data)>(sectioned.Sections.Count);
                foreach (var section in sectioned.Sections)
                    sections.Add((section.Name, section.Version, _documents[section.Name].Data));

                long sectionBytes = EncodeSectionsRaw(sections).Length;
                Measure("container_encode_sections", "container_hmac_sections", sectionBytes, () => EncodeSectionsRaw(sections).Length);
            }

            private void RunFileMetrics()
            {
                var document = _documents["container_deflate"];
                byte[] input = document.Data;
                long size = input.Length;

                // One untimed write guarantees the read has a file even when file_write is filtered out.
                WriteFile(_tempPath, input);

                Measure("file_write", "container_deflate", size, () =>
                {
                    WriteFile(_tempPath, input);
                    return input.Length;
                });

                Measure("file_read", "container_deflate", size, () =>
                {
                    using var opened = BJFile.Read(_tempPath, s_limits, null, s_kind, validateValues: true, types: _registry);
                    return opened.Body.Length;
                });
            }

            private void Measure(string metric, string document, long bytes, Func<int> action)
            {
                if (!Include(metric, document))
                    return;

                for (int i = 0; i < _options.Warmup; i++)
                    s_sink += action();

                // One full collection between warm-up and measurement, not between measured
                // iterations: the timed loop stays identical across metrics and languages.
                GC.Collect();
                GC.WaitForPendingFinalizers();
                GC.Collect();

                var samples = new double[_options.Iterations];
                for (int i = 0; i < samples.Length; i++)
                {
                    var stopwatch = Stopwatch.StartNew();
                    s_sink += action();
                    stopwatch.Stop();
                    samples[i] = stopwatch.Elapsed.TotalMilliseconds;
                }

                Array.Sort(samples);
                double median = samples.Length % 2 == 1
                    ? samples[samples.Length / 2]
                    : (samples[samples.Length / 2 - 1] + samples[samples.Length / 2]) / 2.0;
                double min = samples[0];
                double max = samples[samples.Length - 1];
                double megabytesPerSecond = median > 0.0 ? (bytes * 1000.0) / (median * 1e6) : 0.0;
                _rows.Add(new Row(metric, document, median, min, max, megabytesPerSecond));
            }

            private bool Include(string metric, string document)
            {
                string? filter = _options.Filter;
                if (string.IsNullOrEmpty(filter))
                    return true;
                return metric.IndexOf(filter!, StringComparison.Ordinal) >= 0
                    || document.IndexOf(filter!, StringComparison.Ordinal) >= 0;
            }

            // -------------------------------------------------------------- helpers

            private static long EncodeSize(in BJValue value, BJWriterOptions options)
            {
                try
                {
                    return value.Encode(options).Length;
                }
                catch (Exception e) when (e is BJFormatException || e is InvalidOperationException)
                {
                    throw new BenchmarkException("corpus: the decoded document does not encode: " + e.Message);
                }
            }

            private static long EncodeRawSize(byte[] body, in BJEncodeOptions options)
            {
                try
                {
                    return BJContainer.EncodeRaw(body, options).Length;
                }
                catch (Exception e) when (!(e is OutOfMemoryException))
                {
                    throw new BenchmarkException("corpus: the save_large body does not encode as a container: " + e.Message);
                }
            }

            private static byte[] EncodeSectionsRaw(List<(string Name, uint Version, byte[] Data)> sections)
            {
                using var writer = new BJSectionsWriter();
                foreach (var section in sections)
                    writer.AddRaw(section.Name, section.Version, section.Data);
                return BJContainer.Encode(writer, new BJEncodeOptions(s_kind, 1, BJCompression.None));
            }

            private static void WriteFile(string path, byte[] data)
            {
                try
                {
                    BJFile.WriteAtomic(path, data, BJBackupPolicy.Fast);
                }
                catch (Exception e) when (e is IOException || e is UnauthorizedAccessException)
                {
                    throw new BenchmarkException("file: cannot write \"" + path + "\": " + e.Message);
                }
            }
        }

        // ------------------------------------------------------------------ report row

        private sealed class Row
        {
            public Row(string metric, string document, double medianMs, double minMs, double maxMs, double megabytesPerSecond)
            {
                Metric = metric;
                Document = document;
                MedianMs = medianMs;
                MinMs = minMs;
                MaxMs = maxMs;
                MegabytesPerSecond = megabytesPerSecond;
            }

            public string Metric { get; }
            public string Document { get; }
            public double MedianMs { get; }
            public double MinMs { get; }
            public double MaxMs { get; }
            public double MegabytesPerSecond { get; }

            public string ToCsv() =>
                Metric + "," + Document + "," + F(MedianMs) + "," + F(MinMs) + "," + F(MaxMs) + "," + F(MegabytesPerSecond);

            private static string F(double value) => value.ToString("F6", CultureInfo.InvariantCulture);
        }

        // ------------------------------------------------------------------ CLI

        private sealed class Options
        {
            public string? CorpusPath { get; set; }
            public int Iterations { get; set; } = 7;
            public int Warmup { get; set; } = 3;
            public string? Filter { get; set; }
            public bool Help { get; set; }

            public static Options Parse(string[] args)
            {
                var options = new Options();
                for (int i = 0; i < args.Length; i++)
                {
                    switch (args[i])
                    {
                        case "--corpus":
                            options.CorpusPath = Next(args, ref i);
                            break;
                        case "--iterations":
                            options.Iterations = ParseAtLeastOne(Next(args, ref i), "--iterations");
                            break;
                        case "--warmup":
                            options.Warmup = ParseNonNegative(Next(args, ref i), "--warmup");
                            break;
                        case "--filter":
                            options.Filter = Next(args, ref i);
                            break;
                        case "--help":
                        case "-h":
                            options.Help = true;
                            break;
                        default:
                            throw new BenchmarkException("unknown argument \"" + args[i] + "\". Use --help.");
                    }
                }
                return options;
            }

            private static string Next(string[] args, ref int index)
            {
                if (index + 1 >= args.Length)
                    throw new BenchmarkException("missing value for " + args[index] + ".");
                return args[++index];
            }

            private static int ParseAtLeastOne(string text, string what)
            {
                if (!int.TryParse(text, NumberStyles.Integer, CultureInfo.InvariantCulture, out int value) || value < 1)
                    throw new BenchmarkException(what + " needs an integer of at least 1, not \"" + text + "\".");
                return value;
            }

            private static int ParseNonNegative(string text, string what)
            {
                if (!int.TryParse(text, NumberStyles.Integer, CultureInfo.InvariantCulture, out int value) || value < 0)
                    throw new BenchmarkException(what + " needs an integer of at least 0, not \"" + text + "\".");
                return value;
            }
        }

        // ------------------------------------------------------------------ corpus locator

        private static class CorpusLocator
        {
            public static string Find(string? explicitPath)
            {
                if (!string.IsNullOrWhiteSpace(explicitPath))
                {
                    if (!File.Exists(explicitPath))
                        throw new BenchmarkException("corpus file not found: \"" + explicitPath + "\".");
                    return Path.GetFullPath(explicitPath!);
                }

                string? fromEnvironment = Environment.GetEnvironmentVariable("BINJSON2_CORPUS");
                if (!string.IsNullOrWhiteSpace(fromEnvironment))
                {
                    if (!File.Exists(fromEnvironment))
                        throw new BenchmarkException("BINJSON2_CORPUS points to a missing file: \"" + fromEnvironment + "\".");
                    return Path.GetFullPath(fromEnvironment!);
                }

                string? found = SearchUp(AppContext.BaseDirectory) ?? SearchUp(Directory.GetCurrentDirectory());
                if (found == null)
                    throw new BenchmarkException(
                        "spec/benchmarks/corpus.json was not found above the executable or the current directory. "
                        + "Pass --corpus <path> or set BINJSON2_CORPUS.");
                return found;
            }

            private static string? SearchUp(string start)
            {
                DirectoryInfo? directory = new DirectoryInfo(start);
                while (directory != null)
                {
                    string candidate = Path.Combine(directory.FullName, "spec", "benchmarks", "corpus.json");
                    if (File.Exists(candidate))
                        return candidate;
                    directory = directory.Parent;
                }
                return null;
            }
        }

        // ------------------------------------------------------------------ corpus model

        private sealed class Corpus
        {
            public string Path { get; set; } = string.Empty;
            public ulong Hash { get; set; }
            public byte[] HmacKey { get; set; } = Array.Empty<byte>();
            public List<TypeDefinition> Types { get; } = new List<TypeDefinition>();
            public List<ExtensionDefinition> Extensions { get; } = new List<ExtensionDefinition>();
            public List<CorpusDocument> Documents { get; } = new List<CorpusDocument>();

            public static Corpus Load(string path)
            {
                byte[] bytes;
                try
                {
                    bytes = File.ReadAllBytes(path);
                }
                catch (Exception e) when (e is IOException || e is UnauthorizedAccessException)
                {
                    throw new BenchmarkException("cannot read corpus file \"" + path + "\": " + e.Message);
                }

                JsonDocument json;
                try
                {
                    json = JsonDocument.Parse(bytes);
                }
                catch (JsonException e)
                {
                    throw new BenchmarkException("corpus file \"" + path + "\" is not valid JSON: " + e.Message);
                }

                using (json)
                {
                    JsonElement root = json.RootElement;
                    if (root.ValueKind != JsonValueKind.Object)
                        throw new BenchmarkException("corpus: the root is not a JSON object.");

                    var corpus = new Corpus { Path = path, Hash = Fnv1a64(bytes) };
                    corpus.HmacKey = ReadOptionalHex(root, "hmacKey", "corpus") ?? Array.Empty<byte>();
                    if (corpus.HmacKey.Length != 0 && corpus.HmacKey.Length != BJIntegrityKey.Size)
                        throw new BenchmarkException("corpus: hmacKey must be " + BJIntegrityKey.Size + " bytes, got " + corpus.HmacKey.Length + ".");

                    JsonElement registry = Required(root, "registry", "corpus");
                    if (registry.ValueKind != JsonValueKind.Object)
                        throw new BenchmarkException("corpus: \"registry\" is not an object.");
                    foreach (var entry in registry.EnumerateObject())
                        corpus.Types.Add(ReadType(entry));

                    JsonElement extensions = Required(root, "extensions", "corpus");
                    if (extensions.ValueKind != JsonValueKind.Object)
                        throw new BenchmarkException("corpus: \"extensions\" is not an object.");
                    foreach (var entry in extensions.EnumerateObject())
                        corpus.Extensions.Add(new ExtensionDefinition(ReadId(entry.Name, "extensions"), ReadString(entry.Value, "extensions " + entry.Name)));

                    JsonElement documents = Required(root, "documents", "corpus");
                    if (documents.ValueKind != JsonValueKind.Array)
                        throw new BenchmarkException("corpus: \"documents\" is not an array.");
                    foreach (var element in documents.EnumerateArray())
                        corpus.Documents.Add(ReadDocument(element));

                    corpus.Validate();
                    return corpus;
                }
            }

            private void Validate()
            {
                var names = new HashSet<string>(StringComparer.Ordinal);
                foreach (var document in Documents)
                {
                    if (!names.Add(document.Name))
                        throw new BenchmarkException("corpus: document \"" + document.Name + "\" appears twice.");
                    if (document.Data.Length == 0)
                        throw new BenchmarkException("corpus: document \"" + document.Name + "\" is empty.");
                    if (document.HmacKey != null)
                    {
                        if (document.HmacKey.Length != BJIntegrityKey.Size)
                            throw new BenchmarkException("corpus: hmacKey of \"" + document.Name + "\" must be " + BJIntegrityKey.Size + " bytes, got " + document.HmacKey.Length + ".");
                        if (HmacKey.Length > 0 && !document.HmacKey.AsSpan().SequenceEqual(HmacKey))
                            throw new BenchmarkException("corpus: document \"" + document.Name + "\" hmacKey differs from the top-level hmacKey.");
                    }
                }
            }

            private static ulong Fnv1a64(byte[] data)
            {
                ulong hash = 14695981039346656037UL;
                foreach (byte b in data)
                {
                    hash ^= b;
                    hash *= 1099511628211UL;
                }
                return hash;
            }

            private static TypeDefinition ReadType(JsonProperty entry)
            {
                int id = ReadId(entry.Name, "registry");
                JsonElement value = entry.Value;
                if (value.ValueKind != JsonValueKind.Object)
                    throw new BenchmarkException("corpus: registry " + entry.Name + " is not an object.");
                string name = ReadString(Required(value, "name", "registry " + entry.Name), "registry " + entry.Name + " name");
                JsonElement fields = Required(value, "fields", "registry " + entry.Name);
                if (fields.ValueKind != JsonValueKind.Array)
                    throw new BenchmarkException("corpus: registry " + entry.Name + " \"fields\" is not an array.");

                var parsedFields = new List<FieldDefinition>();
                foreach (var field in fields.EnumerateArray())
                {
                    if (field.ValueKind != JsonValueKind.Object)
                        throw new BenchmarkException("corpus: registry " + entry.Name + " has a non-object field.");
                    string fieldName = ReadString(Required(field, "name", "registry " + entry.Name + " field"), "registry " + entry.Name + " field name");
                    string typeName = ReadString(Required(field, "type", "registry " + entry.Name + " field \"" + fieldName + "\""), "registry " + entry.Name + " field \"" + fieldName + "\" type");
                    if (!BJFieldTypes.TryParse(typeName, out var fieldType))
                        throw new BenchmarkException("corpus: registry " + entry.Name + " field \"" + fieldName + "\" has unknown type \"" + typeName + "\".");
                    parsedFields.Add(new FieldDefinition(fieldName, fieldType));
                }
                return new TypeDefinition(id, name, parsedFields);
            }

            private static CorpusDocument ReadDocument(JsonElement element)
            {
                if (element.ValueKind != JsonValueKind.Object)
                    throw new BenchmarkException("corpus: a document is not an object.");
                string name = ReadString(Required(element, "name", "a document"), "a document name");
                string where = "document \"" + name + "\"";
                string hex = ReadString(Required(element, "hex", where), where + " hex");
                var document = new CorpusDocument(name, ParseHex(hex, where + " hex"));

                document.HmacKey = ReadOptionalHex(element, "hmacKey", where);

                if (element.TryGetProperty("sections", out var sections) && sections.ValueKind != JsonValueKind.Null)
                {
                    if (sections.ValueKind != JsonValueKind.Array)
                        throw new BenchmarkException("corpus: " + where + " \"sections\" is not an array.");
                    foreach (var section in sections.EnumerateArray())
                    {
                        if (section.ValueKind != JsonValueKind.Object)
                            throw new BenchmarkException("corpus: " + where + " has a non-object section.");
                        string sectionName = ReadString(Required(section, "name", where + " section"), where + " section name");
                        if (sectionName.Length == 0)
                            throw new BenchmarkException("corpus: " + where + " has an empty section name.");
                        uint version = ReadUInt32(Required(section, "version", where + " section \"" + sectionName + "\""), where + " section \"" + sectionName + "\" version");
                        foreach (var existing in document.Sections)
                        {
                            if (existing.Name == sectionName)
                                throw new BenchmarkException("corpus: " + where + " repeats section \"" + sectionName + "\".");
                        }
                        document.Sections.Add(new CorpusSection(sectionName, version));
                    }
                }
                return document;
            }

            private static uint ReadUInt32(JsonElement element, string where)
            {
                if (element.ValueKind != JsonValueKind.Number || !element.TryGetUInt32(out uint value))
                    throw new BenchmarkException("corpus: " + where + " is not a uint32.");
                return value;
            }

            private static int ReadId(string text, string where)
            {
                if (!int.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out int id) || id <= 0)
                    throw new BenchmarkException("corpus: " + where + " id \"" + text + "\" is not a positive integer.");
                return id;
            }

            private static JsonElement Required(JsonElement parent, string name, string where)
            {
                if (parent.ValueKind != JsonValueKind.Object || !parent.TryGetProperty(name, out var value))
                    throw new BenchmarkException("corpus: " + where + " is missing \"" + name + "\".");
                return value;
            }

            private static string ReadString(JsonElement element, string where)
            {
                if (element.ValueKind != JsonValueKind.String)
                    throw new BenchmarkException("corpus: " + where + " is not a string.");
                return element.GetString()!;
            }

            private static byte[]? ReadOptionalHex(JsonElement parent, string name, string where)
            {
                if (parent.ValueKind != JsonValueKind.Object || !parent.TryGetProperty(name, out var value) || value.ValueKind == JsonValueKind.Null)
                    return null;
                if (value.ValueKind != JsonValueKind.String)
                    throw new BenchmarkException("corpus: " + where + " \"" + name + "\" is not a string.");
                return ParseHex(value.GetString()!, where + " " + name);
            }

            private static byte[] ParseHex(string text, string where)
            {
                try
                {
                    return Convert.FromHexString(text);
                }
                catch (FormatException e)
                {
                    throw new BenchmarkException("corpus: " + where + " is not valid hex: " + e.Message);
                }
            }
        }

        private sealed class TypeDefinition
        {
            public TypeDefinition(int id, string name, List<FieldDefinition> fields)
            {
                Id = id;
                Name = name;
                Fields = fields;
            }

            public int Id { get; }
            public string Name { get; }
            public List<FieldDefinition> Fields { get; }
        }

        private sealed class FieldDefinition
        {
            public FieldDefinition(string name, BJFieldType type)
            {
                Name = name;
                Type = type;
            }

            public string Name { get; }
            public BJFieldType Type { get; }
        }

        private sealed class ExtensionDefinition
        {
            public ExtensionDefinition(int id, string name)
            {
                Id = id;
                Name = name;
            }

            public int Id { get; }
            public string Name { get; }
        }

        private sealed class CorpusSection
        {
            public CorpusSection(string name, uint version)
            {
                Name = name;
                Version = version;
            }

            public string Name { get; }
            public uint Version { get; }
        }

        private sealed class CorpusDocument
        {
            public CorpusDocument(string name, byte[] data)
            {
                Name = name;
                Data = data;
            }

            public string Name { get; }
            public byte[] Data { get; }
            public byte[]? HmacKey { get; set; }
            public List<CorpusSection> Sections { get; } = new List<CorpusSection>();
        }

        /// <summary>A user-facing harness failure (bad arguments, missing corpus, malformed document).</summary>
        private sealed class BenchmarkException : Exception
        {
            public BenchmarkException(string message) : base(message)
            {
            }
        }
    }
}
