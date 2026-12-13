#include "exception_abi.hpp"

#include <exception>
#include <new>
#include <stddef.h>

#if defined(__ELF__)
// System headers export these by default. Other DSOs must use their own RTTI layouts.
asm(".hidden _ZTVN10__cxxabiv117__class_type_infoE, _ZTVSt9type_info");
asm(".hidden _ZTVSt9exception, _ZTVSt13bad_exception, _ZTVSt9bad_alloc, "
    "_ZTVSt20bad_array_new_length");
asm(".hidden _ZTVSt8bad_cast, _ZTVSt10bad_typeid");
#ifdef __GLIBCXX__
asm(".hidden _ZNKSt9type_info10__do_catchEPKS_PPvj, "
    "_ZNKSt9type_info11__do_upcastEPKN10__cxxabiv117__class_type_infoEPPv");
#endif
#endif

namespace __cxxabiv1
{
extern "C" const std::type_info _ZTIv;
extern "C" const std::type_info _ZTIDn;

enum class Kind
{
    value,
    function,
    pointer,
    member,
    record,
    single,
    multiple
};

struct Descriptor : std::type_info {
    virtual auto kind() const noexcept -> Kind { return Kind::value; }
};

struct __fundamental_type_info final : Descriptor {
    ~__fundamental_type_info() override;
};

struct __array_type_info final : Descriptor {
    ~__array_type_info() override;
};

struct __enum_type_info final : Descriptor {
    ~__enum_type_info() override;
};

struct __function_type_info final : Descriptor {
    ~__function_type_info() override;
    auto kind() const noexcept -> Kind override { return Kind::function; }
#ifdef __GLIBCXX__
    auto __is_function_p() const -> bool override { return true; }
#endif
};

class __class_type_info : public Descriptor {
public:
    ~__class_type_info() override;
    auto kind() const noexcept -> Kind override { return Kind::record; }
};

struct __si_class_type_info final : __class_type_info {
    const __class_type_info* base;

    ~__si_class_type_info() override;
    auto kind() const noexcept -> Kind override { return Kind::single; }
};

struct __base_class_type_info {
    const __class_type_info* type;
    ptrdiff_t                offset_flags;

    static constexpr unsigned is_virtual   = 1;
    static constexpr unsigned is_public    = 2;
    static constexpr unsigned offset_shift = 8;
};

struct __vmi_class_type_info final : __class_type_info {
    unsigned               flags;
    unsigned               count;
    __base_class_type_info bases[];

    ~__vmi_class_type_info() override;
    auto kind() const noexcept -> Kind override { return Kind::multiple; }
};

struct __pbase_type_info : Descriptor {
    unsigned          flags;
    const Descriptor* pointee;

    static constexpr unsigned is_const           = 1;
    static constexpr unsigned qualifiers         = is_const | 2 | 4;
    static constexpr unsigned incomplete_pointee = 8;
    static constexpr unsigned incomplete_class   = 16;
    static constexpr unsigned function_flags     = 32 | 64;

    ~__pbase_type_info() override;
};

struct __pointer_type_info final : __pbase_type_info {
    ~__pointer_type_info() override;
    auto kind() const noexcept -> Kind override { return Kind::pointer; }
#ifdef __GLIBCXX__
    auto __is_pointer_p() const -> bool override { return true; }
#endif
};

struct __pointer_to_member_type_info final : __pbase_type_info {
    const __class_type_info* context;

    ~__pointer_to_member_type_info() override;
    auto kind() const noexcept -> Kind override { return Kind::member; }
};

// Emitting this vtable makes Clang define fundamental and pointer descriptors.
__fundamental_type_info::~__fundamental_type_info()             = default;
__array_type_info::~__array_type_info()                         = default;
__enum_type_info::~__enum_type_info()                           = default;
__function_type_info::~__function_type_info()                   = default;
__class_type_info::~__class_type_info()                         = default;
__si_class_type_info::~__si_class_type_info()                   = default;
__vmi_class_type_info::~__vmi_class_type_info()                 = default;
__pbase_type_info::~__pbase_type_info()                         = default;
__pointer_type_info::~__pointer_type_info()                     = default;
__pointer_to_member_type_info::~__pointer_to_member_type_info() = default;
} // namespace __cxxabiv1

