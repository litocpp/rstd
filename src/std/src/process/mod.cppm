export module rstd:process;
export import :process.exit_status;
export import :process.command;
export import :process.resident_memory;

export namespace rstd::process
{

/// Terminates the process abnormally via the platform abort mechanism.
[[gnu::cold]] [[noreturn]]
void abort();

/// Terminates the current process with the specified exit code.
///
/// Calls `_exit` on Unix and `ExitProcess` on Windows.
/// Destructors and atexit handlers are NOT run.
///
/// \param code  Exit status code (0 = success).
[[gnu::cold]] [[noreturn]]
void exit(i32 code);

/// Returns the OS-assigned process identifier of the current process.
auto id() -> u32;

} // namespace rstd::process
