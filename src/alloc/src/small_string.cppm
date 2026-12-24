module;
#include <rstd/macro.hpp>

export module rstd.alloc:small_string;
import :small_vec;
import :string;
import :sync;

using namespace rstd::prelude;

namespace alloc::string
{

/// An immutable UTF-8 string with inline bytes or a shared heap buffer.
export class [[safety::owner]] SmallStr : public Clone::Members<SmallStr> {
    using Shared                            = ::alloc::sync::Arc<u8[]>;
    static constexpr rstd::uint8_t heap_tag = 255;

    struct Heap {
        rstd::uint8_t tag;
        Shared        bytes;
    };
    struct Inline {
        rstd::uint8_t tag {};
        byte          bytes[sizeof(Heap) - 1] {};
    };
    static_assert(__is_standard_layout(Heap) && sizeof(Inline) == sizeof(Heap));
    static_assert(sizeof(Inline::bytes) < heap_tag);

    union Storage {
        Inline local;
        Heap   heap;

        Storage(): local {} {}
        explicit Storage(Inline value): local(value) {}
        explicit Storage(Shared value): heap { heap_tag, rstd::move(value) } {}
        ~Storage() {}
    } storage_;

    explicit SmallStr(Inline value): storage_(value) {}
    explicit SmallStr(Shared value): storage_(rstd::move(value)) {}

    // Both alternatives have the same first member.
    auto has_heap() const noexcept -> bool { return storage_.local.tag == heap_tag; }

    void destroy_heap() noexcept {
        if (has_heap()) {
            [[unsafe]] { rstd::destroy_at(rstd::addressof(storage_.heap)); }
        }
    }

    void take(SmallStr& source) noexcept {
        if (source.has_heap()) {
            [[unsafe]] {
                rstd::construct_at(rstd::addressof(storage_.heap),
                                   Heap { heap_tag, rstd::move(source.storage_.heap.bytes) });
                rstd::destroy_at(rstd::addressof(source.storage_.heap));
                rstd::construct_at(rstd::addressof(source.storage_.local));
            }
        } else {
            [[unsafe]] {
                rstd::construct_at(rstd::addressof(storage_.local), source.storage_.local);
            }
            source.storage_.local.tag = 0;
        }
    }

public:
    USE_TRAIT(SmallStr)

    static constexpr rstd::size_t inline_capacity = sizeof(Inline::bytes);

    SmallStr()                                   = default;
    SmallStr(const SmallStr&)                    = delete;
    auto operator=(const SmallStr&) -> SmallStr& = delete;
    SmallStr(SmallStr&& source) noexcept { take(source); }
    auto operator=(SmallStr&& source) noexcept -> SmallStr& {
        if (this != rstd::addressof(source)) {
            destroy_heap();
            take(source);
        }
        return *this;
    }
    ~SmallStr() { destroy_heap(); }

    static auto make() -> SmallStr { return {}; }
    static auto make(ref<str> text) -> SmallStr { return make_in(text, ::alloc::Global {}); }

    /// Uses the allocator when the UTF-8 bytes exceed the inline capacity.
    template<typename A>
        requires Impled<A, rstd::alloc::Allocator, rstd::alloc::ThreadSafeAllocator>
    static auto try_make_in(ref<str> text, A allocator)
        -> Result<SmallStr, rstd::alloc::AllocError> {
        if (text.len() <= usize(inline_capacity)) {
            Inline value;
            value.tag = static_cast<rstd::uint8_t>(text.len().to_primitive());
            [[unsafe]] {
                rstd::ptr_::copy_nonoverlapping(ptr<u8>::from_raw_parts(text.data()),
                                                mut_ptr<u8>::from_raw_parts(value.bytes),
                                                text.len());
            }
            return Ok(SmallStr(value));
        }
        auto shared = Shared::try_clone_from_ref_in(rstd::move(allocator), text.as_bytes());
        if (shared.is_err()) return Err(shared.unwrap_err_unchecked());
        return Ok(SmallStr(shared.unwrap_unchecked()));
    }

