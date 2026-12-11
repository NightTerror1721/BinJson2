#nullable enable

using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>
    /// Diagnostics (<see cref="BJDump"/>) read with the normal reader: malformed data must report the
    /// reader's <see cref="BJFormatException"/> with its code, never a plain index exception.
    /// </summary>
    public sealed class DumpTests
    {
        private static void AssertTruncatedKey(byte[] data, string caseName)
        {
            var e = Assert.Throws<BJFormatException>(() => BJDump.Measure(data), caseName);
            Assert.AreEqual(BJErrorCode.Truncated, e!.Code, caseName);

            string dump = BJDump.Annotate(data);
            StringAssert.Contains("ERROR", dump, caseName);
            StringAssert.Contains("Truncated", dump, caseName);
        }

        [Test]
        public void MeasureReportsATruncatedKeyInsteadOfIndexOutOfRange()
        {
            // FixObject with count 3: key "x" defined, value 0, then no byte for the second key.
            // The count fits in the remaining bytes, so only the reader notices the cut.
            AssertTruncatedKey(new byte[] { 0xB2, 0x03, 0x78, 0x40 }, "count overruns the data");

            // Same cut taken out of a valid three-field object: {"a":0,"b":0,"c":0} stops before key "c".
            byte[] good;
            using (var w = new BJWriter())
            {
                w.BeginObject();
                w.Write("a", 0);
                w.Write("b", 0);
                w.Write("c", 0);
                w.EndObject();
                good = w.ToArray();
            }
            var cut = new byte[good.Length - 3];
            System.Array.Copy(good, cut, cut.Length);
            AssertTruncatedKey(cut, "truncated valid object");
        }
    }
}
