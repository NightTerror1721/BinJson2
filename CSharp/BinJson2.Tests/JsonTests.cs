#nullable enable

using System;
using NUnit.Framework;

namespace BinJson2.Tests
{
    public sealed class JsonTests
    {
        private static BJFormatException Fails(string json, BJReadLimits limits = default, BJJsonOptions? options = null) =>
            Assert.Throws<BJFormatException>(() => BJJson.Parse(json, limits, options))!;

        [Test]
        public void WritesCompactJson()
        {
            var obj = new BJObject
            {
                ["i"] = 3,
                ["f"] = 3f,
                ["h"] = 0.5f,
                ["d"] = 0.30000000000000004,
                ["s"] = "a\"b\\c\n\u0001",
                ["n"] = BJValue.Null,
                ["t"] = true,
                ["arr"] = new BJArray(),
                ["obj"] = new BJObject(),
                ["$k"] = 1,
            };
            Assert.AreEqual("{\"i\":3,\"f\":3.0,\"h\":0.5,\"d\":0.30000000000000004,\"s\":\"a\\\"b\\\\c\\n\\u0001\",\"n\":null,\"t\":true,\"arr\":[],\"obj\":{},\"$$k\":1}",
                BJJson.Serialize(obj));
        }

        [Test]
        public void ExtendedTypesAreTagged()
        {
            Assert.AreEqual("{\"$bin\":\"AQID\"}", BJJson.Serialize(BJValue.FromBinary(new byte[] { 1, 2, 3 })));
            Assert.AreEqual("{\"$guid\":\"00112233-4455-6677-8899-aabbccddeeff\"}", BJJson.Serialize(new Guid("00112233-4455-6677-8899-aabbccddeeff")));
            Assert.AreEqual("{\"$time\":\"2026-10-31T10:00:00.000Z\"}", BJJson.Serialize(BJValue.FromTimestamp(1793440800000)));
            Assert.AreEqual("{\"$time\":9223372036854775807}", BJJson.Serialize(BJValue.FromTimestamp(long.MaxValue)));
            Assert.AreEqual("{\"$f64\":0.1}", BJJson.Serialize(0.1), "0.1 alone would read back as a 32-bit float");
            Assert.AreEqual("0.1", BJJson.Serialize(0.1f));
            Assert.AreEqual("0.1", BJJson.Serialize(0.1, new BJJsonOptions(taggedExtendedTypes: false)));
            Assert.AreEqual("\"AQID\"", BJJson.Serialize(BJValue.FromBinary(new byte[] { 1, 2, 3 }), new BJJsonOptions(taggedExtendedTypes: false)));
        }

        [Test]
        public void NumbersKeepTheirTypes()
        {
            Assert.AreEqual(BJNumberKind.Int64, BJJson.Parse("42").NumberKind);
            Assert.AreEqual(BJNumberKind.UInt64, BJJson.Parse("18446744073709551615").NumberKind);
            Assert.AreEqual(BJNumberKind.Float64, BJJson.Parse("18446744073709551616").NumberKind, "too big for any integer");
            Assert.AreEqual(BJNumberKind.Float32, BJJson.Parse("3.0").NumberKind);
            Assert.AreEqual(BJNumberKind.Float32, BJJson.Parse("0.1").NumberKind);
            Assert.AreEqual(BJNumberKind.Float32, BJJson.Parse("-1e3").NumberKind);
            Assert.AreEqual(BJNumberKind.Float64, BJJson.Parse("0.30000000000000004").NumberKind);
            Assert.AreEqual(BJNumberKind.Float64, BJJson.Parse("1e300").NumberKind);
            Assert.AreEqual(BJNumberKind.Float64, BJJson.Parse("{\"$f64\":0.1}").NumberKind);
            Assert.AreEqual(0.1, BJJson.Parse("{\"$f64\":0.1}").AsDouble());
            Assert.AreEqual(-0.0f, BJJson.Parse("-0.0").AsSingle());
            Assert.AreEqual(BitConverter.SingleToInt32Bits(-0f), BitConverter.SingleToInt32Bits(BJJson.Parse("-0.0").AsSingle()));
        }

        [Test]
        public void ParsesHandWrittenJson()
        {
            var value = BJJson.Parse("\uFEFF// level\n{\n  \"name\": \"Nivel 1\", /* inline */\n  \"blocks\": [1, 2, 3,],\n  \"$$weird\": true,\n  \"esc\": \"\\u00f1\\ud83d\\ude00\\/\",\n}\n");
            var obj = value.AsObject();
            Assert.AreEqual("Nivel 1", obj["name"].AsString());
            Assert.AreEqual(3, obj["blocks"].AsArray().Count);
            Assert.IsTrue(obj["$weird"].AsBool());
            Assert.AreEqual("ñ😀/", obj["esc"].AsString());
        }

        [Test]
        public void StrictOptions()
        {
            var strict = new BJJsonOptions(allowComments: false, allowTrailingCommas: false);
            Assert.AreEqual(BJErrorCode.JsonSyntax, Fails("[1,]", default, strict).Code);
            Assert.AreEqual(BJErrorCode.JsonSyntax, Fails("// x\n1", default, strict).Code);
        }

