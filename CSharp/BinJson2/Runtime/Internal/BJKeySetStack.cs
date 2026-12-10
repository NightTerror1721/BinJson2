#nullable enable

using System;
using System.Collections.Generic;

namespace BinJson2
{
    /// <summary>
    /// Key indices already used by each open object, to reject duplicate keys. Linear search for small objects,
    /// a reused hash set from 16 fields on. Shared by the writer and the reader. Like the key tables, storage that
    /// grew past <see cref="KeepUpTo"/> is dropped instead of kept, so a cached reader context does not hold it.
    /// </summary>
    internal sealed class BJKeySetStack
    {
        private const int HashFrom = 16;
        private const int KeepUpTo = 4096;

        private int[] _keys = new int[64];
        private int _count;
        private int[] _start = new int[16];
        private HashSet<int>?[] _sets = new HashSet<int>?[16];
        private int _depth;

        public void Push()
        {
            if (_depth == _start.Length)
            {
                System.Array.Resize(ref _start, _depth * 2);
                System.Array.Resize(ref _sets, _depth * 2);
            }
            _start[_depth] = _count;
            ClearSet(_depth);
            _depth++;
        }

        public void Pop()
        {
            _depth--;
            _count = _start[_depth];
            ClearSet(_depth);
        }

        /// <summary>Adds a key to the innermost object; false if it was already there.</summary>
        public bool Add(int keyIndex)
        {
            int d = _depth - 1;
            int start = _start[d];
            int n = _count - start;
            if (n >= HashFrom)
            {
                var set = _sets[d] ??= new HashSet<int>();
                if (set.Count == 0)
                {
                    for (int i = start; i < _count; i++)
                        set.Add(_keys[i]);
                }
                if (!set.Add(keyIndex))
                    return false;
            }
            else
            {
                for (int i = start; i < _count; i++)
                {
                    if (_keys[i] == keyIndex)
                        return false;
                }
            }

            if (_count == _keys.Length)
                System.Array.Resize(ref _keys, _count * 2);
            _keys[_count++] = keyIndex;
            return true;
        }

        public void Reset()
        {
            for (int i = 0; i < _depth; i++)
                ClearSet(i);
            if (_keys.Length > KeepUpTo)
                _keys = new int[64];
            _count = 0;
            _depth = 0;
        }

        // HashSet.Clear keeps its capacity: a set that held a huge object is dropped instead.
        private void ClearSet(int depth)
        {
            var set = _sets[depth];
            if (set is null)
                return;
            if (set.Count > KeepUpTo)
                _sets[depth] = null;
            else
                set.Clear();
        }
    }
}
