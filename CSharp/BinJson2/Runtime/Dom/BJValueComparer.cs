#nullable enable

using System;
using System.Collections.Generic;

namespace BinJson2
{
    /// <summary>
    /// Deep equality and a consistent hash. Integers and floats are different values (3 ≠ 3.0), and so are 32- and
    /// 64-bit floats; floats compare by bits (NaN equals the same NaN, 0 ≠ −0); objects ignore field order; arrays don't.
    /// </summary>
    public sealed class BJValueComparer : IEqualityComparer<BJValue>
    {
        /// <summary>Trees deeper than this (or containing themselves) are rejected by the tree operations.</summary>
        internal const int MaxTreeDepth = 1000;
        /// <summary>Levels an extension payload shown inside another one counts for: each nesting decodes the payload
        /// and recurses through a reader, far deeper on the stack than a container, so at most about 32 nest.</summary>
        internal const int ExtensionDepthCost = MaxTreeDepth / 32;

        private static readonly BJValueComparer s_default = new BJValueComparer();

        public static BJValueComparer Default => s_default;

        public bool Equals(BJValue x, BJValue y) => DeepEquals(x, y, 0);

        public int GetHashCode(BJValue value) => Hash(value, 0);

        internal static void CheckDepth(int depth)
        {
            if (depth > MaxTreeDepth)
                throw new InvalidOperationException("The tree is deeper than " + MaxTreeDepth + " levels or contains itself.");
        }

        internal static bool DeepEquals(in BJValue a, in BJValue b, int depth)
        {
            if (a.Type != b.Type)
                return false;
            switch (a.Type)
            {
                case BJType.Null:
                    return true;
                case BJType.Bool:
                case BJType.Timestamp:
                    return a.Bits == b.Bits;
                case BJType.Integer:
                case BJType.Float:
                    return a.NumberKind == b.NumberKind && a.Bits == b.Bits;
                case BJType.String:
                    return string.Equals((string)a.Reference!, (string)b.Reference!, StringComparison.Ordinal);
                case BJType.Binary:
                    return ((byte[])a.Reference!).AsSpan().SequenceEqual((byte[])b.Reference!);
                case BJType.Guid:
                    return (Guid)a.Reference! == (Guid)b.Reference!;
                case BJType.Array:
                    return ArraysEqual((BJArray)a.Reference!, (BJArray)b.Reference!, depth + 1);
                case BJType.Object:
                    return ObjectsEqual((BJObject)a.Reference!, (BJObject)b.Reference!, depth + 1);
                default:
                    return Equals(a.Reference, b.Reference);
            }
        }

        internal static bool ArraysEqual(BJArray a, BJArray b, int depth)
        {
            if (ReferenceEquals(a, b))
                return true;
            CheckDepth(depth);
            if (a.Count != b.Count)
                return false;
            for (int i = 0; i < a.Count; i++)
            {
                if (!DeepEquals(a[i], b[i], depth))
                    return false;
            }
            return true;
        }

        internal static bool ObjectsEqual(BJObject a, BJObject b, int depth)
        {
            if (ReferenceEquals(a, b))
                return true;
            CheckDepth(depth);
            if (a.Count != b.Count)
                return false;
            for (int i = 0; i < a.Count; i++)
            {
                if (!b.TryGetValue(a.KeyAt(i), out var other) || !DeepEquals(a.ValueAt(i), other, depth))
                    return false;
            }
            return true;
        }

        internal static int Hash(in BJValue value, int depth)
        {
            CheckDepth(depth);
            int h = (int)value.Type * 397;
            switch (value.Type)
            {
                case BJType.Null:
                    return h;
                case BJType.Bool:
                case BJType.Timestamp:
                case BJType.Integer:
                case BJType.Float:
                    return h ^ ((int)value.NumberKind * 31) ^ value.Bits.GetHashCode();
                case BJType.String:
                    return h ^ StringComparer.Ordinal.GetHashCode((string)value.Reference!);
                case BJType.Binary:
                {
                    var bytes = (byte[])value.Reference!;
                    int x = bytes.Length;
                    for (int i = 0; i < bytes.Length; i++)
                        x = unchecked(x * 31 + bytes[i]);
                    return h ^ x;
                }
                case BJType.Array:
                {
                    var array = (BJArray)value.Reference!;
                    int x = array.Count;
                    for (int i = 0; i < array.Count; i++)
                        x = unchecked(x * 31 + Hash(array[i], depth + 1));
                    return h ^ x;
                }
                case BJType.Object:
                {
                    // Order-independent: a sum of per-field hashes.
                    var obj = (BJObject)value.Reference!;
                    int x = obj.Count;
                    for (int i = 0; i < obj.Count; i++)
                        x = unchecked(x + (StringComparer.Ordinal.GetHashCode(obj.KeyAt(i)) * 31 ^ Hash(obj.ValueAt(i), depth + 1)));
                    return h ^ x;
                }
                default:
                    return h ^ (value.Reference?.GetHashCode() ?? 0);
            }
        }
    }
}
