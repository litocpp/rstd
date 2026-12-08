module;
#include <rstd/macro.hpp>
#if RSTD_OS_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef PSAPI_VERSION
#define PSAPI_VERSION 2
#include <psapi.h>
#endif

module rstd;
#if RSTD_OS_WINDOWS
import :process.resident_memory;
import rstd.core;
import rstd.io;

using namespace rstd::prelude;

namespace rstd::process
{

auto resident_memory() -> io::Result<ResidentMemory> {
    const auto process = ::GetCurrentProcess();

#if defined(NTDDI_WIN10_CU) && NTDDI_VERSION >= NTDDI_WIN10_CU
    PROCESS_MEMORY_COUNTERS_EX2 extended { sizeof(PROCESS_MEMORY_COUNTERS_EX2) };
    // Earlier systems may accept the buffer size while returning only the older counters.
    extended.PrivateWorkingSetSize = static_cast<SIZE_T>(-1);
    if (::K32GetProcessMemoryInfo(
            process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&extended), sizeof(extended))) {
        ResidentMemory sample { u64(extended.WorkingSetSize), {} };
        if (extended.PrivateWorkingSetSize <= extended.WorkingSetSize) {
            sample.breakdown =
                Some(ResidentMemoryBreakdown::Windows(u64(extended.PrivateWorkingSetSize)));
        }
        return Ok(rstd::move(sample));
    }
#endif

    PROCESS_MEMORY_COUNTERS basic { sizeof(PROCESS_MEMORY_COUNTERS) };
    if (! ::K32GetProcessMemoryInfo(process, &basic, sizeof(basic))) {
        return Err(io::Error::from_raw_os_error(i32(::GetLastError())));
    }
    return Ok(ResidentMemory { u64(basic.WorkingSetSize), {} });
}

} // namespace rstd::process
#endif
