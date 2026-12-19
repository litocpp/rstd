#if defined(_WIN32) && defined(_MSC_VER)
// VCRuntime handles static initialization, thread exit and exceptions.
#elif defined(__cpp_exceptions) && ! defined(__linux__) && ! __is_target_os(macos) && \
    ! (defined(__wasm32__) && __is_target_os(unknown))
#error \
    "rstd-nostd C++ exceptions require Linux, macOS, bare wasm32 or Windows with the Microsoft ABI"
#else

#include <stdint.h>
#include <stdlib.h>

#if defined(__wasm32__) && __is_target_os(unknown)
namespace
{
using Finalizer = void (*)(void*);
struct Registration {
    Finalizer     destroy;
    void*         object;
    void*         dso;
    Registration* next;
};
Registration* registrations {};
} // namespace

extern "C" int __cxa_atexit(Finalizer destroy, void* object, void* dso) noexcept {
    [[unsafe]] {
        auto* entry = static_cast<Registration*>(malloc(sizeof(Registration)));
        if (! entry) return -1;
        *entry        = { destroy, object, dso, registrations };
        registrations = entry;
    }
    return 0;
}

// A reactor may finalize a DSO explicitly. A destructor can register further callbacks.
extern "C" void __cxa_finalize(void* dso) {
    [[unsafe]] {
        for (;;) {
            auto** link = &registrations;
            while (*link && dso && (*link)->dso != dso) link = &(*link)->next;
            if (! *link) return;
            const auto entry = **link;
            free(*link);
            *link = entry.next;
            entry.destroy(entry.object);
        }
    }
}
#endif

// Single-threaded Wasm uses inline byte guards and has no thread-exit callbacks.
#if ! defined(__wasm__)
namespace
{

using Guard = uint64_t;

auto initialized(Guard* guard) noexcept -> unsigned char* {
    [[unsafe]] { return reinterpret_cast<unsigned char*>(guard); }
}

auto lock(Guard* guard) noexcept -> unsigned char* {
    [[unsafe]] { return initialized(guard) + 1; }
}

} // namespace

// Darwin emits _tlv_atexit calls directly.
#if ! defined(__APPLE__)
using Dtor = void (*)(void*);
extern "C" int __cxa_thread_atexit_impl(Dtor, void*, void*);
extern "C" int __cxa_thread_atexit(Dtor dtor, void* obj, void* dso_symbol) noexcept {
    return __cxa_thread_atexit_impl(dtor, obj, dso_symbol);
}
#endif

extern "C" int __cxa_guard_acquire(Guard* guard) noexcept {
    if (__atomic_load_n(initialized(guard), __ATOMIC_ACQUIRE) != 0) return 0;
    for (;;) {
        unsigned char expected {};
        if (__atomic_compare_exchange_n(
                lock(guard), &expected, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            if (__atomic_load_n(initialized(guard), __ATOMIC_ACQUIRE) == 0) return 1;
            __atomic_store_n(lock(guard), 0, __ATOMIC_RELEASE);
            return 0;
        }
        if (__atomic_load_n(initialized(guard), __ATOMIC_ACQUIRE) != 0) return 0;
    }
}

extern "C" void __cxa_guard_release(Guard* guard) noexcept {
    __atomic_store_n(initialized(guard), 1, __ATOMIC_RELEASE);
    __atomic_store_n(lock(guard), 0, __ATOMIC_RELEASE);
}

extern "C" void __cxa_guard_abort(Guard* guard) noexcept {
    __atomic_store_n(lock(guard), 0, __ATOMIC_RELEASE);
}

#endif

extern "C" [[noreturn]]
void __cxa_pure_virtual() {
    abort();
}

extern "C" [[noreturn]]
void __cxa_deleted_virtual() {
    abort();
}

#endif
