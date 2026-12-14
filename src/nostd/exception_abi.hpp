#pragma once

#include <stdint.h>
#include <typeinfo>
#include <unwind.h>

namespace rstd_nostd
{
inline constexpr uint64_t exception_class = 0x52535444432b2b00ULL; // RSTDC++\0

// The Apple arm64 and Wasm ABIs return the object address from a destructor.
#if (defined(__APPLE__) && defined(__aarch64__)) || defined(__wasm__)
using Destructor = void* (*)(void*);
#else
using Destructor = void (*)(void*);
#endif

struct Exception {
    const std::type_info* type;
    Destructor            destroy;
    void (*terminate)();
    Exception* next;
    int        handlers;
#if ! defined(__wasm__)
    int   selector;
    void* landing_pad;
#endif
    void*             adjusted;
    _Unwind_Exception unwind;
};

inline auto from_unwind(_Unwind_Exception* unwind) noexcept -> Exception* {
    [[unsafe]] {
        return reinterpret_cast<Exception*>(reinterpret_cast<unsigned char*>(unwind) -
                                            __builtin_offsetof(Exception, unwind));
    }
}

#if defined(__wasm__)
auto wasm_selector(_Unwind_Exception* unwind, const uint8_t* lsda, uintptr_t index) noexcept -> int;
#endif

auto matches(const std::type_info* caught,
             const std::type_info* thrown,
             void*                 object,
             void*&                adjusted) noexcept -> bool;
} // namespace rstd_nostd
