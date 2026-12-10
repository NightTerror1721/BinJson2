#include <binjson2/io/read_limits.hpp>

namespace binjson2 {

// Presets from spec/FORMAT.md, section 11, byte-for-byte equivalent to the C# BJReadLimits.
// The numbers stay spelled out here so a change to one preset cannot silently change another.

const ReadLimits ReadLimits::Save{UInt64{32} << 20,
                                  64,
                                  Size{1} << 20,
                                  Size{8} << 20,
                                  Size{1} << 20,
                                  65536,
                                  Size{1} << 20,
                                  UInt64{16} << 20,
                                  256,
                                  true};

const ReadLimits ReadLimits::Pack{UInt64{64} << 20,
                                  64,
                                  Size{4} << 20,
                                  Size{32} << 20,
                                  Size{1} << 20,
                                  65536,
                                  Size{1} << 20,
                                  UInt64{16} << 20,
                                  256,
                                  true};

const ReadLimits ReadLimits::Trusted{UInt64{256} << 20,
                                     128,
                                     Size{16} << 20,
                                     Size{128} << 20,
                                     Size{4} << 20,
                                     65536,
                                     Size{4} << 20,
                                     UInt64{64} << 20,
                                     1024,
                                     false};

} // namespace binjson2
