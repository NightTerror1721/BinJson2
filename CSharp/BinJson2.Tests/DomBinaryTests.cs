#nullable enable

using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>DOM to bytes and back: the vectors give the same bytes, random trees come back equal.</summary>
    public sealed class DomBinaryTests
    {
        public static IEnumerable<string> ValueVectors() =>
            Vectors.Load("values.json")
                .Select(v => (string)TestJson.Get(v, "name")!);

        [TestCaseSource(nameof(ValueVectors))]
        public void VectorThroughTheDom(string name)
        {
            var vector = Vectors.Find("values.json", name);
            var bytes = BJHex.Decode((string)TestJson.Get(vector, "hex")!);
            var value = BJValue.Decode(bytes, default);
            bool intern = TestJson.Get(TestJson.Get(vector, "options"), "intern") is true;
            var again = value.Encode(intern ? new BJWriterOptions(internStrings: true) : null);
            CollectionAssert.AreEqual(bytes, again);

            // Writing the expected value directly with the writer gives the same tree.
            using var w = new BJWriter();
            Vectors.Write(w, TestJson.Get(vector, "value"), false);
            Assert.IsTrue(value.DeepEquals(BJValue.Decode(w.ToArray(), default)));
        }

        [Test]
        public void RandomTreesRoundTrip()
        {
            for (int seed = 0; seed < 300; seed++)
            {
                var value = new RandomDom(seed, finiteOnly: false).Next();
                foreach (bool intern in new[] { false, true })
                {
                    var bytes = value.Encode(new BJWriterOptions(internStrings: intern));
                    var back = BJValue.Decode(bytes, default);
                    Assert.IsTrue(value.DeepEquals(back), "seed " + seed);
                    Assert.AreEqual(value.GetHashCode(), back.GetHashCode());
                }
            }
        }

        [Test]
        public void ReadValueInsideAStream()
        {
            using var w = new BJWriter();
            w.BeginObject();
            w.Write("a", 1);
            w.WriteValue("tree", new BJObject { ["x"] = new BJArray { 1, "two", 3.5 } });
            w.Write("b", 2);
            w.EndObject();

            var r = new BJReader(w.ToArray());
            try
            {
                r.BeginObject(out _);
                r.ReadKey();
                r.ReadInt32();
                Assert.AreEqual("tree", r.ReadKey());
                var tree = r.ReadValue();
                Assert.AreEqual("two", tree.AsObject()["x"].AsArray()[1].AsString());
                Assert.AreEqual("b", r.ReadKey());
                Assert.AreEqual(2, r.ReadInt32());
                r.EndObject();
                r.Finish();
            }
            finally
            {
                r.Dispose();
            }
        }
    }
}
