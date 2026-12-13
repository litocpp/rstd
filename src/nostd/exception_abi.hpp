#pragma once

#include <stdint.h>
#include <typeinfo>
#include <unwind.h>

namespace rstd_nostd
{
inline constexpr uint64_t exception_class = 0x52535444432b2b00ULL; // RSTDC++\0

// The Apple arm64 ABI returns the object address from a destructor.
#if defined(__APPLE__) && defined(__aarch64__)
using Destructor = void* (*)(void*);
#else
using Destructor = void (*)(void*);
#endif

struct Exception {
    const std::type_info* type;
    Destructor            destroy;
    void (*terminate)();
    Exception*        next;
    int               handlers;
    int               selector;
    void*             landing_pad;
    void*             adjusted;
    _Unwind_Exception unwind;
};

inline auto from_unwind(_Unwind_Exception* unwind) noexcept -> Exception* {
    [[unsafe]] {
        return reinterpret_cast<Exception*>(reinterpret_cast<unsigned char*>(unwind) -
                                            __builtin_offsetof(Exception, unwind));
    }
}

auto matches(const std::type_info* caught,
             const std::type_info* thrown,
             void*                 object,
             void*&                adjusted) noexcept -> bool;
} // namespace rstd_nostd
