#nullable enable

using System;
using System.Collections.Generic;
using NUnit.Framework;

namespace BinJson2.Tests
{
    public sealed class DomTests
    {
        private static BJErrorCode CodeOf(TestDelegate action) => Assert.Throws<BJFormatException>(action)!.Code;

        [Test]
        public void ScalarsAndAccessors()
        {
            Assert.IsTrue(default(BJValue).IsNull);
            Assert.AreEqual(BJType.Null, BJValue.FromString(null).Type);
            BJValue i = 300;
            Assert.AreEqual(300, i.AsInt32());
            Assert.AreEqual(300L, i.AsInt64());
            Assert.AreEqual(300.0, i.AsDouble());
            Assert.AreEqual(BJErrorCode.NumberOutOfRange, CodeOf(() => i.AsByte()));
            Assert.AreEqual(BJErrorCode.TypeMismatch, CodeOf(() => i.AsString()));
            Assert.AreEqual(300, i.GetInt32OrDefault(44));

            BJValue big = ulong.MaxValue;
            Assert.AreEqual(BJNumberKind.UInt64, big.NumberKind);
            Assert.AreEqual(ulong.MaxValue, big.AsUInt64());
            Assert.AreEqual(BJErrorCode.NumberOutOfRange, CodeOf(() => big.AsInt64()));
            Assert.IsFalse(big.TryGetInt64(out _));
            Assert.AreEqual(BJNumberKind.Int64, ((BJValue)5UL).NumberKind, "small ulongs are Int64");

            BJValue neg = -1;
            Assert.AreEqual(BJErrorCode.NumberOutOfRange, CodeOf(() => neg.AsUInt64()));

            BJValue f = 2.5f;
            Assert.AreEqual(BJNumberKind.Float32, f.NumberKind);
            Assert.AreEqual(2.5, f.AsDouble());
            Assert.AreEqual(BJErrorCode.TypeMismatch, CodeOf(() => f.AsInt32()), "floats are not integers");
            Assert.AreEqual(7, f.GetInt32OrDefault(7));

            var when = new DateTime(2026, 10, 31, 10, 0, 0, 123, DateTimeKind.Utc);
            BJValue t = when;
            Assert.AreEqual(BJType.Timestamp, t.Type);
            Assert.AreEqual(when, t.AsDateTime());
            Assert.AreEqual(BJErrorCode.NumberOutOfRange, CodeOf(() => BJValue.FromTimestamp(long.MaxValue).AsDateTime()));

            var g = Guid.NewGuid();
            Assert.AreEqual(g, ((BJValue)g).AsGuid());

            var bytes = new byte[] { 1, 2, 3 };
            var bin = BJValue.FromBinary(bytes);
            bytes[0] = 9;
            Assert.AreEqual(1, bin.AsBinary().Span[0], "binary is copied in");
        }

        [Test]
        public void EqualityRules()
        {
            Assert.AreNotEqual((BJValue)3, (BJValue)3.0, "integer vs float");
            Assert.AreNotEqual((BJValue)1.5f, (BJValue)1.5, "float32 vs float64");
            Assert.AreEqual((BJValue)float.NaN, (BJValue)float.NaN, "same NaN bits");
            Assert.AreNotEqual((BJValue)0.0, (BJValue)(-0.0));
            Assert.AreEqual((BJValue)"a", (BJValue)new string('a', 1));

            var a = new BJObject { ["x"] = 1, ["y"] = 2 };
            var b = new BJObject { ["y"] = 2, ["x"] = 1 };
            Assert.IsTrue(((BJValue)a).DeepEquals(b), "field order is ignored");
            Assert.AreEqual(((BJValue)a).GetHashCode(), ((BJValue)b).GetHashCode());

            var arr1 = new BJArray { 1, 2 };
            var arr2 = new BJArray { 2, 1 };
            Assert.IsFalse(((BJValue)arr1).DeepEquals(arr2), "element order matters");

            var set = new HashSet<BJValue>(BJValueComparer.Default) { a, b, arr1 };
            Assert.AreEqual(2, set.Count);
        }

        [Test]
        public void ObjectKeepsOrderAndIndexes()
        {
            var obj = new BJObject();
            for (int i = 0; i < 20; i++)
                obj.Add("k" + i, i);
            Assert.AreEqual(20, obj.Count);
            Assert.AreEqual(13, obj["k13"].AsInt32());
            Assert.IsTrue(obj["missing"].IsNull);
            Assert.Throws<ArgumentException>(() => obj.Add("k3", 0));
            Assert.IsFalse(obj.TryAdd("k3", 0));

            obj["k3"] = "replaced";
            Assert.AreEqual("k3", obj.KeyAt(3), "replacing keeps the position");
            Assert.IsTrue(obj.Remove("k0"));
            Assert.AreEqual("k1", obj.KeyAt(0));
            Assert.AreEqual(19, obj["k19"].AsInt32(), "index rebuilt after Remove");
            for (int i = 1; i < 15; i++)
                obj.Remove("k" + i);
            Assert.AreEqual(5, obj.Count);
            Assert.AreEqual(17, obj["k17"].AsInt32(), "back to linear search");
            Assert.AreEqual(17, obj.GetInt32("k17"));
            Assert.AreEqual(-1, obj.GetInt32("nope", -1));
            Assert.AreEqual("x", obj.GetString("nope", "x"));

            var keys = new List<string>();
            foreach (var pair in obj)
                keys.Add(pair.Key);
            CollectionAssert.AreEqual(new[] { "k15", "k16", "k17", "k18", "k19" }, keys);

            Assert.Throws<InvalidOperationException>(() =>
            {
                foreach (var pair in obj)
                    obj["new"] = 1;
            });
        }

        [Test]
        public void FreezeAndClone()
        {
            var inner = new BJArray { 1, 2 };
            var root = new BJObject { ["list"] = inner, ["name"] = "a" };
            BJValue value = root;
            var copy = value.DeepClone();
            value.Freeze();
            Assert.IsTrue(root.IsFrozen);
            Assert.IsTrue(inner.IsFrozen, "freeze is deep");
            Assert.Throws<InvalidOperationException>(() => root["x"] = 1);
            Assert.Throws<InvalidOperationException>(() => inner.Add(3));
            Assert.Throws<InvalidOperationException>(() => root.Remove("name"));
            Assert.Throws<InvalidOperationException>(() => inner[0] = 5);

            Assert.IsTrue(copy.DeepEquals(value));
            var copyRoot = copy.AsObject();
            Assert.IsFalse(copyRoot.IsFrozen);
            copyRoot["list"].AsArray().Add(3);
            Assert.AreEqual(2, inner.Count, "the clone shares nothing mutable");
        }

        [Test]
        public void CyclesAreRejectedNotOverflowed()
        {
            var array = new BJArray();
            array.Add(array);
            Assert.Throws<InvalidOperationException>(() => ((BJValue)array).DeepClone());
            Assert.Throws<InvalidOperationException>(() => ((BJValue)array).Encode());
            Assert.Throws<InvalidOperationException>(() => ((BJValue)array).ToString());
            ((BJValue)array).Freeze();
            Assert.IsTrue(array.IsFrozen);
        }

        [Test]
        public void ArrayOperations()
        {
            var a = new BJArray { 1, 2, 3 };
            a.Insert(0, 0);
            a.RemoveAt(3);
            CollectionAssert.AreEqual(new BJValue[] { 0, 1, 2 }, a);
            Assert.Throws<ArgumentOutOfRangeException>(() => _ = a[3]);
            a.Clear();
            Assert.AreEqual(0, a.Count);
        }
    }
}
