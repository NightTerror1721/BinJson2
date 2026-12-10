#nullable enable

using System;
using System.Collections.Generic;
using System.Text;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>Random trees written with every option combination read back to the same canonical text.</summary>
    public sealed class RoundTripTests
    {
        private sealed class Gen
        {
            private readonly Random _random;
            private readonly string[] _keys = { "x", "y", "z", "id", "name", "script", "", "position", "ñandú", "日本", "k with space", "$ref" };
            private readonly string[] _texts = { "", "a", "stone", "stone", "grass block", "😀 emoji", new string('w', 40), new string('q', 70), "ñ" };

            private int _budget = 4000;   // values per tree, so that nesting cannot explode

            public Gen(int seed) => _random = new Random(seed);

            /// <summary>Writes a random value and returns its canonical text.</summary>
            public string Value(BJWriter w, int depth, bool unknownCounts)
            {
                _budget--;
                int kind = _random.Next(depth > 5 || _budget <= 0 ? 9 : 11);
                switch (kind)
                {
                    case 0:
                        w.WriteNull();
                        return "null";
                    case 1:
                    {
                        bool b = _random.Next(2) == 1;
                        w.Write(b);
                        return b ? "true" : "false";
                    }
                    case 2:
                    {
                        long v = _random.Next(5) switch
                        {
                            0 => _random.Next(-40, 70),
                            1 => _random.Next(),
                            2 => -((long)_random.Next() << 31) - _random.Next(),
                            3 => long.MinValue + _random.Next(3),
                            _ => long.MaxValue - _random.Next(3),
                        };
                        w.Write(v);
                        return "i:" + v;
                    }
                    case 3:
                    {
                        ulong v = ulong.MaxValue - (ulong)_random.Next(1000);
                        w.Write(v);
                        return "i:" + v;
                    }
                    case 4:
                    {
                        float f = _random.Next(3) switch
                        {
                            0 => _random.Next(-1000, 1000),
                            1 => (float)(_random.NextDouble() * 1e6 - 5e5),
                            _ => BitConverter.Int32BitsToSingle(_random.Next() | (_random.Next(2) << 31)),
                        };
                        w.Write(f);
                        return "f:" + BJHex.Encode(BitConverter.GetBytes(f));
                    }
                    case 5:
                    {
                        double d = _random.NextDouble() * Math.Pow(10, _random.Next(-5, 10));
                        w.Write(d);
                        return "d:" + BJHex.Encode(BitConverter.GetBytes(d));
                    }
                    case 6:
                    {
                        string s = _texts[_random.Next(_texts.Length)];
                        w.Write(s);
                        return "s:" + BJHex.Encode(Encoding.UTF8.GetBytes(s));
                    }
                    case 7:
                    {
                        var bytes = new byte[_random.Next(0, 300)];
                        _random.NextBytes(bytes);
                        w.WriteBinary(bytes);
                        return "b:" + BJHex.Encode(bytes);
                    }
                    case 8:
                    {
                        if (_random.Next(2) == 0)
                        {
                            var bytes = new byte[16];
                            _random.NextBytes(bytes);
                            var g = new Guid(bytes);
                            w.Write(g);
                            return "g:" + g.ToString("D");
                        }
                        long ms = (long)(_random.NextDouble() * 4e12) - 1_000_000_000_000L;
                        w.WriteTimestamp(ms);
                        return "t:" + ms;
                    }
                    case 9:
                    {
                        int n = _random.Next(3) == 0 ? _random.Next(16, 200) : _random.Next(0, 16);
                        n = Math.Max(0, Math.Min(n, _budget));
                        w.BeginArray(unknownCounts ? -1 : n);
                        var sb = new StringBuilder("[");
                        for (int i = 0; i < n; i++)
                        {
                            if (i > 0) sb.Append(',');
                            sb.Append(Value(w, depth + 1, unknownCounts));
                        }
                        w.EndArray();
                        return sb.Append(']').ToString();
                    }
                    default:
                    {
                        var used = new HashSet<string>();
                        var fields = new List<string>();
                        int n = _random.Next(0, 18);
                        for (int i = 0; i < n; i++)
                        {
                            string key = _random.Next(4) == 0 ? "f" + _random.Next(100) : _keys[_random.Next(_keys.Length)];
                            if (used.Add(key))
                                fields.Add(key);
                        }
                        w.BeginObject(unknownCounts ? -1 : fields.Count);
                        var sb = new StringBuilder("{");
                        for (int i = 0; i < fields.Count; i++)
                        {
                            if (i > 0) sb.Append(',');
                            w.Key(fields[i]);
                            sb.Append(BJHex.Encode(Encoding.UTF8.GetBytes(fields[i]))).Append('=').Append(Value(w, depth + 1, unknownCounts));
                        }
                        w.EndObject();
                        return sb.Append('}').ToString();
                    }
                }
            }
        }

        [Test]
        public void RandomTrees([Values(false, true)] bool intern, [Values(false, true)] bool unknownCounts)
        {
            var options = new BJWriterOptions(internStrings: intern);
            using var w = new BJWriter(options);
            for (int seed = 0; seed < 150; seed++)
            {
                w.Reset();
                string expected = new Gen(seed).Value(w, 0, unknownCounts);
                var bytes = w.ToArray();
                Assert.AreEqual(expected, BJCanonical.Dump(bytes, BJReadLimits.Default), "seed " + seed);

                // Known and unknown counts give identical bytes.
                using var other = new BJWriter(options);
                new Gen(seed).Value(other, 0, !unknownCounts);
                CollectionAssert.AreEqual(bytes, other.ToArray(), "seed " + seed);

                // Skip() walks the same data without errors.
                var r = new BJReader(bytes);
                try
                {
                    r.Skip();
                    r.Finish();
                }
                finally
                {
                    r.Dispose();
                }
            }
        }

        [Test]
        public void InterningMakesRepeatsSmaller()
        {
            byte[] Build(bool intern)
            {
                using var w = new BJWriter(new BJWriterOptions(internStrings: intern));
                w.BeginArray();
                for (int i = 0; i < 100; i++) w.Write("grass block");
                w.EndArray();
                return w.ToArray();
            }
            var plain = Build(false);
            var interned = Build(true);
            Assert.Less(interned.Length, plain.Length / 4);
            Assert.AreEqual(BJCanonical.Dump(plain, default), BJCanonical.Dump(interned, default));
        }
    }
}
