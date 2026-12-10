#nullable enable

using System;
using System.Collections.Generic;

namespace BinJson2
{
    /// <summary>
    /// Index of the keys (or interned strings) already written in the current root, in order of appearance.
    /// One instance for keys and one for strings; both are cleared per root.
    /// </summary>
    internal sealed class BJTableWriter
    {
        private const int KeepUpTo = 4096;

        private Dictionary<string, int> _index = new Dictionary<string, int>(StringComparer.Ordinal);

        public int Count => _index.Count;

        public bool TryGet(string text, out int index) => _index.TryGetValue(text, out index);

        public int Add(string text)
        {
            int index = _index.Count;
            _index.Add(text, index);
            return index;
        }

        /// <summary>Empties the table. Drops the dictionary when it grew very large so a writer kept in a static does not hold it.</summary>
        public void Clear()
        {
            if (_index.Count > KeepUpTo)
                _index = new Dictionary<string, int>(StringComparer.Ordinal);
            else
                _index.Clear();
        }
    }
}
