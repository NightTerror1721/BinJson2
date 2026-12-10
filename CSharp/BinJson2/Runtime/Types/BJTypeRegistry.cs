#nullable enable

using System;
using System.Collections.Generic;
using System.Threading;

namespace BinJson2
{
    /// <summary>
    /// The registered types an application teaches BinJson 2 (spec/FORMAT.md, section 7): structs with a layout and
    /// extensions with a converter. There is no global registry: create one at start-up, register everything,
    /// <see cref="Seal"/> it and pass it to the writers (<see cref="BJWriterOptions.Types"/>), readers and JSON options
    /// that need it. A sealed registry is immutable and can be used from any thread; passing it to options seals it.
    /// Without a registry, structs, blocks and extensions are read as opaque values and written back unchanged.
    /// </summary>
    public sealed class BJTypeRegistry
    {
        /// <summary>Longest type name.</summary>
        public const int MaxNameLength = 32;

        // Names of the JSON tagged forms of the format itself.
        private static readonly string[] s_reservedNames = { "bin", "guid", "time", "f64", "arr", "struct", "block", "ext" };

        private readonly Dictionary<int, BJRegisteredType> _byId = new Dictionary<int, BJRegisteredType>();
        private readonly Dictionary<string, BJRegisteredType> _byName = new Dictionary<string, BJRegisteredType>(StringComparer.Ordinal);
        private readonly Dictionary<Type, BJRegisteredType> _byClrType = new Dictionary<Type, BJRegisteredType>();
        private readonly List<BJRegisteredType> _all = new List<BJRegisteredType>();
        private volatile bool _sealed;

        public bool IsSealed => _sealed;

        public int Count => _all.Count;

        /// <summary>Every type, in registration order.</summary>
        public IReadOnlyList<BJRegisteredType> Types => _all;

        /// <summary>Makes the registry immutable. Calling it again is harmless.</summary>
        public BJTypeRegistry Seal()
        {
            _sealed = true;
            Thread.MemoryBarrier();
            return this;
        }

        /// <summary>Registers a struct bound to <typeparamref name="T"/>, whose size must be the layout size.</summary>
        public BJStructType<T> RegisterStruct<T>(int id, string name, BJStructLayout layout) where T : unmanaged
        {
            CheckNew(id, name, typeof(T));
            if (layout is null) throw new ArgumentNullException(nameof(layout));
            var type = new BJStructType<T>(id, name, layout);
            Add(type, typeof(T));
            return type;
        }

        /// <summary>Registers a struct without a C# type (tools, or data that is only inspected or converted to JSON).</summary>
        public BJStructType RegisterStruct(int id, string name, BJStructLayout layout)
        {
            CheckNew(id, name, null);
            if (layout is null) throw new ArgumentNullException(nameof(layout));
            var type = new BJStructType(id, name, layout);
            Add(type, null);
            return type;
        }

        /// <summary>Registers an extension whose payload <paramref name="converter"/> writes and reads.</summary>
        public BJExtensionType<T> RegisterExtension<T>(int id, string name, BJConverter<T> converter)
        {
            CheckNew(id, name, typeof(T));
            if (converter is null) throw new ArgumentNullException(nameof(converter));
            var type = new BJExtensionType<T>(id, name, converter);
            Add(type, typeof(T));
            return type;
        }

        /// <summary>Registers an extension whose payload is raw bytes (JSON shows it as binary).</summary>
        public BJExtensionType RegisterExtension(int id, string name)
        {
            CheckNew(id, name, null);
            var type = new BJExtensionType(id, name);
            Add(type, null);
            return type;
        }

        public bool TryGet(int id, out BJRegisteredType type)
        {
            bool found = _byId.TryGetValue(id, out var t);
            type = t!;
            return found;
        }

        public bool TryGetByName(string name, out BJRegisteredType type)
        {
            BJRegisteredType? t = null;
            bool found = name != null && _byName.TryGetValue(name, out t);
            type = t!;
            return found;
        }

        /// <summary>The struct registered with <paramref name="id"/>, or false (also when the id is an extension).</summary>
        public bool TryGetStruct(int id, out BJStructType type)
        {
            _byId.TryGetValue(id, out var t);
            type = (t as BJStructType)!;
            return type != null;
        }

        public bool TryGetExtension(int id, out BJExtensionType type)
        {
            _byId.TryGetValue(id, out var t);
            type = (t as BJExtensionType)!;
            return type != null;
        }

        /// <summary>The struct bound to <typeparamref name="T"/>; <see cref="InvalidOperationException"/> if there is none.</summary>
        public BJStructType<T> GetStruct<T>() where T : unmanaged
        {
            if (_byClrType.TryGetValue(typeof(T), out var t) && t is BJStructType<T> s)
                return s;
            return BJThrow.InvalidOperation<BJStructType<T>>(typeof(T).Name + " is not registered as a struct in this BJTypeRegistry.");
        }

        /// <summary>The extension bound to <typeparamref name="T"/>; <see cref="InvalidOperationException"/> if there is none.</summary>
        public BJExtensionType<T> GetExtension<T>()
        {
            if (_byClrType.TryGetValue(typeof(T), out var t) && t is BJExtensionType<T> e)
                return e;
            return BJThrow.InvalidOperation<BJExtensionType<T>>(typeof(T).Name + " is not registered as an extension in this BJTypeRegistry.");
        }

        public bool TryGetStruct<T>(out BJStructType<T> type) where T : unmanaged
        {
            _byClrType.TryGetValue(typeof(T), out var t);
            type = (t as BJStructType<T>)!;
            return type != null;
        }

        public bool TryGetExtension<T>(out BJExtensionType<T> type)
        {
            _byClrType.TryGetValue(typeof(T), out var t);
            type = (t as BJExtensionType<T>)!;
            return type != null;
        }

        /// <summary><c>[a-z0-9_]{1,32}</c> and not a name of the format's own JSON forms (bin, guid, time, f64, arr, struct, block, ext).</summary>
        public static bool IsValidName(string? name)
        {
            if (string.IsNullOrEmpty(name) || name!.Length > MaxNameLength)
                return false;
            foreach (char c in name)
            {
                if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
                    return false;
            }
            return Array.IndexOf(s_reservedNames, name) < 0;
        }

        private void CheckNew(int id, string name, Type? clrType)
        {
            if (_sealed)
                BJThrow.InvalidOperation("The BJTypeRegistry is sealed.");
            if (id <= 0)
                throw new ArgumentOutOfRangeException(nameof(id), "Type ids are 1 to 2^31-1.");
            if (!IsValidName(name))
                throw new ArgumentException("Invalid type name \"" + name + "\": [a-z0-9_]{1,32}, not bin, guid, time, f64, arr, struct, block or ext.", nameof(name));
            if (_byId.TryGetValue(id, out var byId))
                throw new ArgumentException("Id " + id + " is already registered (" + byId + ").", nameof(id));
            if (_byName.TryGetValue(name, out var byName))
                throw new ArgumentException("Name \"" + name + "\" is already registered (" + byName + ").", nameof(name));
            if (clrType != null && _byClrType.TryGetValue(clrType, out var byClr))
                throw new ArgumentException(clrType.Name + " is already registered (" + byClr + ").", nameof(name));
        }

        private void Add(BJRegisteredType type, Type? clrType)
        {
            type.Registry = this;
            _byId.Add(type.Id, type);
            _byName.Add(type.Name, type);
            if (clrType != null)
                _byClrType.Add(clrType, type);
            _all.Add(type);
        }
    }
}
