#nullable enable

using System;
using System.Buffers;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>Every buffer the writer rents goes back to its pool: on growth, on Dispose, never twice.</summary>
    public sealed class PoolBalanceTests
    {
        private sealed class CountingPool : ArrayPool<byte>
        {
            public int Rented;
            public int Returned;

            public override byte[] Rent(int minimumLength)
            {
                Rented++;
                return new byte[minimumLength];
            }

            public override void Return(byte[] array, bool clearArray = false) => Returned++;
        }

        [Test]
        public void GrowthAndDisposeAreBalanced()
        {
            var pool = new CountingPool();
            var w = new BJWriter(new BJWriterOptions(initialCapacity: 16, pool: pool));
            w.BeginArray();
            for (int i = 0; i < 10000; i++)
                w.Write("value number " + i);
            w.EndArray();
            Assert.Greater(pool.Rented, 5, "the buffer grew several times");
            Assert.AreEqual(pool.Rented - 1, pool.Returned, "only the live buffer is out");
            w.Dispose();
            w.Dispose();
            Assert.AreEqual(pool.Rented, pool.Returned);
        }

        [Test]
        public void ResetKeepsTheBuffer()
        {
            var pool = new CountingPool();
            using var w = new BJWriter(new BJWriterOptions(initialCapacity: 1024, pool: pool));
            for (int round = 0; round < 50; round++)
            {
                w.Reset();
                w.BeginObject();
                w.Write("round", round);
                w.EndObject();
            }
            Assert.AreEqual(1, pool.Rented);
            Assert.AreEqual(0, pool.Returned);
        }

        [Test]
        public void ExceptionsDoNotLeak()
        {
            var pool = new CountingPool();
            using (var w = new BJWriter(new BJWriterOptions(pool: pool)))
            {
                w.BeginArray(1);
                w.Write(1);
                Assert.Throws<InvalidOperationException>(() => w.Write(2));
            }
            Assert.AreEqual(pool.Rented, pool.Returned);
        }

        [Test]
        public void ReaderContextIsReused()
        {
            var data = new byte[] { 0xB1, 0x03, 0x61, 0x40 };
            // Warm up, then many reads must not keep any key from previous documents.
            for (int i = 0; i < 100; i++)
            {
                var r = new BJReader(data);
                try
                {
                    r.BeginObject(out _);
                    Assert.AreEqual("a", r.ReadKey());
                    r.ReadInt32();
                    r.EndObject();
                    r.Finish();
                }
                finally
                {
                    r.Dispose();
                }
            }
            // Nested readers on one thread get separate contexts.
            var outer = new BJReader(data);
            var inner = new BJReader(data);
            try
            {
                outer.BeginObject(out _);
                inner.BeginObject(out _);
                Assert.AreEqual("a", outer.ReadKey());
                Assert.AreEqual("a", inner.ReadKey());
            }
            finally
            {
                inner.Dispose();
                outer.Dispose();
            }
        }
    }
}
