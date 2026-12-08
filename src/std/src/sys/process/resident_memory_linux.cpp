module;
#include <rstd/macro.hpp>

module rstd;
#if RSTD_OS_LINUX
using namespace rstd::prelude;
using namespace rstd::literals;

namespace rstd::process
{
namespace {

auto parse_status_rss(slice<u8> status) -> io::Result<ResidentMemory> {
    Option<u64> total, anonymous, file, shared_memory;
    usize       start {};
    for (usize end {}; end <= status.len(); ++end) {
        if (end != status.len() && status[end] != u8('\n')) continue;
        const auto line = str_::from_utf8(status.subslice(start, end - start));
        start           = end + usize(1);
        if (!line) continue;
        const auto columns = (*line).split_once(":"_str);
        if (!columns) continue;

        const auto amount = columns->get<1>().trim().strip_suffix(" kB"_str);
        if (!amount) continue;
        const auto kib = rstd::from_str<u64>(amount->trim());
        if (! kib) continue;
        const auto bytes = kib->checked_mul(u64(1024));
        const auto key   = columns->get<0>();
        if (key == "VmRSS"_str)
            total = bytes;
        else if (key == "RssAnon"_str)
            anonymous = bytes;
        else if (key == "RssFile"_str)
            file = bytes;
        else if (key == "RssShmem"_str)
            shared_memory = bytes;
        else
            continue;

        if (total && anonymous && file && shared_memory) {
            return Ok(ResidentMemory { *total, Some(ResidentMemoryBreakdown::Linux(
                                                  *anonymous, *file, *shared_memory)) });
        }
    }
    if (total) return Ok(ResidentMemory { *total, None() });
    return Err(io::Error::make_const(io::ErrorKind { io::ErrorKind::InvalidData },
                                    "VmRSS missing or invalid in /proc/self/status"));
}

} // namespace

auto resident_memory() -> io::Result<ResidentMemory> {
    auto status = rstd_try(fs::read(ref<path::Path>("/proc/self/status"_str)));
    return parse_status_rss(status.as_slice());
}

} // namespace rstd::process
#endif
