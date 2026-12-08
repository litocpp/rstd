module;
#include <rstd/macro.hpp>
#if RSTD_OS_MACOS
#include <mach/mach.h>
#include <mach/mach_error.h>
#endif

module rstd;

#if RSTD_OS_MACOS
import :process.resident_memory;

using namespace rstd::prelude;

namespace rstd::process
{

auto resident_memory() -> io::Result<ResidentMemory> {
    task_vm_info_data_t    info {};
    mach_msg_type_number_t count = TASK_VM_INFO_REV0_COUNT;
    kern_return_t          status;
    [[unsafe]] {
        status = ::task_info(
            mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count);
    }
    if (status != KERN_SUCCESS)
        return Err(io::Error::make_const({ io::ErrorKind::Other }, ::mach_error_string(status)));

    const auto returned_bytes = count * sizeof(natural_t);
    if (returned_bytes <
        __builtin_offsetof(task_vm_info_data_t, resident_size) + sizeof(info.resident_size))
        return Err(io::Error::make_const({ io::ErrorKind::InvalidData },
                                         "task_info returned no resident size"));

    ResidentMemory snapshot { .total_bytes = u64(info.resident_size) };
    if (returned_bytes >= __builtin_offsetof(task_vm_info_data_t, reusable) + sizeof(info.reusable))
        snapshot.breakdown = Some(ResidentMemoryBreakdown::Darwin(
            u64(info.internal), u64(info.external), u64(info.reusable)));
    return Ok(rstd::move(snapshot));
}

} // namespace rstd::process
#endif
