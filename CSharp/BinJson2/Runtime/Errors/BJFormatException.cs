#nullable enable

using System;

namespace BinJson2
{
    /// <summary>
    /// The only exception BinJson2 throws for bad data. Errors in the calling code (writing a value without a key,
    /// closing an array that is not open…) are <see cref="InvalidOperationException"/> instead.
    /// After a <see cref="BJFormatException"/> the reader that threw it must not be used again.
    /// </summary>
    public sealed class BJFormatException : Exception
    {
        public BJFormatException(BJErrorCode code, string detail, long offset = -1, string path = "", BJLimitKind limit = BJLimitKind.None)
            : base(BuildMessage(code, detail, offset, path, limit))
        {
            Code = code;
            Detail = detail;
            Offset = offset;
            Path = path;
            Limit = limit;
        }

        /// <summary>What went wrong.</summary>
        public BJErrorCode Code { get; }

        /// <summary>For <see cref="BJErrorCode.LimitExceeded"/>, the limit; otherwise <see cref="BJLimitKind.None"/>.</summary>
        public BJLimitKind Limit { get; }

        /// <summary>Byte offset in the data being read, or -1 when it does not apply.</summary>
        public long Offset { get; }

        /// <summary>Path of the value being read, like <c>$.levels[3].x</c>; empty when it does not apply.</summary>
        public string Path { get; }

        /// <summary>Human-readable detail, in English, for logs.</summary>
        public string Detail { get; }

        /// <summary>Line of a JSON text error (1-based), 0 otherwise.</summary>
        public int Line { get; internal set; }

        /// <summary>Column of a JSON text error (1-based), 0 otherwise.</summary>
        public int Column { get; internal set; }

        private static string BuildMessage(BJErrorCode code, string detail, long offset, string path, BJLimitKind limit)
        {
            string where = offset >= 0 ? " at offset " + offset : string.Empty;
            string at = string.IsNullOrEmpty(path) ? string.Empty : " (" + path + ")";
            string what = limit != BJLimitKind.None ? code + "/" + limit : code.ToString();
            return what + where + at + ": " + detail;
        }
    }
}
