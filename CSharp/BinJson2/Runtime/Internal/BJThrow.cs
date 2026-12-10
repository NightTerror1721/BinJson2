#nullable enable

using System;
using System.Runtime.CompilerServices;

namespace BinJson2
{
    /// <summary>
    /// Throw helpers for usage errors. Kept out of the hot methods so that the JIT and IL2CPP can inline those.
    /// Data errors are built by the reader itself because they need its position and path.
    /// </summary>
    internal static class BJThrow
    {
        [MethodImpl(MethodImplOptions.NoInlining)]
        public static void InvalidOperation(string message) => throw new InvalidOperationException(message);

        [MethodImpl(MethodImplOptions.NoInlining)]
        public static T InvalidOperation<T>(string message) => throw new InvalidOperationException(message);

        [MethodImpl(MethodImplOptions.NoInlining)]
        public static void Disposed(string name) => throw new ObjectDisposedException(name);

        [MethodImpl(MethodImplOptions.NoInlining)]
        public static T Disposed<T>(string name) => throw new ObjectDisposedException(name);

        [MethodImpl(MethodImplOptions.NoInlining)]
        public static void ArgumentOutOfRange(string name, string message) => throw new ArgumentOutOfRangeException(name, message);

        [MethodImpl(MethodImplOptions.NoInlining)]
        public static void ArgumentNull(string name) => throw new ArgumentNullException(name);
    }
}