        [Test]
        public void ErrorsHaveLineAndColumn()
        {
            var e = Fails("{\n  \"a\": 1,\n  \"b\": tru\n}");
            Assert.AreEqual(BJErrorCode.JsonSyntax, e.Code);
            Assert.AreEqual(3, e.Line);
            Assert.AreEqual(8, e.Column);

            e = Fails("{\"a\":1,\"a\":2}");
            Assert.AreEqual(BJErrorCode.DuplicateKey, e.Code);
            Assert.AreEqual(1, e.Line);
            Assert.AreEqual(8, e.Column);
        }

        [TestCase("")]
        [TestCase("[1 2]")]
        [TestCase("{\"a\" 1}")]
        [TestCase("01")]
        [TestCase("1.")]
        [TestCase("-")]
        [TestCase("1e")]
        [TestCase("\"abc")]
        [TestCase("\"a\tb\"")]
        [TestCase("\"\\x\"")]
        [TestCase("\"\\ud800\"")]
        [TestCase("nul")]
        [TestCase("[1] 2")]
        [TestCase("{\"$unknown\":1}")]
        [TestCase("{\"a\":1,\"$b\":2}")]
        [TestCase("{\"$bin\":\"***\"}")]
        [TestCase("{\"$guid\":\"nope\"}")]
        [TestCase("{\"$time\":\"yesterday\"}")]
        [TestCase("{\"$bin\":\"AA==\",\"x\":1}")]
        [TestCase("{\"$arr\":{\"t\":\"nope\",\"v\":[]}}")]
        [TestCase("1e999")]
        [TestCase("/* open")]
        public void RejectsBadJson(string json)
        {
            Assert.AreEqual(BJErrorCode.JsonSyntax, Fails(json).Code, json);
        }

        [Test]
        public void Limits()
        {
            Assert.AreEqual(BJLimitKind.Depth, Fails("[[[[1]]]]", BJReadLimits.Default.WithMaxDepth(3)).Limit);
            Assert.DoesNotThrow(() => BJJson.Parse("[[[1]]]", BJReadLimits.Default.WithMaxDepth(3)));
            Assert.AreEqual(BJLimitKind.ContainerCount, Fails("[1,2,3]", BJReadLimits.Default.WithMaxContainerCount(2)).Limit);
            Assert.AreEqual(BJLimitKind.StringBytes, Fails("\"ñññ\"", BJReadLimits.Default.WithMaxStringBytes(5)).Limit);
            Assert.AreEqual(BJLimitKind.Nodes, Fails("[1,2,3]", BJReadLimits.Default.WithMaxNodes(3)).Limit);
            Assert.AreEqual(BJLimitKind.DecodedBytes, Fails("[1,2,3]", BJReadLimits.Default.WithMaxDecodedBytes(3)).Limit);
            Assert.Throws<ArgumentOutOfRangeException>(() => BJReadLimits.Default.WithMaxDepth(BJReadLimits.MaxDepthCap + 1));
        }

        [Test]
        public void NonFiniteFloats()
        {
            Assert.Throws<InvalidOperationException>(() => BJJson.Serialize(double.NaN));
            Assert.AreEqual("[\"NaN\",\"Infinity\",\"-Infinity\"]",
                BJJson.Serialize(new BJArray { float.NaN, double.PositiveInfinity, float.NegativeInfinity }, new BJJsonOptions(nonFinite: BJNonFinite.AsString)));
            Assert.AreEqual("[null]", BJJson.Serialize(new BJArray { double.NaN }, new BJJsonOptions(nonFinite: BJNonFinite.AsNull)));
        }

        [Test]
        public void PrettyPrint()
        {
            var obj = new BJObject { ["a"] = new BJArray { 1, 2 }, ["b"] = new BJObject(), ["c"] = BJValue.FromBinary(new byte[] { 0 }) };
            Assert.AreEqual("{\n  \"a\": [\n    1,\n    2\n  ],\n  \"b\": {},\n  \"c\": {\"$bin\": \"AA==\"}\n}", BJJson.Serialize(obj, new BJJsonOptions(indent: 2)));
        }

        [Test]
        public void RandomTreesRoundTrip()
        {
            var pretty = new BJJsonOptions(indent: 1);
            for (int seed = 0; seed < 300; seed++)
            {
                var value = new RandomDom(seed, finiteOnly: true).Next();
                foreach (var options in new[] { BJJsonOptions.Default, pretty })
                {
                    string json = BJJson.Serialize(value, options);
                    var back = BJJson.Parse(json, BJReadLimits.Default, options);
                    if (!value.DeepEquals(back))
                        Assert.Fail("seed " + seed + "\n" + json + "\n" + BJJson.Serialize(back));
                }
            }
        }

        [Test]
        public void TryParse()
        {
            Assert.IsTrue(BJJson.TryParse("[1]", out var value, out var error));
            Assert.IsNull(error);
            Assert.AreEqual(1, value.AsArray().Count);
            Assert.IsFalse(BJJson.TryParse("[1", out _, out error));
            Assert.AreEqual(BJErrorCode.JsonSyntax, error!.Code);
        }
    }
}
