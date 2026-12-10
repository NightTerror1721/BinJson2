#nullable enable

using System;
using System.Collections;
using System.Collections.Generic;

namespace BinJson2
{
    /// <summary>
    /// Object with insertion order and unique keys. Lookups are linear up to 8 fields and use a hash index from 9 on,
    /// built on the first lookup (reading a document builds none).
    /// The getter <c>this[key]</c> returns <see cref="BJValue.Null"/> for a missing key; the setter adds or replaces.
    /// After <see cref="Freeze"/> every change throws <see cref="InvalidOperationException"/>.
    /// </summary>
    public sealed class BJObject : IEnumerable<KeyValuePair<string, BJValue>>
    {
        private const int IndexFrom = 9;

        // Keys and values side by side in one array: one allocation per object instead of two (a DOM read of the
        // official levels builds hundreds of thousands of small objects).
        private struct Entry
        {
            public string Key;
            public BJValue Value;
        }

        private static readonly Entry[] s_empty = new Entry[0];

        private Entry[] _entries;
        private int _count;
        private Dictionary<string, int>? _index;
        // Change counter for the enumerators; the sign bit is the frozen flag (one field less per object).
        private int _version;

        public BJObject() : this(0)
        {
        }

        public BJObject(int capacity)
        {
            if (capacity < 0) throw new ArgumentOutOfRangeException(nameof(capacity));
            _entries = capacity == 0 ? s_empty : new Entry[capacity];
        }

        public int Count => _count;
        public bool IsFrozen => _version < 0;

        /// <summary>The value of <paramref name="key"/>, or Null when missing. Setting adds or replaces.</summary>
        public BJValue this[string key]
        {
            get
            {
                int i = IndexOf(key);
                return i >= 0 ? _entries[i].Value : default;
            }
            set => Set(key, value);
        }

        public string KeyAt(int index)
        {
            if ((uint)index >= (uint)_count) throw new ArgumentOutOfRangeException(nameof(index));
            return _entries[index].Key;
        }

        public BJValue ValueAt(int index)
        {
            if ((uint)index >= (uint)_count) throw new ArgumentOutOfRangeException(nameof(index));
            return _entries[index].Value;
        }

        /// <summary>Position of <paramref name="key"/>, or -1.</summary>
        public int IndexOf(string key)
        {
            if (key is null) throw new ArgumentNullException(nameof(key));
            var index = _index;
            if (index is null && _count >= IndexFrom)
                index = RebuildIndex();
            if (index != null)
                return index.TryGetValue(key, out int found) ? found : -1;
            var entries = _entries;
            for (int i = 0; i < _count; i++)
            {
                if (string.Equals(entries[i].Key, key, StringComparison.Ordinal))
                    return i;
            }
            return -1;
        }

        public bool ContainsKey(string key) => IndexOf(key) >= 0;

        public bool TryGetValue(string key, out BJValue value)
        {
            int i = IndexOf(key);
            value = i >= 0 ? _entries[i].Value : default;
            return i >= 0;
        }

        /// <summary>Adds a field; throws <see cref="ArgumentException"/> if the key exists.</summary>
        public void Add(string key, in BJValue value)
        {
            if (!TryAdd(key, value))
                throw new ArgumentException("Key \"" + key + "\" already exists.", nameof(key));
        }

        /// <summary>Adds a field; false (and no change) if the key exists.</summary>
        public bool TryAdd(string key, in BJValue value)
        {
            EnsureMutable();
            if (IndexOf(key) >= 0)
                return false;
            Append(key, value);
            return true;
        }

        /// <summary>Replaces the value of an existing key (keeping its position) or adds it at the end.</summary>
        public void Set(string key, in BJValue value)
        {
            EnsureMutable();
            int i = IndexOf(key);
            if (i >= 0)
            {
                _entries[i].Value = value;
                _version = (_version + 1) & int.MaxValue;
                return;
            }
            Append(key, value);
        }

        public bool Remove(string key)
        {
            EnsureMutable();
            int i = IndexOf(key);
            if (i < 0)
                return false;
            _count--;
            Array.Copy(_entries, i + 1, _entries, i, _count - i);
            _entries[_count] = default;
            _version = (_version + 1) & int.MaxValue;
            if (_index != null)
            {
                if (_count < IndexFrom)
                    _index = null;
                else
                    RebuildIndex();
            }
            return true;
        }

        public void Clear()
        {
            EnsureMutable();
            Array.Clear(_entries, 0, _count);
            _count = 0;
            _index = null;
            _version = (_version + 1) & int.MaxValue;
        }

        // ------------------------------------------------------------------ typed shortcuts

