#nullable enable

using System;

namespace BinJson2.Tests
{
    /// <summary>Seeded random DOM trees covering every type (registered types as opaque values).</summary>
    public sealed class RandomDom
    {
        private static readonly string[] Keys = { "x", "y", "id", "name", "", "ñandú", "日本", "with space", "$ref", "$$x", "quote\"", "line\nbreak" };
        private static readonly string[] Texts = { "", "a", "stone", "grass block", "😀", "tab\there", "back\\slash", "\u0001ctl", new string('w', 40), "ñ" };

        private readonly Random _random;
        private readonly bool _finiteOnly;
        private int _budget = 3000;

        public RandomDom(int seed, bool finiteOnly)
        {
            _random = new Random(seed);
            _finiteOnly = finiteOnly;
        }

        public BJValue Next(int depth = 0)
        {
            _budget--;
            int kind = _random.Next(depth > 5 || _budget <= 0 ? 14 : 16);
            switch (kind)
            {
                case 0: return BJValue.Null;
                case 1: return _random.Next(2) == 1;
                case 2:
                    return _random.Next(4) switch
                    {
                        0 => (BJValue)_random.Next(-100, 100),
                        1 => (BJValue)((long)_random.Next() << _random.Next(32)),
                        2 => (BJValue)long.MinValue,
                        _ => (BJValue)(ulong.MaxValue - (ulong)_random.Next(10)),
                    };
                case 3:
                {
                    float f = _random.Next(3) switch
                    {
                        0 => _random.Next(-1000, 1000) / 4f,
                        1 => (float)(_random.NextDouble() * 1e7),
                        _ => BitConverter.Int32BitsToSingle(_random.Next()),
                    };
                    if (_finiteOnly && (float.IsNaN(f) || float.IsInfinity(f)))
                        f = 1.25f;
                    return f;
                }
                case 4:
                {
                    double d = _random.Next(3) switch
                    {
                        0 => _random.Next(-1000, 1000) / 8.0,
                        1 => _random.NextDouble() * Math.Pow(10, _random.Next(-20, 20)),
                        _ => BitConverter.Int64BitsToDouble(((long)_random.Next() << 32) | (uint)_random.Next()),
                    };
                    if (_finiteOnly && (double.IsNaN(d) || double.IsInfinity(d)))
                        d = 0.1;
                    return d;
                }
                case 5:
                case 6: return Texts[_random.Next(Texts.Length)];
                case 7:
                {
                    var bytes = new byte[_random.Next(0, 40)];
                    _random.NextBytes(bytes);
                    return BJValue.FromBinary(bytes);
                }
                case 8:
                {
                    var bytes = new byte[16];
                    _random.NextBytes(bytes);
                    return new Guid(bytes);
                }
                case 9:
                    return BJValue.FromTimestamp(_random.Next(3) == 0 ? long.MaxValue - _random.Next(10) : (long)(_random.NextDouble() * 4e12) - 1_000_000_000_000L);
                case 10: return TypedArray();
                case 11:
                {
                    var bytes = new byte[_random.Next(0, 20)];
                    _random.NextBytes(bytes);
                    return BJStruct.FromRaw(_random.Next(1, 300), bytes);
                }
                case 12:
                {
                    int size = _random.Next(0, 9);
                    int count = _random.Next(0, 6);
                    var bytes = new byte[size * count];
                    _random.NextBytes(bytes);
                    return BJBlock.FromRaw(_random.Next(1, 300), size, count, bytes);
                }
                case 13:
                {
                    var bytes = new byte[_random.Next(0, 20)];
                    _random.NextBytes(bytes);
                    return BJExtension.FromRaw(_random.Next(1, int.MaxValue), bytes);
                }
                case 14:
                {
                    int n = _random.Next(0, _random.Next(3) == 0 ? 40 : 6);
                    var array = new BJArray();
                    for (int i = 0; i < n; i++)
                        array.Add(Next(depth + 1));
                    return array;
                }
                default:
                {
                    int n = _random.Next(0, 14);
                    var obj = new BJObject();
                    for (int i = 0; i < n; i++)
                    {
                        string key = _random.Next(3) == 0 ? "f" + _random.Next(50) : Keys[_random.Next(Keys.Length)];
                        obj[key] = Next(depth + 1);
                    }
                    return obj;
                }
            }
        }

        private BJValue TypedArray()
        {
            int n = _random.Next(0, 12);
            switch (_random.Next(6))
            {
                case 0:
                {
                    var a = new bool[n];
                    for (int i = 0; i < n; i++) a[i] = _random.Next(2) == 1;
                    return BJTypedArray.FromBool(a);
                }
                case 1:
                {
                    var a = new long[n];
                    for (int i = 0; i < n; i++) a[i] = ((long)_random.Next() << _random.Next(33)) * (_random.Next(2) == 0 ? -1 : 1);
                    return BJTypedArray.FromInt64(a);
                }
                case 2:
                {
                    var a = new float[n];
                    for (int i = 0; i < n; i++) a[i] = _finiteOnly ? _random.Next(-1000, 1000) / 8f : BitConverter.Int32BitsToSingle(_random.Next());
                    return BJTypedArray.FromSingle(a);
                }
                case 3:
                {
                    var a = new double[n];
                    for (int i = 0; i < n; i++) a[i] = _finiteOnly ? _random.NextDouble() * 1e6 : BitConverter.Int64BitsToDouble(((long)_random.Next() << 32) | (uint)_random.Next());
                    return BJTypedArray.FromDouble(a);
                }
                case 4:
                {
                    var a = new string[n];
                    for (int i = 0; i < n; i++) a[i] = Texts[_random.Next(Texts.Length)];
                    return BJTypedArray.FromString(a);
                }
                default:
                {
                    var a = new Guid[n];
                    var bytes = new byte[16];
                    for (int i = 0; i < n; i++)
                    {
                        _random.NextBytes(bytes);
                        a[i] = new Guid(bytes);
                    }
                    return BJTypedArray.FromGuid(a);
                }
            }
        }
    }
}
