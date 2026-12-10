#nullable enable

using System;
using System.Collections.Generic;

namespace BinJson2
{
    /// <summary>
    /// The state of a <see cref="BJReader"/> that does not fit in the ref struct: key and string tables, open
    /// containers, counters and key-map caches. One per root. Rented from a per-thread cache and returned by
    /// <see cref="BJReader.Dispose"/>, so reading many documents in a row allocates only their strings.
    /// </summary>
    internal sealed class BJReadContext
    {
        internal struct Frame
        {
            public bool IsObject;
            public bool ExpectingKey;
            public int Count;
            public int Remaining;
            public int KeyIndex;      // last key read in an object, -1 before the first
        }

        private const int MaxKeyMaps = 8;
        // Tables bigger than this are dropped instead of kept for the next reader.
        private const int KeepTablesUpTo = 4096;

        // Two per thread: a reader and the nested reader of an extension payload.
        [ThreadStatic] private static BJReadContext? t_cached;
        [ThreadStatic] private static BJReadContext? t_cached2;

        public BJReadLimits Limits;
        public int Version;

        public string[] Keys = new string[32];
        public int KeyCount;
        public Dictionary<string, int> KeyLookup = new Dictionary<string, int>(StringComparer.Ordinal);

        public string[] Strings = Array.Empty<string>();
        public int StringCount;

        public Frame[] Frames = new Frame[16];
        public int Depth;

        public readonly BJKeySetStack KeySets = new BJKeySetStack();
        public long Nodes;
        public bool RootRead;
        public long BaseOffset;
        /// <summary>Document whose buffer the reader reads; null for a reader over the caller's own bytes.</summary>
        public BJDocument? Owner;
        /// <summary>Registered types the reader knows; null when it knows none.</summary>
        public BJTypeRegistry? Types;

        // Short ASCII strings decoded by this reader, so a value repeated in a document ("Normal", "Key"...) is one
        // string instead of one per occurrence. Direct-mapped by a hash of the bytes; cleared with the context.
        internal const int ShortStringMax = 32;
        private const int ShortStringSlots = 256;
        private readonly string?[] _shortStrings = new string?[ShortStringSlots];
        private bool _shortStringsUsed;

        private readonly BJKeyMap?[] _maps = new BJKeyMap?[MaxKeyMaps];
        private readonly int[]?[] _mapCaches = new int[]?[MaxKeyMaps];
        private int _mapCount;

        public static BJReadContext Rent(in BJReadLimits limits)
        {
            var ctx = t_cached;
            if (ctx != null)
            {
                t_cached = null;
            }
            else
            {
                ctx = t_cached2;
                if (ctx != null)
                    t_cached2 = null;
                else
                    ctx = new BJReadContext();
            }
            ctx.Limits = limits.OrDefault();
            return ctx;
        }

        /// <summary>Clears the context (no reference to the strings read survives) and keeps it for the next reader of this thread.</summary>
        public static void Return(BJReadContext ctx)
        {
            ctx.Version++;
            ctx.Clear();
            if (t_cached is null)
                t_cached = ctx;
            else if (t_cached2 is null)
                t_cached2 = ctx;
        }

        private void Clear()
        {
            if (KeyCount > KeepTablesUpTo)
            {
                Keys = new string[32];
                KeyLookup = new Dictionary<string, int>(StringComparer.Ordinal);
            }
            else
            {
                Array.Clear(Keys, 0, KeyCount);
                KeyLookup.Clear();
            }
            KeyCount = 0;

            if (StringCount > KeepTablesUpTo)
                Strings = Array.Empty<string>();
            else
                Array.Clear(Strings, 0, StringCount);
            StringCount = 0;

            if (Frames.Length > 256)
                Frames = new Frame[16];
            Depth = 0;
            KeySets.Reset();
            Nodes = 0;
            RootRead = false;
            BaseOffset = 0;
            Owner = null;
            Types = null;
            if (_shortStringsUsed)
            {
                Array.Clear(_shortStrings, 0, ShortStringSlots);
                _shortStringsUsed = false;
            }

            for (int i = 0; i < _mapCount; i++)
            {
                _maps[i] = null;
                var cache = _mapCaches[i];
                if (cache != null && cache.Length > KeepTablesUpTo)
                    _mapCaches[i] = null;
            }
            _mapCount = 0;
        }

        /// <summary>Appends a key to the table; false when the same text is already there.</summary>
        public bool TryAddKey(string key)
        {
            if (!KeyLookup.TryAdd(key, KeyCount))
                return false;
            if (KeyCount == Keys.Length)
                Array.Resize(ref Keys, KeyCount * 2);
            Keys[KeyCount++] = key;
            return true;
        }

        public void AddString(string text)
        {
            if (StringCount == Strings.Length)
                Array.Resize(ref Strings, Math.Max(16, StringCount * 2));
            Strings[StringCount++] = text;
        }

        /// <summary>
        /// The string of <paramref name="bytes"/> (1 to <see cref="ShortStringMax"/> bytes) when they are ASCII:
        /// the one already decoded for the same bytes, or a new one that replaces the slot. Null for non-ASCII bytes
        /// (the caller decodes and validates them).
        /// </summary>
        public string? ShortAscii(ReadOnlySpan<byte> bytes)
        {
            uint hash = 2166136261;
            for (int i = 0; i < bytes.Length; i++)
            {
                byte b = bytes[i];
                if (b >= 0x80)
                    return null;
                hash = (hash ^ b) * 16777619;
            }

            int slot = (int)((hash ^ (hash >> 16)) & (ShortStringSlots - 1));
            var cached = _shortStrings[slot];
            if (cached != null && cached.Length == bytes.Length)
            {
                int i = 0;
                while (i < bytes.Length && cached[i] == bytes[i])
                    i++;
                if (i == bytes.Length)
                    return cached;
            }

            var text = System.Text.Encoding.ASCII.GetString(bytes);
            _shortStrings[slot] = text;
            _shortStringsUsed = true;
            return text;
        }

        public ref Frame Push()
        {
            if (Depth == Frames.Length)
                Array.Resize(ref Frames, Depth * 2);
            return ref Frames[Depth++];
        }

        /// <summary>Field number of document key <paramref name="keyIndex"/> in <paramref name="map"/>, or -1.</summary>
        public int Resolve(BJKeyMap map, int keyIndex)
        {
            int slot = -1;
            for (int i = 0; i < _mapCount; i++)
            {
                if (ReferenceEquals(_maps[i], map))
                {
                    slot = i;
                    break;
                }
            }
            if (slot < 0)
            {
                if (_mapCount == MaxKeyMaps)
                    return map.IndexOf(Keys[keyIndex]);
                slot = _mapCount++;
                _maps[slot] = map;
                var fresh = _mapCaches[slot];
                if (fresh != null)
                    Array.Clear(fresh, 0, fresh.Length);
            }

            var cache = _mapCaches[slot];
            if (cache is null || cache.Length <= keyIndex)
            {
                var grown = new int[Math.Max(Math.Max(32, KeyCount), keyIndex + 1)];
                if (cache != null)
                    Array.Copy(cache, grown, cache.Length);
                _mapCaches[slot] = cache = grown;
            }

            int v = cache[keyIndex];
            if (v == 0)
            {
                int field = map.IndexOf(Keys[keyIndex]);
                v = field >= 0 ? field + 1 : -1;
                cache[keyIndex] = v;
            }
            return v > 0 ? v - 1 : -1;
        }
    }
}
