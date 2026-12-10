#nullable enable

namespace BinJson2
{
    /// <summary>Constants of the timestamp encoding (spec/FORMAT.md, section 8).</summary>
    internal static class BJTime
    {
        /// <summary>Ticks of 1970-01-01T00:00:00Z (a constant, so it needs no static initialization).</summary>
        public const long EpochTicks = 621355968000000000L;

        /// <summary>Milliseconds from the epoch to <c>DateTime.MinValue</c> (0001-01-01).</summary>
        public const long MinUnixMilliseconds = -62135596800000L;

        /// <summary>Milliseconds from the epoch to the last whole millisecond of <c>DateTime.MaxValue</c>.</summary>
        public const long MaxUnixMilliseconds = 253402300799999L;

        /// <summary>Local times to UTC, Unspecified taken as UTC, sub-millisecond ticks dropped towards the past.</summary>
        public static long ToUnixMilliseconds(System.DateTime value)
        {
            if (value.Kind == System.DateTimeKind.Local)
                value = value.ToUniversalTime();
            long ticks = value.Ticks - EpochTicks;
            long ms = ticks / System.TimeSpan.TicksPerMillisecond;
            if (ticks % System.TimeSpan.TicksPerMillisecond < 0)
                ms--;
            return ms;
        }

        public static bool FitsDateTime(long unixMilliseconds) =>
            unixMilliseconds >= MinUnixMilliseconds && unixMilliseconds <= MaxUnixMilliseconds;

        public static System.DateTime ToDateTime(long unixMilliseconds) =>
            new System.DateTime(EpochTicks + unixMilliseconds * System.TimeSpan.TicksPerMillisecond, System.DateTimeKind.Utc);
    }
}
