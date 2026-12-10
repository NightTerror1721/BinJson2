#nullable enable

using System;
using System.Collections;
using System.Collections.Generic;

namespace BinJson2
{
    /// <summary>List of values. After <see cref="Freeze"/> every change throws <see cref="InvalidOperationException"/>.</summary>
    public sealed class BJArray : IEnumerable<BJValue>
    {
        private BJValue[] _items;
        private int _count;
        private int _version;
        private bool _frozen;

        public BJArray() : this(0)
        {
        }

        public BJArray(int capacity)
        {
            if (capacity < 0) throw new ArgumentOutOfRangeException(nameof(capacity));
            _items = capacity == 0 ? Array.Empty<BJValue>() : new BJValue[capacity];
        }

        public int Count => _count;
        public bool IsFrozen => _frozen;

        public BJValue this[int index]
        {
            get
            {
                if ((uint)index >= (uint)_count) throw new ArgumentOutOfRangeException(nameof(index));
                return _items[index];
            }
            set
            {
                EnsureMutable();
                if ((uint)index >= (uint)_count) throw new ArgumentOutOfRangeException(nameof(index));
                _items[index] = value;
                _version++;
            }
        }

        public void Add(in BJValue value)
        {
            EnsureMutable();
            if (_count == _items.Length)
                Array.Resize(ref _items, _count == 0 ? 4 : _count * 2);
            _items[_count++] = value;
            _version++;
        }

        public void Insert(int index, in BJValue value)
        {
            EnsureMutable();
            if ((uint)index > (uint)_count) throw new ArgumentOutOfRangeException(nameof(index));
            if (_count == _items.Length)
                Array.Resize(ref _items, _count == 0 ? 4 : _count * 2);
            Array.Copy(_items, index, _items, index + 1, _count - index);
            _items[index] = value;
            _count++;
            _version++;
        }

        public void RemoveAt(int index)
        {
            EnsureMutable();
            if ((uint)index >= (uint)_count) throw new ArgumentOutOfRangeException(nameof(index));
            _count--;
            Array.Copy(_items, index + 1, _items, index, _count - index);
            _items[_count] = default;
            _version++;
        }

        public void Clear()
        {
            EnsureMutable();
            Array.Clear(_items, 0, _count);
            _count = 0;
            _version++;
        }

        public BJArray DeepClone() => DeepClone(0);

        internal BJArray DeepClone(int depth)
        {
            BJValueComparer.CheckDepth(depth);
            var copy = new BJArray(_count);
            for (int i = 0; i < _count; i++)
                copy._items[i] = _items[i].DeepClone(depth);
            copy._count = _count;
            return copy;
        }

        /// <summary>Makes this array and everything inside it read-only. Cannot be undone; DeepClone gives a mutable copy.</summary>
        public void Freeze()
        {
            if (_frozen)
                return;
            _frozen = true;
            for (int i = 0; i < _count; i++)
                _items[i].Freeze();
        }

        public bool DeepEquals(BJArray? other) => other != null && BJValueComparer.ArraysEqual(this, other, 0);

        public override string ToString() => BJJson.Serialize(this);

        public Enumerator GetEnumerator() => new Enumerator(this);
        IEnumerator<BJValue> IEnumerable<BJValue>.GetEnumerator() => GetEnumerator();
        IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();

        /// <summary>Allocation-free enumerator; throws if the array changes during the enumeration.</summary>
        public struct Enumerator : IEnumerator<BJValue>
        {
            private readonly BJArray _owner;
            private readonly int _version;
            private int _index;

            internal Enumerator(BJArray owner)
            {
                _owner = owner;
                _version = owner._version;
                _index = -1;
            }

            public BJValue Current => _owner._items[_index];
            object IEnumerator.Current => Current;

            public bool MoveNext()
            {
                if (_version != _owner._version)
                    throw new InvalidOperationException("The array was modified during the enumeration.");
                return ++_index < _owner._count;
            }

            public void Reset() => _index = -1;
            public void Dispose() { }
        }

        /// <summary>Appends while building from a reader (capacity is exact, the array is new).</summary>
        internal void AddUnchecked(in BJValue value) => _items[_count++] = value;

        private void EnsureMutable()
        {
            if (_frozen)
                throw new InvalidOperationException("The array is frozen.");
        }
    }
}