    template<typename A>
        requires Impled<A, rstd::alloc::Allocator, rstd::alloc::ThreadSafeAllocator>
    static auto make_in(ref<str> text, A allocator) -> SmallStr {
        auto result = try_make_in(text, rstd::move(allocator));
        if (result.is_err()) rstd::panic { "SmallStr allocation failed" };
        return result.unwrap_unchecked();
    }

    auto clone() const -> SmallStr {
        if (has_heap()) return SmallStr(storage_.heap.bytes.clone());
        return SmallStr(storage_.local);
    }
    void clone_from(const SmallStr& source) {
        if (this != rstd::addressof(source)) *this = source.clone();
    }

    auto len() const noexcept -> usize {
        return has_heap() ? storage_.heap.bytes.deref().len() : usize(storage_.local.tag);
    }
    auto is_empty() const noexcept -> bool { return len() == usize(); }
    auto as_bytes() const noexcept [[clang::lifetimebound]] -> slice<u8> {
        if (has_heap()) return storage_.heap.bytes.deref();
        [[unsafe]] {
            return slice<u8>::from_raw_parts(storage_.local.bytes, usize(storage_.local.tag));
        }
    }
    auto as_str() const noexcept [[clang::lifetimebound]] -> ref<str> {
        [[unsafe]] { return rstd::str_::from_utf8_unchecked(as_bytes()); }
    }
    operator ref<str>() const noexcept [[clang::lifetimebound]] { return as_str(); }
};

/// A growable UTF-8 string with a configurable inline byte capacity.
export template<rstd::size_t N = SmallStr::inline_capacity, typename A = ::alloc::Global>
class [[safety::owner]]
SmallString : public Clone::Members<SmallString<N, A>> {
    using Buffer       = ::alloc::vec::SmallVec<u8, N, A>;
    using ReserveError = ::alloc::collections::TryReserveError;
    Buffer bytes_;

    explicit SmallString(Buffer bytes) noexcept(rstd::mtp::noex_move_v<Buffer>)
        : bytes_(rstd::move(bytes)) {}

public:
    USE_TRAIT(SmallString)

    static constexpr rstd::size_t inline_capacity = N;

    SmallString()
        requires rstd::mtp::init<A>
    = default;
    SmallString(SmallString&&)                    = default;
    auto operator=(SmallString&&) -> SmallString& = default;

    static auto make() noexcept(noexcept(SmallString())) -> SmallString
        requires rstd::mtp::init<A>
    {
        return {};
    }
    static auto make_in(A allocator) noexcept(rstd::mtp::noex_move_v<A> &&
                                              rstd::mtp::noex_move_v<Buffer>) -> SmallString {
        return SmallString(Buffer::make_in(rstd::move(allocator)));
    }
    static auto make(ref<str> text) -> SmallString
        requires rstd::mtp::init<A>
    {
        return make_in(text, A {});
    }
    static auto make_in(ref<str> text, A allocator) -> SmallString {
        return SmallString(Buffer::from_slice_in(text.as_bytes(), rstd::move(allocator)));
    }
    static auto try_make_in(ref<str> text, A allocator) -> Result<SmallString, ReserveError> {
        auto result = try_with_capacity_in(text.len(), rstd::move(allocator));
        if (result.is_err()) return result;
        auto value = result.unwrap_unchecked();
        value.push_str(text);
        return Ok(rstd::move(value));
    }
    static auto try_with_capacity_in(usize capacity, A allocator)
        -> Result<SmallString, ReserveError> {
        auto buffer = Buffer::try_with_capacity_in(capacity, rstd::move(allocator));
        if (buffer.is_err()) return Err(buffer.unwrap_err_unchecked());
        return Ok(SmallString(buffer.unwrap_unchecked()));
    }
    static auto try_with_capacity(usize capacity) -> Result<SmallString, ReserveError>
        requires rstd::mtp::init<A>
    {
        return try_with_capacity_in(capacity, A {});
    }
    static auto with_capacity_in(usize capacity, A allocator) -> SmallString {
        return SmallString(Buffer::with_capacity_in(capacity, rstd::move(allocator)));
    }
    static auto with_capacity(usize capacity) -> SmallString
        requires rstd::mtp::init<A>
    {
        return with_capacity_in(capacity, A {});
    }

    auto len() const noexcept -> usize { return bytes_.len(); }
    auto capacity() const noexcept -> usize { return bytes_.capacity(); }
    auto is_empty() const noexcept -> bool { return bytes_.is_empty(); }
    auto allocator() const noexcept [[clang::lifetimebound]] -> const A& {
        return bytes_.allocator();
    }
    auto as_bytes() const noexcept [[clang::lifetimebound]] -> slice<u8> {
        return bytes_.as_slice();
    }
    auto as_str() const noexcept [[clang::lifetimebound]] -> ref<str> {
        [[unsafe]] { return rstd::str_::from_utf8_unchecked(as_bytes()); }
    }
    auto as_mut_str() & noexcept [[clang::lifetimebound]] -> mut_ref<str> {
        [[unsafe]] {
            return rstd::str_::from_utf8_unchecked_mut(bytes_.as_mut_slice().as_mut_ref());
        }
    }
    operator ref<str>() const noexcept [[clang::lifetimebound]] { return as_str(); }

    void reserve(usize additional) { bytes_.reserve(additional); }
    auto try_reserve(usize additional) -> Result<empty, ReserveError> {
        return bytes_.try_reserve(additional);
    }
    void clear() noexcept { bytes_.clear(); }
    void truncate(usize length) {
        if (length >= len()) return;
        if (! as_str().is_char_boundary(length))
            rstd::panic { "SmallString::truncate requires a UTF-8 character boundary" };
        bytes_.truncate(length);
    }
    void push_str(ref<str> value) { bytes_.extend_from_slice(value.as_bytes()); }
    auto try_push_str(ref<str> value) -> Result<empty, ReserveError> {
        return bytes_.try_extend_from_slice(value.as_bytes());
    }
    void push(rstd::Char value) {
        byte encoded[4] {};
        auto length = value.encode_utf8(encoded);
        [[unsafe]] { bytes_.extend_from_slice(slice<u8>::from_raw_parts(encoded, length)); }
    }
    void push(char32_t value) {
        auto scalar = rstd::Char::from_char32(value);
        if (! scalar) rstd::panic { "SmallString::push requires a Unicode scalar value" };
        push(*scalar);
    }
    auto pop() -> Option<rstd::Char> {
        if (is_empty()) return None();
        auto text  = as_str();
        auto start = text.len() - usize(1);
        while (! text.is_char_boundary(start)) --start;
        auto value = text.get(start, text.len()).unwrap_unchecked().chars().next();
        bytes_.truncate(start);
        return value;
    }

    auto clone() const -> SmallString
        requires rstd::alloc::CloneableAllocator<A>
    {
        return make_in(as_str(), rstd::alloc::clone_allocator(allocator()));
    }
    void clone_from(const SmallString& source) {
        if (this == rstd::addressof(source)) return;
        reserve(source.len().saturating_sub(len()));
        clear();
        push_str(source.as_str());
    }

    template<typename B>
        requires Impled<B, rstd::alloc::Allocator, rstd::alloc::ThreadSafeAllocator>
    auto to_small_str_in(B allocator) const -> SmallStr {
        return SmallStr::make_in(as_str(), rstd::move(allocator));
    }
};

template<typename T>
inline constexpr bool small_string_value = false;
template<rstd::size_t N, typename A>
inline constexpr bool small_string_value<SmallString<N, A>> = true;
template<>
inline constexpr bool small_string_value<SmallStr> = true;

export template<typename L, typename R>
    requires small_string_value<L> && small_string_value<R>
auto operator==(const L& left, const R& right) noexcept -> bool {
    return left.as_str() == right.as_str();
}

export template<typename T>
    requires small_string_value<T>
auto operator==(const T& left, ref<str> right) noexcept -> bool {
    return left.as_str() == right;
}

export template<typename T>
    requires small_string_value<T>
auto operator==(const T& left, const String& right) noexcept -> bool {
    return left.as_str() == right.as_str();
}

export template<typename L, typename R>
    requires small_string_value<L> && small_string_value<R>
auto operator<=>(const L& left, const R& right) noexcept {
    return left.as_str() <=> right.as_str();
}

} // namespace alloc::string

