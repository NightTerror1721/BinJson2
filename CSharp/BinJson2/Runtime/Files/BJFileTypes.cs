#nullable enable

using System;
using System.Collections.Generic;

namespace BinJson2
{
    /// <summary>How <see cref="BJFile.WriteAtomic(string, ReadOnlySpan{byte}, in BJBackupPolicy)"/> protects a file.</summary>
    public readonly struct BJBackupPolicy
    {
        public BJBackupPolicy(int generations = 2, bool verifyAfterWrite = true, bool flushToDisk = true)
        {
            if (generations < 0 || generations > 2)
                throw new ArgumentOutOfRangeException(nameof(generations), "0 to 2 backup generations.");
            // Stored inverted so that default(BJBackupPolicy) means the safe defaults.
            _generationsMissing = 2 - generations;
            _noVerify = !verifyAfterWrite;
            _noFlush = !flushToDisk;
        }

        private readonly int _generationsMissing;
        private readonly bool _noVerify;
        private readonly bool _noFlush;

        /// <summary>2 backups, verified, flushed to disk. The same as <c>default</c>.</summary>
        public static BJBackupPolicy Default => default;

        /// <summary>No backups, no verification, no flush: for caches and other files that can be rebuilt.</summary>
        public static BJBackupPolicy Fast => new BJBackupPolicy(0, false, false);

        /// <summary>Older versions kept: 0 (none), 1 (<c>.bak1</c>) or 2 (<c>.bak1</c> and <c>.bak2</c>).</summary>
        public int Generations => 2 - _generationsMissing;

        /// <summary>Read the temporary file back and compare it before it replaces the old one.</summary>
        public bool VerifyAfterWrite => !_noVerify;

        /// <summary>Force the temporary file through the operating system's cache before renaming it.</summary>
        public bool FlushToDisk => !_noFlush;
    }

    /// <summary>Which copy of a file a read came from.</summary>
    public enum BJFileSource
    {
        None = 0,
        Main,
        Backup1,
        Backup2,
        /// <summary>The temporary file of a write that was interrupted before it replaced the main file.</summary>
        Temp,
    }

    /// <summary>One attempt of <see cref="BJFile.ReadWithFallback"/>.</summary>
    public readonly struct BJFileAttempt
    {
        internal BJFileAttempt(BJFileSource source, string path, bool exists, BJErrorCode? error, string? message)
        {
            Source = source;
            Path = path;
            Exists = exists;
            Error = error;
            Message = message;
        }

        public BJFileSource Source { get; }
        public string Path { get; }
        public bool Exists { get; }
        /// <summary>Code of the data error; null when the copy was read, or did not exist, or failed with an I/O error (see <see cref="Message"/>).</summary>
        public BJErrorCode? Error { get; }
        /// <summary>Why it failed; null when it was read.</summary>
        public string? Message { get; }
        public bool Succeeded => Exists && Message is null;

        public override string ToString() =>
            Source + " " + Path + ": " + (!Exists ? "missing" : Succeeded ? "ok" : (Error.HasValue ? Error + ": " : "") + Message);
    }

    /// <summary>
    /// What <see cref="BJFile.ReadWithFallback"/> found: the first good copy (if any) and why the others failed, for
    /// quarantining damaged files and telling the player. Dispose it (it disposes the document).
    /// </summary>
    public sealed class BJFileReadResult : IDisposable
    {
        internal BJFileReadResult(BJDocument? document, BJFileSource source, BJFileAttempt[] attempts)
        {
            Document = document;
            Source = source;
            Attempts = attempts;
        }

        public BJDocument? Document { get; }
        public BJFileSource Source { get; }
        public IReadOnlyList<BJFileAttempt> Attempts { get; }

        public bool Found => Document != null;

        /// <summary>True when a copy other than the main file had to be used.</summary>
        public bool UsedFallback => Document != null && Source != BJFileSource.Main;

        /// <summary>True when no copy exists at all (a new player, not a damaged save).</summary>
        public bool NoneExists
        {
            get
            {
                foreach (var a in Attempts)
                {
                    if (a.Exists)
                        return false;
                }
                return true;
            }
        }

        public void Dispose() => Document?.Dispose();
    }
}
