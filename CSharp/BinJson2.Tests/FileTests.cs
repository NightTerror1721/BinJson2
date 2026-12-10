#nullable enable

using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>BJFile: atomic writes, backups, reads with fallback, and interrupted writes at every step.</summary>
    public sealed class FileTests
    {
        private const string Path = "save/slot1.rqsav";
        private static readonly BJFourCC Kind = new BJFourCC("TSAV");

        [TearDown]
        public void RestoreFileSystem() => BJFile.FileSystem = null;

        private static MemoryFileSystem UseMemory()
        {
            var fs = new MemoryFileSystem();
            BJFile.FileSystem = fs;
            return fs;
        }

        private static byte[] Version(int n, BJIntegrityKey? key = null)
        {
            var obj = new BJObject { ["version"] = n, ["text"] = new string('v', 50 + n) };
            return BJContainer.Encode(obj, new BJEncodeOptions(Kind, (uint)n, BJCompression.None, key: key));
        }

        private static int VersionIn(BJDocument doc) => doc.ReadRoot().AsObject().GetInt32("version");

        // ------------------------------------------------------------------ normal use

        [Test]
        public void WritesRotateTwoBackups()
        {
            var fs = UseMemory();
            for (int n = 1; n <= 4; n++)
                BJFile.WriteAtomic(Path, Version(n));
            CollectionAssert.AreEquivalent(new[] { Path, BJFile.Backup1Path(Path), BJFile.Backup2Path(Path) }, fs.Paths);
            using (var doc = BJFile.Read(Path, default, null, Kind))
                Assert.AreEqual(4, VersionIn(doc));
            using (var doc = BJFile.Read(BJFile.Backup1Path(Path)))
                Assert.AreEqual(3, VersionIn(doc));
            using (var doc = BJFile.Read(BJFile.Backup2Path(Path)))
                Assert.AreEqual(2, VersionIn(doc));
            Assert.AreEqual(4, fs.Flushes);
        }

        [Test]
        public void GenerationsAndFastPolicy()
        {
            var fs = UseMemory();
            for (int n = 1; n <= 3; n++)
                BJFile.WriteAtomic(Path, Version(n), new BJBackupPolicy(1));
            CollectionAssert.AreEquivalent(new[] { Path, BJFile.Backup1Path(Path) }, fs.Paths);
            using (var doc = BJFile.Read(BJFile.Backup1Path(Path)))
                Assert.AreEqual(2, VersionIn(doc));

            fs = UseMemory();
            for (int n = 1; n <= 3; n++)
                BJFile.WriteAtomic(Path, Version(n), BJBackupPolicy.Fast);
            CollectionAssert.AreEquivalent(new[] { Path }, fs.Paths);
            Assert.AreEqual(0, fs.Flushes);

            Assert.AreEqual(2, BJBackupPolicy.Default.Generations);
            Assert.IsTrue(default(BJBackupPolicy).VerifyAfterWrite);
            Assert.IsTrue(default(BJBackupPolicy).FlushToDisk);
            Assert.Throws<ArgumentOutOfRangeException>(() => new BJBackupPolicy(3));
        }

        [Test]
        public void ReplaceFallbackWithTwoMoves()
        {
            var fs = UseMemory();
            fs.ReplaceUnsupported = true;
            for (int n = 1; n <= 3; n++)
                BJFile.WriteAtomic(Path, Version(n));
            using (var doc = BJFile.Read(Path))
                Assert.AreEqual(3, VersionIn(doc));
            using (var doc = BJFile.Read(BJFile.Backup1Path(Path)))
                Assert.AreEqual(2, VersionIn(doc));
            using (var doc = BJFile.Read(BJFile.Backup2Path(Path)))
                Assert.AreEqual(1, VersionIn(doc));
            Assert.IsFalse(fs.Exists(BJFile.TempPath(Path)));
        }

        [Test]
        public void VerificationCatchesBadWrites()
        {
            var fs = UseMemory();
            BJFile.WriteAtomic(Path, Version(1));
            fs.CorruptWrites = true;
            Assert.Throws<IOException>(() => BJFile.WriteAtomic(Path, Version(2)));
            fs.CorruptWrites = false;
            Assert.IsFalse(fs.Exists(BJFile.TempPath(Path)));
            using var doc = BJFile.Read(Path);
            Assert.AreEqual(1, VersionIn(doc), "the original is untouched");
        }

        [Test]
        public void FallbackReportsEveryAttempt()
        {
            var fs = UseMemory();
            for (int n = 1; n <= 3; n++)
                BJFile.WriteAtomic(Path, Version(n));

            var damaged = fs.Get(Path);
            damaged[damaged.Length - 1] ^= 1;
            fs.Set(Path, damaged);
            using (var result = BJFile.ReadWithFallback(Path, default, null, Kind))
            {
                Assert.IsTrue(result.Found);
                Assert.IsTrue(result.UsedFallback);
                Assert.AreEqual(BJFileSource.Backup1, result.Source);
                Assert.AreEqual(2, VersionIn(result.Document!));
                Assert.AreEqual(2, result.Attempts.Count);
                Assert.AreEqual(BJErrorCode.HashMismatch, result.Attempts[0].Error);
                Assert.IsFalse(result.Attempts[0].Succeeded);
                Assert.IsTrue(result.Attempts[1].Succeeded);
            }

            fs.Set(BJFile.Backup1Path(Path), new byte[] { 1, 2, 3, 4, 5 });
            using (var result = BJFile.ReadWithFallback(Path))
            {
                Assert.AreEqual(BJFileSource.Backup2, result.Source);
                Assert.AreEqual(1, VersionIn(result.Document!));
                Assert.AreEqual(BJErrorCode.BadMagic, result.Attempts[1].Error);
            }

            fs.Remove(BJFile.Backup2Path(Path));
            using (var result = BJFile.ReadWithFallback(Path))
            {
                Assert.IsFalse(result.Found);
                Assert.IsFalse(result.NoneExists);
                Assert.AreEqual(4, result.Attempts.Count);
                Assert.IsFalse(result.Attempts[2].Exists);
                Assert.IsFalse(result.Attempts[3].Exists);
            }

            UseMemory();
            using (var result = BJFile.ReadWithFallback(Path))
            {
                Assert.IsFalse(result.Found);
                Assert.IsTrue(result.NoneExists, "a new player, not a damaged save");
            }
        }

        [Test]
        public void KindAndKeyApplyToFallback()
        {
            using var key = BJIntegrityKey.Generate();
            var fs = UseMemory();
            BJFile.WriteAtomic(Path, Version(1, key));
            BJFile.WriteAtomic(Path, Version(2));        // unsigned: must not be accepted with the key
            using var result = BJFile.ReadWithFallback(Path, default, key, Kind);
            Assert.AreEqual(BJFileSource.Backup1, result.Source);
            Assert.AreEqual(BJErrorCode.HmacKeyRequired, result.Attempts[0].Error);
            Assert.AreEqual(1, VersionIn(result.Document!));
            Assert.AreEqual(BJErrorCode.KindMismatch,
                Assert.Throws<BJFormatException>(() => BJFile.Read(Path, default, null, new BJFourCC("OTHR")))!.Code);
        }

        // ------------------------------------------------------------------ interrupted writes

        [TestCase(false, 2)]
        [TestCase(true, 2)]
        [TestCase(false, 1)]
        [TestCase(false, 0)]
        public void EveryInterruptionLeavesAGoodCopy(bool replaceUnsupported, int generations)
        {
            var policy = new BJBackupPolicy(generations);
            for (int existing = 0; existing <= 3; existing++)
            {
                // Count the steps of an uninterrupted write from this state.
                var baseline = PrepareState(existing, replaceUnsupported, policy);
                int start = baseline.Steps;
                BJFile.WriteAtomic(Path, Version(existing + 1), policy);
                int steps = baseline.Steps - start;
                Assert.Greater(steps, 3);

                for (int crash = 1; crash <= steps; crash++)
                {
                    var fs = PrepareState(existing, replaceUnsupported, policy);
                    fs.CrashAtStep = fs.Steps + crash;
                    Assert.Throws<SimulatedCrash>(() => BJFile.WriteAtomic(Path, Version(existing + 1), policy), "step " + crash);
                    fs.CrashAtStep = 0;

                    string where = "state " + existing + ", crash at step " + crash + "/" + steps;
                    using (var result = BJFile.ReadWithFallback(Path, default, null, Kind))
                    {
                        if (existing == 0 && !result.Found)
                        {
                            // Nothing was there before; a write cut short may leave nothing readable, never something wrong.
                            Assert.IsTrue(result.Attempts.All(a => !a.Exists || a.Error.HasValue), where);
                        }
                        else
                        {
                            Assert.IsTrue(result.Found, where + ": " + string.Join("; ", result.Attempts));
                            int v = VersionIn(result.Document!);
                            Assert.That(v, Is.EqualTo(existing).Or.EqualTo(existing + 1), where);
                        }
                    }

                    // The next save after a restart works and is the one read.
                    BJFile.WriteAtomic(Path, Version(100), policy);
                    using (var doc = BJFile.Read(Path))
                        Assert.AreEqual(100, VersionIn(doc), where);
                    Assert.IsFalse(fs.Exists(BJFile.TempPath(Path)), where);
                }
            }
        }

        private static MemoryFileSystem PrepareState(int existing, bool replaceUnsupported, in BJBackupPolicy policy)
        {
            var fs = UseMemory();
            for (int n = 1; n <= existing; n++)
                BJFile.WriteAtomic(Path, Version(n), policy);
            fs.ReplaceUnsupported = replaceUnsupported;
            return fs;
        }

        // ------------------------------------------------------------------ other reads

        [Test]
        public void ReadAnyOpensBothFormats()
        {
            var fs = UseMemory();
            var tree = new RandomDom(21, finiteOnly: true).Next();
            fs.Set("a.bj2", BJContainer.Encode(tree, new BJEncodeOptions(Kind, 1, BJCompression.Deflate)));
            fs.Set("b.bjson", BJLegacyV1.Export(BJValue.FromString("legacy")));
            fs.Set("c.txt", System.Text.Encoding.ASCII.GetBytes("hello"));
            fs.Set("d.empty", Array.Empty<byte>());

            Assert.IsTrue(BJFile.ReadAny("a.bj2").DeepEquals(tree));
            Assert.AreEqual("legacy", BJFile.ReadAny("b.bjson").AsString());
            Assert.AreEqual(BJErrorCode.BadMagic, Assert.Throws<BJFormatException>(() => BJFile.ReadAny("c.txt"))!.Code);
            Assert.Throws<BJFormatException>(() => BJFile.ReadAny("d.empty"));

            Assert.AreEqual(BJFormatKind.Container, BJFile.Detect("a.bj2"));
            Assert.AreEqual(BJFormatKind.LegacyV1, BJFile.Detect("b.bjson"));
            Assert.AreEqual(BJFormatKind.Unknown, BJFile.Detect("c.txt"));
            Assert.AreEqual(BJFormatKind.Unknown, BJFile.Detect("d.empty"));
            Assert.Throws<FileNotFoundException>(() => BJFile.Detect("missing"));
        }

        [Test]
        public void HugeDeclaredLengthIsRejectedBeforeLoading()
        {
            var fs = UseMemory();
            var file = BJContainer.Encode(BJValue.FromString("x"), new BJEncodeOptions(Kind, 1, BJCompression.None));
            Array.Resize(ref file, file.Length + 1000);  // the file is longer than its header says
            fs.Set(Path, file);
            Assert.AreEqual(BJErrorCode.LengthMismatch, Assert.Throws<BJFormatException>(() => BJFile.Read(Path))!.Code);
            var small = BJReadLimits.Default.WithMaxDecodedBytes(10);
            fs.Set(Path, BJContainer.Encode(BJValue.FromString(new string('x', 100)), new BJEncodeOptions(Kind, 1, BJCompression.None)));
            var e = Assert.Throws<BJFormatException>(() => BJFile.Read(Path, small));
            Assert.AreEqual(BJLimitKind.DecodedBytes, e!.Limit);
        }

        // ------------------------------------------------------------------ the real disk

        [Test]
        public async Task RealDiskSyncAndAsync()
        {
            string dir = System.IO.Path.Combine(System.IO.Path.GetTempPath(), "bj2-files-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(dir);
            try
            {
                string path = System.IO.Path.Combine(dir, "save.bj2");
                for (int n = 1; n <= 3; n++)
                    BJFile.WriteAtomic(path, Version(n));
                using (var doc = BJFile.Read(path, default, null, Kind))
                    Assert.AreEqual(3, VersionIn(doc));

                await BJFile.WriteAtomicAsync(path, Version(4));
                using (var doc = await BJFile.ReadAsync(path, default, null, Kind))
                    Assert.AreEqual(4, VersionIn(doc));
                using (var doc = BJFile.Read(BJFile.Backup2Path(path)))
                    Assert.AreEqual(2, VersionIn(doc));
                Assert.IsFalse(File.Exists(BJFile.TempPath(path)));

                File.WriteAllBytes(path, new byte[] { 0x42, 0x4A, 0x32, 0x00, 1 });
                using (var result = await BJFile.ReadWithFallbackAsync(path, default, null, Kind))
                {
                    Assert.AreEqual(BJFileSource.Backup1, result.Source);
                    Assert.AreEqual(3, VersionIn(result.Document!));
                    Assert.AreEqual(BJErrorCode.Truncated, result.Attempts[0].Error);
                }
                Assert.AreEqual(BJFormatKind.Container, BJFile.Detect(path));
            }
            finally
            {
                Directory.Delete(dir, true);
            }
        }
    }
}