namespace rstd
{

template<typename T, typename U>
    requires ::alloc::string::small_string_value<T> &&
             (::alloc::string::small_string_value<U> || mtp::any<U, ref<str>, String>)
struct Impl<cmp::PartialEq<U>, T> : cmp::PartialEqFromOperator<T, U> {};

template<typename T>
    requires ::alloc::string::small_string_value<T>
struct Impl<cmp::Eq, T> {};

template<typename T, typename U>
    requires ::alloc::string::small_string_value<T> && ::alloc::string::small_string_value<U>
struct Impl<cmp::PartialOrd<U>, T> : cmp::PartialOrdFromOperator<T, U> {};

template<typename T>
    requires ::alloc::string::small_string_value<T>
struct Impl<cmp::Ord, T> : cmp::OrdFromOperator<T> {};

template<typename T>
    requires ::alloc::string::small_string_value<T> && requires(ref<str> value) { T::make(value); }
struct Impl<convert::From<ref<str>>, T> {
    static auto from(ref<str> value) -> T { return T::make(value); }
};

template<typename T>
    requires ::alloc::string::small_string_value<T>
struct Impl<ops::Deref, T> : ImplBase<T> {
    using Target = str;
    auto deref() const noexcept -> ref<str> { return this->self().as_str(); }
};

template<rstd::size_t N, typename A>
struct Impl<ops::DerefMut, ::alloc::string::SmallString<N, A>>
    : ImplBase<::alloc::string::SmallString<N, A>> {
    auto deref_mut() noexcept -> mut_ref<str> { return this->self().as_mut_str(); }
};

template<typename T>
    requires ::alloc::string::small_string_value<T>
struct Impl<borrow::Borrow<str>, T> : ImplBase<T> {
    auto borrow() const noexcept -> ref<str> { return this->self().as_str(); }
};

template<typename T>
    requires ::alloc::string::small_string_value<T>
struct Impl<hash::Hash, T> : ImplBase<T> {
    template<typename H>
        requires Impled<H, hash::Hasher>
    void hash(H& state) const noexcept {
        hash::hash_into(this->self().as_str(), state);
    }
};

template<typename T>
    requires ::alloc::string::small_string_value<T>
struct Impl<fmt::Display, T> : ImplBase<T> {
    auto fmt(fmt::Formatter& formatter) const -> bool {
        return formatter.pad(this->self().as_str());
    }
};

template<typename T>
    requires ::alloc::string::small_string_value<T>
struct Impl<fmt::Debug, T> : ImplBase<T> {
    auto fmt(fmt::Formatter& formatter) const -> bool {
        auto value = this->self().as_str();
        return as<fmt::Debug>(value).fmt(formatter);
    }
};

template<rstd::size_t N, typename A>
struct Impl<fmt::Write, ::alloc::string::SmallString<N, A>>
    : ImplBase<::alloc::string::SmallString<N, A>> {
    auto write_str(const ref<str>& value) -> bool {
        return this->self().try_push_str(value).is_ok();
    }
};

} // namespace rstd