namespace
{
using namespace __cxxabiv1;

template<typename T>
auto load(const void* address) noexcept -> T {
    T result;
    [[unsafe]] { __builtin_memcpy(&result, address, sizeof(T)); }
    return result;
}

struct Subobject {
    const __class_type_info* virtual_root = nullptr;
    ptrdiff_t                offset       = 0;
};

struct BaseSearch {
    const Descriptor& target;
    char*             object;
    Subobject         result {};
    bool              found      = false;
    bool              accessible = false;
    bool              ambiguous  = false;

    void visit(const Descriptor& type, Subobject path, bool visible) noexcept {
        if (&type == &target) {
            if (found && (result.virtual_root != path.virtual_root || result.offset != path.offset))
                ambiguous = true;
            found = true;
            accessible |= visible;
            result = path;
            return;
        }
        [[unsafe]] {
            if (type.kind() == Kind::single) {
                visit(*static_cast<const __si_class_type_info&>(type).base, path, visible);
                return;
            }
            if (type.kind() != Kind::multiple) return;
            const auto& multi = static_cast<const __vmi_class_type_info&>(type);
            for (unsigned i = 0; i < multi.count && ! ambiguous; ++i) {
                const auto& base   = multi.bases[i];
                auto        next   = path;
                auto        offset = base.offset_flags >> base.offset_shift;
                if (! (base.offset_flags & base.is_virtual)) {
                    next.offset += offset;
                } else if (object) {
                    auto table = load<const char*>(object + path.offset);
                    next.offset += load<ptrdiff_t>(table + offset);
                } else {
                    // Without an object, identify shared virtual bases by type and relative offset.
                    next = { base.type, 0 };
                }
                visit(*base.type, next, visible && (base.offset_flags & base.is_public));
            }
        }
    }
};

auto upcast(const Descriptor& target, const Descriptor& source, void*& object) noexcept -> bool {
    auto kind = target.kind();
    if (kind != Kind::record && kind != Kind::single && kind != Kind::multiple) return false;
    [[unsafe]] {
        BaseSearch search { target, static_cast<char*>(object) };
        search.visit(source, {}, true);
        if (! search.accessible || search.ambiguous) return false;
        if (object) object = search.object + search.result.offset;
        return true;
    }
}

// Only incomplete RTTI chains can have separate descriptors for one type in this image.
auto same_type(const Descriptor& a, const Descriptor& b, bool incomplete) noexcept -> bool {
    if (&a == &b) return true;
    [[unsafe]] { return incomplete && __builtin_strcmp(a.name(), b.name()) == 0; }
}

auto pointer_match(const __pbase_type_info& target,
                   const __pbase_type_info& source,
                   void*&                   value,
                   bool                     nested = false) noexcept -> bool {
    const auto removed = source.flags & ~target.flags;
    const auto added   = target.flags & ~source.flags;
    if ((removed & target.qualifiers) || (added & target.function_flags)) return false;
    if (nested && (removed & target.function_flags)) return false;

    const auto flags = target.flags | source.flags;
    [[unsafe]] {
        if (target.kind() == Kind::member &&
            ! same_type(*static_cast<const __pointer_to_member_type_info&>(target).context,
                        *static_cast<const __pointer_to_member_type_info&>(source).context,
                        flags & target.incomplete_class))
            return false;
        const auto& to   = *target.pointee;
        const auto& from = *source.pointee;
        if (same_type(to, from, flags & (target.incomplete_pointee | target.incomplete_class)))
            return true;
        if (! nested && target.kind() == Kind::pointer) {
            if (&to == &_ZTIv) return from.kind() != Kind::function;
            if (upcast(to, from, value)) return true;
        }
        if (! (target.flags & target.is_const) || to.kind() != from.kind() ||
            (to.kind() != Kind::pointer && to.kind() != Kind::member))
            return false;
        return pointer_match(static_cast<const __pbase_type_info&>(to),
                             static_cast<const __pbase_type_info&>(from),
                             value,
                             true);
    }
}

auto null_member(const Descriptor& type) noexcept -> void* {
    struct Owner {};
    static int Owner::* const data          = nullptr;
    static void (Owner::* const function)() = nullptr;
    [[unsafe]] {
        const auto& member  = static_cast<const __pointer_to_member_type_info&>(type);
        const void* address = member.pointee->kind() == Kind::function
                                  ? static_cast<const void*>(&function)
                                  : static_cast<const void*>(&data);
        return const_cast<void*>(address);
    }
}

auto match(const Descriptor& target, const Descriptor& source, void*& value) noexcept -> bool {
    if (&target == &source) return true;
    auto kind = target.kind();
    if (kind != Kind::pointer && kind != Kind::member) return upcast(target, source, value);
    if (&source == &_ZTIDn) {
        value = kind == Kind::pointer ? nullptr : null_member(target);
        return true;
    }
    if (kind != source.kind()) return false;
    [[unsafe]] {
        return pointer_match(static_cast<const __pbase_type_info&>(target),
                             static_cast<const __pbase_type_info&>(source),
                             value);
    }
}
} // namespace

