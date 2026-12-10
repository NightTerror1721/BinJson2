#nullable enable

using NUnit.Framework;

namespace BinJson2.Tests
{
    public sealed class SelfTestTests
    {
        [Test]
        public void EmbeddedVectorsPass()
        {
            var report = BJSelfTest.Run();
            TestContext.WriteLine(report.Summary);
            Assert.IsTrue(report.Passed, report.Summary);
            Assert.Greater(report.Checks, 230);
        }

        [Test]
        public void EmbeddedVectorsMatchTheFiles()
        {
            // BJSelfTestVectors.cs is generated from spec/vectors; this fails if someone forgot to regenerate it.
            var fileCount = Vectors.Load("values.json").Count;
            Assert.AreEqual(fileCount, BJSelfTestVectors.Values().Length, "run tools/gen_selftest.py");
            Assert.AreEqual(Vectors.Load("containers.json").Count, BJSelfTestVectors.Containers().Length, "run tools/gen_selftest.py");
            int invalidContainers = 0;
            foreach (var v in Vectors.Load("invalid.json"))
            {
                if ((string)TestJson.Get(v, "root")! == "container")
                    invalidContainers++;
            }
            Assert.AreEqual(invalidContainers, BJSelfTestVectors.InvalidContainers().Length, "run tools/gen_selftest.py");
        }
    }
}