        public bool TryGetBool(string key, out bool value) { value = false; return TryGetValue(key, out var v) && v.TryGetBool(out value); }
        public bool TryGetInt32(string key, out int value) { value = 0; return TryGetValue(key, out var v) && v.TryGetInt32(out value); }
        public bool TryGetInt64(string key, out long value) { value = 0; return TryGetValue(key, out var v) && v.TryGetInt64(out value); }
        public bool TryGetSingle(string key, out float value) { value = 0; return TryGetValue(key, out var v) && v.TryGetSingle(out value); }
        public bool TryGetDouble(string key, out double value) { value = 0; return TryGetValue(key, out var v) && v.TryGetDouble(out value); }
        public bool TryGetString(string key, out string value) { value = string.Empty; return TryGetValue(key, out var v) && v.TryGetString(out value); }
        public bool TryGetObject(string key, out BJObject value) { value = null!; return TryGetValue(key, out var v) && v.TryGetObject(out value); }
        public bool TryGetArray(string key, out BJArray value) { value = null!; return TryGetValue(key, out var v) && v.TryGetArray(out value); }
        public bool TryGetTypedArray(string key, out BJTypedArray value) { value = null!; return TryGetValue(key, out var v) && v.TryGetTypedArray(out value); }

        /// <summary>A struct field as <typeparamref name="T"/> (see <see cref="BJValue.AsStruct{T}"/>); false if missing or not convertible.</summary>
        public bool TryGetStruct<T>(string key, BJTypeRegistry types, out T value) where T : unmanaged
        {
            value = default;
            return TryGetValue(key, out var v) && v.TryGetStruct(types, out value);
        }

        public bool GetBool(string key, bool defaultValue = false) => TryGetBool(key, out bool v) ? v : defaultValue;
        public int GetInt32(string key, int defaultValue = 0) => TryGetInt32(key, out int v) ? v : defaultValue;
        public long GetInt64(string key, long defaultValue = 0) => TryGetInt64(key, out long v) ? v : defaultValue;
        public float GetSingle(string key, float defaultValue = 0) => TryGetSingle(key, out float v) ? v : defaultValue;
        public double GetDouble(string key, double defaultValue = 0) => TryGetDouble(key, out double v) ? v : defaultValue;
        public string GetString(string key, string defaultValue = "") => TryGetString(key, out string v) ? v : defaultValue;

        // ------------------------------------------------------------------ tree operations

        public BJObject DeepClone() => DeepClone(0);

        internal BJObject DeepClone(int depth)
        {
            BJValueComparer.CheckDepth(depth);
            var copy = new BJObject(_count);
            for (int i = 0; i < _count; i++)
                copy.Append(_entries[i].Key, _entries[i].Value.DeepClone(depth));
            return copy;
        }

        /// <summary>Makes this object and everything inside it read-only. Cannot be undone; DeepClone gives a mutable copy.</summary>
        public void Freeze()
        {
            if (_version < 0)
                return;
            _version |= int.MinValue;
            for (int i = 0; i < _count; i++)
                _entries[i].Value.Freeze();
        }

        public bool DeepEquals(BJObject? other) => other != null && BJValueComparer.ObjectsEqual(this, other, 0);

        public override string ToString() => BJJson.Serialize(this);

        // ------------------------------------------------------------------ enumeration

        public Enumerator GetEnumerator() => new Enumerator(this);
        IEnumerator<KeyValuePair<string, BJValue>> IEnumerable<KeyValuePair<string, BJValue>>.GetEnumerator() => GetEnumerator();
        IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();

        /// <summary>Allocation-free enumerator; throws if the object changes during the enumeration.</summary>
        public struct Enumerator : IEnumerator<KeyValuePair<string, BJValue>>
        {
            private readonly BJObject _owner;
            private readonly int _version;
            private int _index;

            internal Enumerator(BJObject owner)
            {
                _owner = owner;
                _version = owner._version & int.MaxValue;
                _index = -1;
            }

            public KeyValuePair<string, BJValue> Current => new KeyValuePair<string, BJValue>(_owner._entries[_index].Key, _owner._entries[_index].Value);
            object IEnumerator.Current => Current;

            public bool MoveNext()
            {
                if (_version != (_owner._version & int.MaxValue))
                    throw new InvalidOperationException("The object was modified during the enumeration.");
                return ++_index < _owner._count;
            }

            public void Reset() => _index = -1;
            public void Dispose() { }
        }

        // ------------------------------------------------------------------ internals

        /// <summary>Appends without checking for duplicates (the caller knows the key is new).</summary>
        internal void Append(string key, in BJValue value)
        {
            if (key is null) throw new ArgumentNullException(nameof(key));
            if (_count == _entries.Length)
                Array.Resize(ref _entries, _count == 0 ? 4 : _count * 2);
            ref var entry = ref _entries[_count];
            entry.Key = key;
            entry.Value = value;
            _count++;
            _version = (_version + 1) & int.MaxValue;
            if (_index != null)
                _index[key] = _count - 1;
        }

        /// <summary>Appends while building from a reader (capacity is exact, the object is new and has no index).</summary>
        internal void AppendUnchecked(string key, in BJValue value)
        {
            ref var entry = ref _entries[_count++];
            entry.Key = key;
            entry.Value = value;
        }

        /// <summary>Builds the index into a new dictionary and publishes it whole, so concurrent lookups of a frozen
        /// object at worst build it twice.</summary>
        private Dictionary<string, int> RebuildIndex()
        {
            var index = new Dictionary<string, int>(_count, StringComparer.Ordinal);
            for (int i = 0; i < _count; i++)
                index[_entries[i].Key] = i;
            _index = index;
            return index;
        }

        private void EnsureMutable()
        {
            if (_version < 0)
                throw new InvalidOperationException("The object is frozen.");
        }
    }
}
