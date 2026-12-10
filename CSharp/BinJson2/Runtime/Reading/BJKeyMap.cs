#nullable enable

using System;
using System.Collections.Generic;

namespace BinJson2
{
    /// <summary>
    /// The fields a reader knows, numbered from 0 in the order given. <see cref="BJReader.ReadKey(BJKeyMap)"/> returns
    /// that number (or -1). Create it once and keep it in a <c>static readonly</c> field: the reader caches, per
    /// document, which key of the document is which field, so only the first occurrence of a key looks it up.
    /// </summary>
    public sealed class BJKeyMap
    {
        private readonly string[] _names;
        private readonly Dictionary<string, int> _lookup;

        public BJKeyMap(params string[] names)
        {
            if (names is null) throw new ArgumentNullException(nameof(names));
            _names = (string[])names.Clone();
            _lookup = new Dictionary<string, int>(_names.Length, StringComparer.Ordinal);
            for (int i = 0; i < _names.Length; i++)
            {
                var name = _names[i] ?? throw new ArgumentException("Field names cannot be null.", nameof(names));
                if (_lookup.ContainsKey(name))
                    throw new ArgumentException("Field \"" + name + "\" appears twice.", nameof(names));
                _lookup.Add(name, i);
            }
        }

        public int Count => _names.Length;

        public string this[int index] => _names[index];

        /// <summary>Number of the field, or -1.</summary>
        public int IndexOf(string name) => name != null && _lookup.TryGetValue(name, out int index) ? index : -1;
    }
}
