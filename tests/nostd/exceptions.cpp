int test_thread(bool (*run)());

#if defined(__cpp_exceptions)
#include <exception>
#include <new>
#if defined(_MSC_VER)
#include <eh.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#include <unwind.h>
#endif

void throw_across_units(int&);

namespace
{
auto exception_depth() noexcept -> int {
#if defined(_WIN32) && defined(_MSC_VER)
    return ::__uncaught_exceptions();
#else
    return std::uncaught_exceptions();
#endif
}

struct Base {
    int value;
};
struct Prefix {
    long padding = 123;
};
struct Derived : Prefix, Base {};
struct Private : private Base {};
struct Left : Base {};
struct Right : Base {};
struct Ambiguous : Left, Right {};
struct VirtualLeft : virtual Base {};
struct VirtualRight : virtual Base {};
struct Diamond : VirtualLeft, VirtualRight {};

auto test_matching() -> bool {
    try {
        throw Derived { {}, { 91 } };
    } catch (int) {
        return false;
    } catch (const Base& base) {
        if (base.value != 91) return false;
    } catch (...) {
        return false;
    }
    Derived object {};
    try {
        throw &object;
    } catch (const Base* base) {
        if (base != static_cast<Base*>(&object)) return false;
    } catch (...) {
        return false;
    }
    try {
        throw static_cast<Derived*>(nullptr);
    } catch (Base* base) {
        if (base != nullptr) return false;
    } catch (...) {
        return false;
    }
    try {
        throw nullptr;
    } catch (int* pointer) {
        if (pointer) return false;
#if defined(_MSC_VER)
    } catch (decltype(nullptr)) {
        // VCRuntime can require an exact match for a thrown nullptr_t.
#endif
    } catch (...) {
        return false;
    }
    try {
        throw static_cast<const int*>(nullptr);
    } catch (void*) {
        return false;
    } catch (const void* pointer) {
        if (pointer) return false;
    } catch (...) {
        return false;
    }
    try {
        throw Private {};
    } catch (Base&) {
        return false;
    } catch (...) {
    }
    try {
        throw Ambiguous {};
    } catch (Base&) {
        return false;
    } catch (Ambiguous&) {
    }
    Diamond diamond;
    diamond.value = 85;
    try {
        throw diamond;
    } catch (const Base& base) {
        if (base.value != 85) return false;
    } catch (...) {
        return false;
    }
    try {
        throw std::bad_alloc {};
    } catch (const std::exception& error) {
        return error.what() != nullptr;
    } catch (...) {
        return false;
    }
}

struct Message {
    int& count;
    ~Message() { ++count; }
};
struct Observe {
    int& depth;
    ~Observe() { depth = exception_depth(); }
};

auto test_nested() -> bool {
    int destroyed {}, depth {};
    try {
        try {
            Observe scope { depth };
            throw Message { destroyed };
        } catch (Message& first) {
            if (depth != 1 || exception_depth() != 0) return false;
            try {
                throw 17;
            } catch (int n) {
                if (n != 17) return false;
            }
            try {
                throw;
            } catch (Message& same) {
                if (&same != &first || destroyed != 0) return false;
                throw;
            }
        }
    } catch (Message&) {
        if (destroyed != 0) return false;
    }
    return destroyed == 1 && exception_depth() == 0;
}

#if ! defined(_WIN32)
auto test_foreign() -> bool {
    struct Foreign : _Unwind_Exception {
        int destroyed;
    } object {};
    object.exception_class   = 0x464f524549474e00ULL;
    object.exception_cleanup = [](_Unwind_Reason_Code, _Unwind_Exception* exception) {
        [[unsafe]] { ++static_cast<Foreign*>(exception)->destroyed; }
    };
    try {
        try {
            _Unwind_RaiseException(&object);
            return false;
        } catch (int) {
            return false;
        } catch (...) {
            if (object.destroyed) return false;
            throw;
        }
    } catch (...) {
    }
    return object.destroyed == 1 && exception_depth() == 0;
}
#endif

auto retry_static(bool fail, int& destroyed) -> int {
    static int value = [=, &destroyed] {
        if (fail) throw_across_units(destroyed);
        return 31;
    }();
    return value;
}

#if ! defined(_WIN32)
void violate_noexcept() noexcept {
    int ignored {};
    throw_across_units(ignored);
}

auto test_terminate() -> bool {
    auto child = fork();
    if (child < 0) return false;
    if (child == 0) {
        std::set_terminate([] {
            _exit(37);
        });
        violate_noexcept();
        _exit(38);
    }
    int status {};
    return waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 37;
}
#endif
} // namespace

int test_exceptions() {
    int destroyed {};
    try {
        (void)retry_static(true, destroyed);
        return 7;
    } catch (int value) {
        if (value != 42 || destroyed != 1 || retry_static(false, destroyed) != 31) return 8;
    }
    if (! test_matching()) return 9;
    if (! test_nested()) return 10;
#if ! defined(_WIN32)
    if (! test_terminate()) return 11;
    if (! test_foreign()) return 15;
#endif

    try {
        throw 82;
    } catch (...) {
        if (auto result = test_thread(test_nested)) return result;
        try {
            throw;
        } catch (int outer) {
            return outer == 82 ? 0 : 13;
        }
    }
    return 14;
}
#else
int test_exceptions() {
    return test_thread([] {
        return true;
    });
}
#endif
