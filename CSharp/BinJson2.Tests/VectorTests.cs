#nullable enable

using System;
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>spec/vectors: the writer produces exactly the bytes, the reader exactly the values and errors.</summary>
    public sealed class VectorTests
    {
        // Sources give vector names, so every test case has a short unique name in the Test Runner.
        public static IEnumerable<string> ValueVectors() =>
            Vectors.Load("values.json").Select(v => (string)TestJson.Get(v, "name")!);

        public static IEnumerable<string> InvalidVectors() =>
            Vectors.Load("invalid.json")
                .Where(v => (string)TestJson.Get(v, "root")! == "value")
                .Select(v => (string)TestJson.Get(v, "name")!);

        private static object? Value(string name) => Vectors.Find("values.json", name);

        private static object? Invalid(string name) => Vectors.Find("invalid.json", name);

        private static BJWriterOptions OptionsOf(object? vector)
        {
            var options = TestJson.Get(vector, "options");
            return TestJson.Get(options, "intern") is true ? new BJWriterOptions(internStrings: true) : BJWriterOptions.Default;
        }

        [TestCaseSource(nameof(ValueVectors))]
        public void ReaderDecodesValue(string name)
        {
            var vector = Value(name);
            var bytes = BJHex.Decode((string)TestJson.Get(vector, "hex")!);
            var value = TestJson.Get(vector, "value");
            Assert.AreEqual(Vectors.Canonical(value), BJCanonical.Dump(bytes, BJReadLimits.Default), "without a registry");
            Assert.AreEqual(Vectors.Canonical(value), BJCanonical.Dump(bytes, BJReadLimits.Default, Vectors.Registry), "with the vector registry");
        }

        [TestCaseSource(nameof(ValueVectors))]
        public void DomAndJsonRoundTrip(string name)
        {
            var vector = Value(name);
            var bytes = BJHex.Decode((string)TestJson.Get(vector, "hex")!);
            foreach (var types in new[] { null, Vectors.Registry })
            {
                var tree = BJValue.Decode(bytes, BJReadLimits.Default, types);
                CollectionAssert.AreEqual(bytes, tree.Encode(OptionsOf(vector)), "DOM write, registry " + (types != null));
                var json = new BJJsonOptions(types: types);
                string text;
                try
                {
                    text = BJJson.Serialize(tree, json);
                }
                catch (InvalidOperationException)
                {
                    continue; // NaN or infinity
                }
                var back = BJJson.Parse(text, default, json);
                Assert.IsTrue(back.DeepEquals(tree), "JSON " + text);
                CollectionAssert.AreEqual(bytes, back.Encode(OptionsOf(vector)), "JSON then binary: " + text);
            }
        }

        [TestCaseSource(nameof(ValueVectors))]
        public void WriterProducesBytes(string name)
        {
            var vector = Value(name);
            var value = TestJson.Get(vector, "value");
            var hex = (string)TestJson.Get(vector, "hex")!;
            foreach (bool unknownCounts in new[] { false, true })
            {
                using var w = new BJWriter(OptionsOf(vector));
                Vectors.Write(w, value, unknownCounts);
                Assert.AreEqual(hex, BJHex.Encode(w.ToArray()), unknownCounts ? "with unknown counts" : "with known counts");
            }
        }

        [TestCaseSource(nameof(ValueVectors))]
        public void TranscodeIsIdentity(string name)
        {
            var vector = Value(name);
            var bytes = BJHex.Decode((string)TestJson.Get(vector, "hex")!);
            using var w = new BJWriter(OptionsOf(vector));
            var r = new BJReader(bytes);
            try
            {
                BJCanonical.Transcode(ref r, w, false);
                r.Finish();
            }
            finally
            {
                r.Dispose();
            }
            CollectionAssert.AreEqual(bytes, w.ToArray());
        }

        [TestCaseSource(nameof(InvalidVectors))]
        public void ReaderRejects(string name)
        {
            var vector = Invalid(name);
            var types = TestJson.Get(vector, "registry") is true ? Vectors.Registry : null;
            var bytes = BJHex.Decode((string)TestJson.Get(vector, "hex")!);
            var expected = (BJErrorCode)Enum.Parse(typeof(BJErrorCode), (string)TestJson.Get(vector, "error")!);
            var limit = TestJson.Get(vector, "limit") is string l ? (BJLimitKind)Enum.Parse(typeof(BJLimitKind), l) : BJLimitKind.None;
            var limits = Vectors.LimitsOf(vector);

            var e = Assert.Throws<BJFormatException>(() =>
            {
                var r = new BJReader(bytes, limits, types);
                try
                {
                    r.Skip();
                    r.Finish();
                }
                finally
                {
                    r.Dispose();
                }
            });
            Assert.AreEqual(expected, e!.Code, e.Message);
            Assert.AreEqual(limit, e.Limit, e.Message);
            Assert.GreaterOrEqual(e.Offset, 0);
            Assert.LessOrEqual(e.Offset, bytes.Length);

            if (types != null)
            {
                // A reader that does not know the type keeps it opaque.
                Assert.DoesNotThrow(() => BJCanonical.Dump(bytes, limits));
                Assert.Throws<BJFormatException>(() => BJValue.Decode(bytes, limits, types));
            }
        }

        [TestCaseSource(nameof(InvalidVectors))]
        public void TypedReadersRejectToo(string name)
        {
            var vector = Invalid(name);
            // The same errors come out of the typed path (Dump uses ReadString, BeginObject, ReadKey…), not only Skip().
            var types = TestJson.Get(vector, "registry") is true ? Vectors.Registry : null;
            var bytes = BJHex.Decode((string)TestJson.Get(vector, "hex")!);
            var expected = (BJErrorCode)Enum.Parse(typeof(BJErrorCode), (string)TestJson.Get(vector, "error")!);
            var e = Assert.Throws<BJFormatException>(() => BJCanonical.Dump(bytes, Vectors.LimitsOf(vector), types));
            Assert.AreEqual(expected, e!.Code, e.Message);
        }
    }
}
