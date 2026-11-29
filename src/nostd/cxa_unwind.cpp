#if defined(__linux__)

#include <exception>

extern "C" unsigned int __cxa_uncaught_exceptions() noexcept;

auto std::uncaught_exceptions() noexcept -> int {
    return static_cast<int>(__cxa_uncaught_exceptions());
}

#elif defined(_WIN32) && defined(_MSC_VER)
// VCRuntime already supplies the exception ABI on Windows.
#else
#error \
    "rstd-nostd panic unwind requires standalone libc++abi and libunwind on Linux or VCRuntime on Windows"
#endif
