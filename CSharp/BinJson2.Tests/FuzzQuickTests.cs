#nullable enable

using System;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>
    /// Mutated documents either read or fail with BJFormatException: never another exception, a hang or a huge
    /// allocation. The long fuzz run is a separate explicit test from F4 on.
    /// </summary>
    public sealed class FuzzQuickTests
    {
        private static byte[] Sample(bool intern)
        {
            using var w = new BJWriter(new BJWriterOptions(internStrings: intern));
            w.BeginObject();
            w.Write("name", "Nivel 156");
            w.Write("theme", "stone");
            w.BeginArray("blocks");
            for (int i = 0; i < 20; i++)
            {
                w.BeginObject();
                w.Write("x", i);
                w.Write("y", -i * 300);
                w.Write("tex", i % 3 == 0 ? "stone" : "grass");
                w.Write("scale", i * 0.5f);
                w.EndObject();
            }
            w.EndArray();
            w.WriteBinary("blob", new byte[] { 1, 2, 3, 4, 5 });
            w.Write("id", new Guid("00112233-4455-6677-8899-aabbccddeeff"));
            w.Write("when", 1793440800000L);
            w.Write("big", ulong.MaxValue);
            w.Write("pi", Math.PI);
            w.EndObject();
            return w.ToArray();
        }

        private static void ReadAll(byte[] data, bool typed)
        {
            if (typed)
            {
                BJCanonical.Dump(data, BJReadLimits.Save);
                return;
            }
            var r = new BJReader(data, BJReadLimits.Save);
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

        [Test]
        public void MutationsOnlyFailWithFormatErrors([Values(false, true)] bool intern)
        {
            var original = Sample(intern);
            ReadAll(original, false);
            var random = new Random(intern ? 77 : 42);
            int accepted = 0, rejected = 0;
            for (int i = 0; i < 2000; i++)
            {
                var data = (byte[])original.Clone();
                int mutations = 1 + random.Next(4);
                for (int m = 0; m < mutations; m++)
                {
                    switch (random.Next(4))
                    {
                        case 0:
                            data[random.Next(data.Length)] = (byte)random.Next(256);
                            break;
                        case 1:
                            data[random.Next(data.Length)] ^= (byte)(1 << random.Next(8));
                            break;
                        case 2:
                            Array.Resize(ref data, random.Next(data.Length));
                            break;
                        default:
                        {
                            int at = random.Next(data.Length);
                            var bigger = new byte[data.Length + 1];
                            Array.Copy(data, bigger, at);
                            bigger[at] = (byte)random.Next(256);
                            Array.Copy(data, at, bigger, at + 1, data.Length - at);
                            data = bigger;
                            break;
                        }
                    }
                    if (data.Length == 0)
                        break;
                }

                try
                {
                    ReadAll(data, (i & 1) == 1);
                    accepted++;
                }
                catch (BJFormatException e)
                {
                    rejected++;
                    Assert.GreaterOrEqual(e.Offset, 0, e.Message);
                    Assert.LessOrEqual(e.Offset, data.Length, e.Message);
                }
                catch (Exception e)
                {
                    Assert.Fail("Mutation " + i + " (" + BJHex.Encode(data) + ") threw " + e.GetType().Name + ": " + e.Message);
                }
            }
            Assert.Greater(rejected, 0);
            TestContext.WriteLine("accepted " + accepted + ", rejected " + rejected);
        }
    }
}
