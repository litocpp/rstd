module;
#include <rstd/enum.hpp>

export module rstd:process.resident_memory;
import rstd.core;
import rstd.io;

export namespace rstd::process
{

class ResidentMemoryBreakdown {
    RSTD_ENUM(ResidentMemoryBreakdown,
              (Linux, (u64 anonymous_bytes; u64 file_bytes; u64 shared_memory_bytes;)),
              (Windows, (u64 private_bytes;)),
              (Darwin, (u64 internal_bytes; u64 external_bytes; u64 reusable_bytes;)))
};

struct ResidentMemory {
    u64                             total_bytes;
    Option<ResidentMemoryBreakdown> breakdown;
    /// Private anonymous bytes backed by swap, when available.
    Option<u64> anonymous_swap_bytes {};
};

/// Reads the current process's resident memory and available swap counters in bytes.
/// A platform may provide a total without the corresponding breakdown.
auto resident_memory() -> io::Result<ResidentMemory>;

} // namespace rstd::process
