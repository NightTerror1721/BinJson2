#nullable enable

namespace BinJson2
{
    /// <summary>
    /// Writes and reads a type that cannot write itself (a type of another library) or that is read without the DOM.
    /// <see cref="Write"/> must write exactly one value; <see cref="Read"/> must read exactly one. Registered
    /// extensions (<see cref="BJTypeRegistry.RegisterExtension{T}"/>) use one to write their payload; it can also be
    /// passed directly: <c>w.Write(value, converter)</c>, <c>r.Read(converter)</c>. Converters must be stateless or
    /// thread-safe: a registry shares them between threads.
    /// </summary>
    public abstract class BJConverter<T>
    {
        public abstract void Write(BJWriter writer, in T value);

        public abstract T Read(ref BJReader reader);

        /// <summary>The value as a DOM tree. The default writes it and reads it back.</summary>
        public virtual BJValue ToValue(in T value)
        {
            using var w = new BJWriter();
            Write(w, value);
            return BJValue.Decode(w.WrittenSpan, BJReadLimits.Trusted);
        }

        /// <summary>The value from a DOM tree. The default writes the tree and reads it with <see cref="Read"/>.</summary>
        public virtual T FromValue(in BJValue value)
        {
            using var w = new BJWriter();
            w.WriteValue(value);
            var r = new BJReader(w.WrittenSpan, BJReadLimits.Trusted);
            try
            {
                var result = Read(ref r);
                r.Finish();
                return result;
            }
            finally
            {
                r.Dispose();
            }
        }
    }

    /// <summary>A type that writes itself as one value (the BinJson 2 equivalent of IBJsonable).</summary>
    public interface IBJWritable
    {
        void WriteTo(BJWriter writer);
    }

    /// <summary>
    /// A type that may decide not to be written: the key shortcuts <c>w.Write(key, value)</c> skip the key and the
    /// value when <see cref="ShouldWrite"/> is false (the equivalent of IConditionalBJsonable). Objects with such fields
    /// should be opened with an unknown count.
    /// </summary>
    public interface IBJConditionalWritable : IBJWritable
    {
        bool ShouldWrite { get; }
    }
}
