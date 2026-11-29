export module rstd.core:panic;
import rstd.basic;

namespace rstd::panic_
{

/// Receives a panic report. The information is valid only during the call.
export using PanicHook = void (*)(const PanicInfo&) noexcept;

/// Installs a panic hook and returns the old one. Pass nullptr for default reporting.
/// A concurrent panic may still invoke the previously installed hook.
export auto set_hook(PanicHook hook) noexcept -> PanicHook;

} // namespace rstd::panic_
