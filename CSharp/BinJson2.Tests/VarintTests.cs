#nullable enable

using System;
using NUnit.Framework;

namespace BinJson2.Tests
{
    public sealed class VarintTests
    {
        [TestCase(0UL, "00")]
        [TestCase(127UL, "7f")]
        [TestCase(128UL, "8001")]
        [TestCase(300UL, "ac02")]
        [TestCase(ulong.MaxValue, "ffffffffffffffffff01")]
        public void EncodesShortestForm(ulong value, string hex)
        {
            Span<byte> buffer = stackalloc byte[10];
            int n = BJVarint.Write(buffer, value);
            Assert.AreEqual(hex, BJHex.Encode(buffer.Slice(0, n)));
            Assert.AreEqual(n, BJVarint.Size(value));
            int pos = 0;
            Assert.AreEqual(BJVarint.Ok, BJVarint.TryRead(buffer.Slice(0, n), ref pos, out ulong back));
            Assert.AreEqual(value, back);
            Assert.AreEqual(n, pos);
        }

        [Test]
        public void AcceptsNonMinimalForms()
        {
            int pos = 0;
            Assert.AreEqual(BJVarint.Ok, BJVarint.TryRead(BJHex.Decode("8080808000"), ref pos, out ulong v));
            Assert.AreEqual(0UL, v);
            Assert.AreEqual(5, pos);
        }

        [TestCase("80", BJVarint.Truncated)]
        [TestCase("", BJVarint.Truncated)]
        [TestCase("ffffffffffffffffff02", BJVarint.Overflow)]
        [TestCase("8080808080808080808000", BJVarint.Overflow)]
        public void RejectsBadForms(string hex, int expected)
        {
            int pos = 0;
            Assert.AreEqual(expected, BJVarint.TryRead(BJHex.Decode(hex), ref pos, out _));
            Assert.AreEqual(0, pos, "position is not moved on failure");
        }

        [Test]
        public void ZigZagMatchesTheSpec()
        {
            Assert.AreEqual(0UL, BJVarint.ZigZag(0));
            Assert.AreEqual(1UL, BJVarint.ZigZag(-1));
            Assert.AreEqual(2UL, BJVarint.ZigZag(1));
            Assert.AreEqual(3UL, BJVarint.ZigZag(-2));
            Assert.AreEqual(ulong.MaxValue, BJVarint.ZigZag(long.MinValue));
            var random = new Random(1234);
            Span<byte> buffer = stackalloc byte[10];
            for (int i = 0; i < 10000; i++)
            {
                long value = ((long)random.Next() << 33) ^ ((long)random.Next() << 2) ^ random.Next(4);
                if ((i & 1) == 1) value = -value;
                value >>= random.Next(64);
                Assert.AreEqual(value, BJVarint.UnZigZag(BJVarint.ZigZag(value)));
                int n = BJVarint.Write(buffer, BJVarint.ZigZag(value));
                int pos = 0;
                BJVarint.TryRead(buffer.Slice(0, n), ref pos, out ulong back);
                Assert.AreEqual(value, BJVarint.UnZigZag(back));
            }
        }
    }
}