auto rstd_nostd::matches(const std::type_info* caught,
                         const std::type_info* thrown,
                         void*                 object,
                         void*&                adjusted) noexcept -> bool {
    [[unsafe]] {
        const auto& source = static_cast<const Descriptor&>(*thrown);
        auto        value  = source.kind() == Kind::pointer ? load<void*>(object) : object;
        if (! match(static_cast<const Descriptor&>(*caught), source, value)) return false;
        adjusted = value;
        return true;
    }
}

std::type_info::~type_info() = default;

#ifdef __GLIBCXX__
auto std::type_info::__is_pointer_p() const -> bool {
    return false;
}
auto std::type_info::__is_function_p() const -> bool {
    return false;
}

auto std::type_info::__do_catch(const type_info* thrown, void** value, unsigned) const -> bool {
    [[unsafe]] {
        return match(
            static_cast<const Descriptor&>(*this), static_cast<const Descriptor&>(*thrown), *value);
    }
}

auto std::type_info::__do_upcast(const __cxxabiv1::__class_type_info* target, void** value) const
    -> bool {
    [[unsafe]] { return upcast(*target, static_cast<const Descriptor&>(*this), *value); }
}
#endif

#ifdef _LIBCPP_VERSION
std::bad_alloc::bad_alloc() noexcept                       = default;
std::bad_array_new_length::bad_array_new_length() noexcept = default;
std::bad_cast::bad_cast() noexcept                         = default;
std::bad_typeid::bad_typeid() noexcept                     = default;
#endif

std::exception::~exception() noexcept                       = default;
std::bad_exception::~bad_exception() noexcept               = default;
std::bad_alloc::~bad_alloc() noexcept                       = default;
std::bad_array_new_length::~bad_array_new_length() noexcept = default;
std::bad_cast::~bad_cast() noexcept                         = default;
std::bad_typeid::~bad_typeid() noexcept                     = default;

auto std::exception::what() const noexcept -> const char* {
    return "std::exception";
}
auto std::bad_exception::what() const noexcept -> const char* {
    return "std::bad_exception";
}
auto std::bad_alloc::what() const noexcept -> const char* {
    return "std::bad_alloc";
}
auto std::bad_array_new_length::what() const noexcept -> const char* {
    return "std::bad_array_new_length";
}
auto std::bad_cast::what() const noexcept -> const char* {
    return "std::bad_cast";
}
auto std::bad_typeid::what() const noexcept -> const char* {
    return "std::bad_typeid";
}

namespace
{
template<typename T>
[[noreturn]]
void raise_standard_exception() {
#if defined(__cpp_exceptions)
    throw T {};
#else
    std::terminate();
#endif
}
} // namespace

extern "C" [[noreturn]]
void __cxa_bad_cast() {
    raise_standard_exception<std::bad_cast>();
}
extern "C" [[noreturn]]
void __cxa_bad_typeid() {
    raise_standard_exception<std::bad_typeid>();
}
extern "C" [[noreturn]]
void __cxa_throw_bad_array_new_length() {
    raise_standard_exception<std::bad_array_new_length>();
}
