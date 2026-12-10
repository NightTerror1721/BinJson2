#nullable enable

using System;
using NUnit.Framework;

namespace BinJson2.Tests
{
    public sealed class KeyMapTests
    {
        private static readonly BJKeyMap Fields = new BJKeyMap("x", "y", "script");

        private static byte[] Points(int count, bool extraField)
        {
            using var w = new BJWriter();
            w.BeginArray();
            for (int i = 0; i < count; i++)
            {
                w.BeginObject();
                if (extraField)
                    w.Write("unknown", true);
                w.Write("y", -i);
                w.Write("x", i);
                w.EndObject();
            }
            w.EndArray();
            return w.ToArray();
        }

        [Test]
        public void MapsDocumentKeysToFieldNumbers()
        {
            var data = Points(50, true);
            var r = new BJReader(data);
            try
            {
                r.BeginArray(out int count);
                for (int i = 0; i < count; i++)
                {
                    r.BeginObject(out int fields);
                    int x = int.MinValue, y = int.MinValue;
                    for (int f = 0; f < fields; f++)
                    {
                        switch (r.ReadKey(Fields))
                        {
                            case 0: x = r.ReadInt32(); break;
                            case 1: y = r.ReadInt32(); break;
                            case -1: r.Skip(); break;
                            default: Assert.Fail("unexpected field"); break;
                        }
                    }
                    r.EndObject();
                    Assert.AreEqual(i, x);
                    Assert.AreEqual(-i, y);
                }
                r.EndArray();
                r.Finish();
            }
            finally
            {
                r.Dispose();
            }
        }

        [Test]
        public void ManyMapsInOneDocument()
        {
            var maps = new BJKeyMap[12];
            for (int i = 0; i < maps.Length; i++)
                maps[i] = i % 2 == 0 ? new BJKeyMap("x", "y") : new BJKeyMap("y", "x");
            var data = Points(maps.Length * 2, false);
            var r = new BJReader(data);
            try
            {
                r.BeginArray(out int count);
                for (int i = 0; i < count; i++)
                {
                    var map = maps[i % maps.Length];
                    r.BeginObject(out _);
                    int first = r.ReadKey(map);
                    r.ReadInt32();
                    int second = r.ReadKey(map);
                    r.ReadInt32();
                    r.EndObject();
                    // "y" is written first.
                    Assert.AreEqual(i % maps.Length % 2 == 0 ? 1 : 0, first, "map " + i % maps.Length);
                    Assert.AreEqual(i % maps.Length % 2 == 0 ? 0 : 1, second);
                }
                r.EndArray();
            }
            finally
            {
                r.Dispose();
            }
        }

        [Test]
        public void CacheDoesNotLeakBetweenDocuments()
        {
            var map = new BJKeyMap("b", "a");
            byte[] Doc(string key)
            {
                using var w = new BJWriter();
                w.BeginObject();
                w.Write(key, 1);
                w.EndObject();
                return w.ToArray();
            }
            foreach (var (key, expected) in new[] { ("a", 1), ("b", 0), ("c", -1), ("a", 1) })
            {
                var r = new BJReader(Doc(key));
                try
                {
                    r.BeginObject(out _);
                    Assert.AreEqual(expected, r.ReadKey(map), key);
                }
                finally
                {
                    r.Dispose();
                }
            }
        }

        [Test]
        public void Construction()
        {
            Assert.Throws<ArgumentException>(() => new BJKeyMap("a", "a"));
            Assert.Throws<ArgumentException>(() => new BJKeyMap("a", null!));
            Assert.AreEqual(3, Fields.Count);
            Assert.AreEqual("script", Fields[2]);
            Assert.AreEqual(1, Fields.IndexOf("y"));
            Assert.AreEqual(-1, Fields.IndexOf("nope"));
        }
    }
}
