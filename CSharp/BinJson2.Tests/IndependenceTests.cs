#nullable enable

using System;
using System.Linq;
using System.Reflection;
using NUnit.Framework;

namespace BinJson2.Tests
{
    /// <summary>The library must not depend on anything but the base class library.</summary>
    public sealed class IndependenceTests
    {
        private static readonly string[] AllowedPrefixes = { "netstandard", "mscorlib", "System" };

        [Test]
        public void OnlyReferencesTheBaseClassLibrary()
        {
            var assembly = typeof(BJVersion).Assembly;
            var offenders = assembly.GetReferencedAssemblies()
                .Select(a => a.Name ?? string.Empty)
                .Where(name => !AllowedPrefixes.Any(p => name == p || name.StartsWith(p + ".", StringComparison.Ordinal)))
                .ToArray();

            Assert.IsEmpty(offenders, "BinJson2 references: " + string.Join(", ", offenders));
        }

        [Test]
        public void HasItsOwnAssembly()
        {
            Assert.AreEqual("BinJson2", typeof(BJVersion).Assembly.GetName().Name);
        }

        [Test]
        public void PublicTypesDoNotMentionUnity()
        {
            var names = typeof(BJVersion).Assembly.GetExportedTypes().Select(t => t.FullName ?? t.Name);
            foreach (var name in names)
                StringAssert.DoesNotContain("Unity", name);
        }

        [Test]
        public void RunsOnThisPlatform()
        {
            Assert.DoesNotThrow(BJVersion.EnsurePlatform);
            Assert.AreEqual(1, BJVersion.Container);
        }
    }
}
