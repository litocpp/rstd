#include "exception_abi.hpp"

#if defined(__WASM_EXCEPTIONS__)
asm(".globl __cpp_exception\n"
    ".hidden __cpp_exception\n"
    ".tagtype __cpp_exception i32\n"
    "__cpp_exception:");
#endif

namespace
{
// LLVM stores the first two fields before calling _Unwind_CallPersonality.
struct LandingPadContext {
    uintptr_t      index;
    const uint8_t* lsda;
    uintptr_t      selector;
};
} // namespace

extern "C" {
thread_local LandingPadContext __wasm_lpad_context {};

auto _Unwind_CallPersonality(void* raw) -> _Unwind_Reason_Code {
    auto& context = __wasm_lpad_context;
    [[unsafe]] {
        context.selector = rstd_nostd::wasm_selector(
            static_cast<_Unwind_Exception*>(raw), context.lsda, context.index);
    }
    return context.selector ? _URC_HANDLER_FOUND : _URC_CONTINUE_UNWIND;
}

auto _Unwind_RaiseException(_Unwind_Exception* unwind) -> _Unwind_Reason_Code {
#if defined(__WASM_EXCEPTIONS__)
    __builtin_wasm_throw(0, unwind);
#else
    (void)unwind;
    return _URC_END_OF_STACK;
#endif
}

auto _Unwind_Resume_or_Rethrow(_Unwind_Exception* unwind) -> _Unwind_Reason_Code {
    return _Unwind_RaiseException(unwind);
}

void _Unwind_DeleteException(_Unwind_Exception* unwind) {
    [[unsafe]] {
        if (unwind->exception_cleanup)
            unwind->exception_cleanup(_URC_FOREIGN_EXCEPTION_CAUGHT, unwind);
    }
}
}
