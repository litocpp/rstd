#include "exception_abi.hpp"

#include <exception>
#include <new>
#include <stdlib.h>

// System headers give these symbols default visibility. Keep exception storage local to our ABI.
#if defined(__ELF__)
asm(".hidden __cxa_allocate_exception, __cxa_free_exception, _ZSt9terminatev");
#endif

namespace
{
using rstd_nostd::Exception;
using rstd_nostd::exception_class;
using rstd_nostd::from_unwind;

struct Globals {
    Exception* caught;
    unsigned   uncaught;
};

// A foreign unwinder owns its header. Only the catch stack node is ours.
struct ForeignCatch : Exception {
    _Unwind_Exception* source;
};

constinit thread_local Globals   globals {};
constinit std::terminate_handler global_terminate = &abort;

auto from_object(void* object) noexcept -> Exception* {
    [[unsafe]] { return static_cast<Exception*>(object) - 1; }
}

auto unwind_of(Exception* entry) noexcept -> _Unwind_Exception* {
    [[unsafe]] {
        if (entry->unwind.exception_class == exception_class) return &entry->unwind;
        return static_cast<ForeignCatch*>(entry)->source;
    }
}

[[noreturn]]
void terminate_with(std::terminate_handler handler) noexcept {
#if defined(__cpp_exceptions)
    try {
        [[unsafe]] { handler(); }
    } catch (...) {
        abort();
    }
#else
    [[unsafe]] { handler(); }
#endif
    abort();
}

void cleanup(_Unwind_Reason_Code reason, _Unwind_Exception* unwind) noexcept {
    [[unsafe]] {
        auto* entry = from_unwind(unwind);
        if (reason != _URC_FOREIGN_EXCEPTION_CAUGHT && reason != _URC_NO_REASON)
            terminate_with(entry->terminate);
        if (entry->destroy) entry->destroy(entry + 1);
        free(entry);
    }
}
} // namespace

auto std::get_terminate() noexcept -> std::terminate_handler {
    [[unsafe]] { return __atomic_load_n(&global_terminate, __ATOMIC_ACQUIRE); }
}

auto std::set_terminate(std::terminate_handler handler) noexcept -> std::terminate_handler {
    [[unsafe]] {
        if (! handler) handler = &abort;
        return __atomic_exchange_n(&global_terminate, handler, __ATOMIC_ACQ_REL);
    }
}

void std::terminate() noexcept {
    [[unsafe]] {
        auto* entry = globals.caught;
        terminate_with(entry && entry->terminate ? entry->terminate : std::get_terminate());
    }
}

extern "C" auto __cxa_get_globals() noexcept -> Globals* {
    return &globals;
}

extern "C" auto __cxa_get_globals_fast() noexcept -> Globals* {
    return &globals;
}

extern "C" auto __cxa_uncaught_exceptions() noexcept -> unsigned {
    return globals.uncaught;
}

extern "C" auto __cxa_uncaught_exception() noexcept -> bool {
    return globals.uncaught != 0;
}

auto std::uncaught_exceptions() noexcept -> int {
    return static_cast<int>(__cxa_uncaught_exceptions());
}

extern "C" auto __cxa_current_exception_type() -> std::type_info* {
    [[unsafe]] {
        return globals.caught ? const_cast<std::type_info*>(globals.caught->type) : nullptr;
    }
}

extern "C" auto __cxa_allocate_exception(std::size_t size) noexcept -> void* {
    [[unsafe]] {
        std::size_t bytes;
        if (__builtin_add_overflow(sizeof(Exception), size, &bytes)) std::terminate();
        auto* storage = malloc(bytes);
        if (! storage) std::terminate();
        return ::new (storage) Exception {} + 1;
    }
}

extern "C" void __cxa_free_exception(void* object) noexcept {
    [[unsafe]] { free(from_object(object)); }
}

extern "C" auto __cxa_get_exception_ptr(void* raw) noexcept -> void* {
    [[unsafe]] {
        auto* unwind = static_cast<_Unwind_Exception*>(raw);
        return unwind->exception_class == exception_class ? from_unwind(unwind)->adjusted : nullptr;
    }
}

extern "C" auto __cxa_begin_catch(void* raw) noexcept -> void* {
    [[unsafe]] {
        auto* unwind = static_cast<_Unwind_Exception*>(raw);
        auto* entry  = globals.caught;
        if (unwind->exception_class == exception_class) {
            entry = from_unwind(unwind);
            --globals.uncaught;
        } else if (! entry || unwind_of(entry) != unwind) {
            auto* storage = malloc(sizeof(ForeignCatch));
            if (! storage) std::terminate();
            auto* foreign   = ::new (storage) ForeignCatch {};
            foreign->source = unwind;
            entry           = foreign;
        }

        if (entry != globals.caught) {
            entry->next    = globals.caught;
            globals.caught = entry;
        }
        if (entry->handlers < 0) entry->handlers = -entry->handlers;
        ++entry->handlers;
        return entry->adjusted;
    }
}

extern "C" void __cxa_end_catch() {
    [[unsafe]] {
        auto* entry = globals.caught;
        if (! entry) std::terminate();

        // A rethrow can leave several nested handlers before the next catch.
        bool rethrown = entry->handlers < 0;
        entry->handlers += rethrown ? 1 : -1;
        if (entry->handlers != 0) return;

        globals.caught = entry->next;
        auto* unwind   = unwind_of(entry);
        if (unwind != &entry->unwind) free(static_cast<ForeignCatch*>(entry));
        if (! rethrown) _Unwind_DeleteException(unwind);
    }
}

extern "C" [[noreturn]]
void __cxa_call_terminate(void* raw) noexcept {
    __cxa_begin_catch(raw);
    std::terminate();
}

extern "C" [[noreturn]]
void __cxa_throw(void* object, std::type_info* type, rstd_nostd::Destructor destroy) {
    [[unsafe]] {
        auto* entry                     = from_object(object);
        entry->type                     = type;
        entry->destroy                  = destroy;
        entry->terminate                = std::get_terminate();
        entry->adjusted                 = object;
        entry->unwind.exception_class   = exception_class;
        entry->unwind.exception_cleanup = cleanup;
        ++globals.uncaught;
        _Unwind_RaiseException(&entry->unwind);
        __cxa_call_terminate(&entry->unwind);
    }
}

extern "C" [[noreturn]]
void __cxa_rethrow() {
    [[unsafe]] {
        auto* entry = globals.caught;
        if (! entry || entry->handlers <= 0) std::terminate();
        entry->handlers = -entry->handlers;
        auto* unwind    = unwind_of(entry);
        if (unwind->exception_class == exception_class) ++globals.uncaught;
        _Unwind_Resume_or_Rethrow(unwind);
        __cxa_call_terminate(unwind);
    }
}
