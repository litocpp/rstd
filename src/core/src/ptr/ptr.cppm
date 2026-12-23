module;
#include <rstd/macro.hpp>
export module rstd.core:ptr.ptr;
import :forward;
import :num.types;
export import :ptr.metadata;
export import :ops.deref;
export import :cmp;
export import :marker;

namespace rstd::mem::maybe_uninit
{
export template<typename T>
class MaybeUninit;
}

using rstd::mem::maybe_uninit::MaybeUninit;

namespace rstd
{

/// An immutable raw pointer, analogous to Rust's `*const T`.
/// \tparam T The pointee type.
export template<typename T>
struct ptr;

/// A mutable raw pointer, analogous to Rust's `*mut T`.
/// \tparam T The pointee type.
export template<typename T>
struct mut_ptr;

namespace slice_
{

export template<typename Index>
concept OneSidedRange =
    mtp::same_as<Index, iter::RangeFrom<usize>> || mtp::same_as<Index, iter::RangeTo<usize>> ||
    mtp::same_as<Index, iter::RangeToInclusive<usize>>;

export template<typename Index>
concept RangeIndex =
    OneSidedRange<Index> || mtp::same_as<Index, iter::Range<usize>> ||
    mtp::same_as<Index, iter::RangeInclusive<usize>> || mtp::same_as<Index, iter::RangeFull>;

} // namespace slice_

namespace ptr_detail
{

template<typename T>
struct storage_type {
    using type = T;
};

template<>
struct storage_type<u8> {
    using type = byte;
};

template<typename T>
using storage_type_t = typename storage_type<mtp::rm_ext<T>>::type;

template<typename T>
inline constexpr bool byte_addressed = false;
template<typename T>
inline constexpr bool byte_addressed<MaybeUninit<T>> = true;

template<typename T>
using address_type_t = mtp::cond<byte_addressed<mtp::rm_ext<T>>, byte, storage_type_t<T>>;

template<typename T, typename P>
[[gnu::always_inline]]
constexpr auto address(P* pointer) noexcept {
    using Address = mtp::cond<mtp::is_const<P>, const address_type_t<T>, address_type_t<T>>;
    if constexpr (byte_addressed<mtp::rm_ext<T>>) {
        [[unsafe]] { return reinterpret_cast<Address*>(pointer); }
    } else {
        return pointer;
    }
}

template<typename T, typename P>
[[gnu::always_inline]]
constexpr auto element(P* pointer) noexcept {
    using Storage = mtp::cond<mtp::is_const<P>, const storage_type_t<T>, storage_type_t<T>>;
    if constexpr (byte_addressed<mtp::rm_ext<T>>) {
        [[unsafe]] { return reinterpret_cast<Storage*>(pointer); }
    } else {
        return pointer;
    }
}

template<typename T>
consteval auto stride() noexcept -> rstd::size_t {
    if constexpr (byte_addressed<mtp::rm_ext<T>>)
        return sizeof(storage_type_t<T>);
    else
        return 1;
}

[[gnu::cold]] [[noreturn]]
void panic_empty_ref(source_location loc = source_location::current()) noexcept;

[[gnu::cold]] [[noreturn]]
void panic_slice_index(source_location loc = source_location::current()) noexcept;

template<typename View>
class SliceIterator {
    View  slice_;
    usize index_;

    friend View;

    constexpr SliceIterator(View slice, usize index) noexcept: slice_(slice), index_(index) {}

public:
    constexpr decltype(auto) operator*() const noexcept { return slice_[index_]; }

    constexpr auto operator++() noexcept -> SliceIterator& {
        if (index_ < slice_.len()) ++index_;
        return *this;
    }

    constexpr auto operator==(SliceIterator const& other) const noexcept -> bool {
        return index_ == other.index_ && slice_.len() == other.slice_.len() &&
               slice_.as_raw_ptr() == other.slice_.as_raw_ptr();
    }
};

} // namespace ptr_detail

template<typename T, typename U>
constexpr auto from_raw_parts(U const& self) noexcept -> T {
    [[unsafe]] {
        if constexpr (requires { T::from_raw_parts(self.as_raw_ptr(), self.metadata()); }) {
            return T::from_raw_parts(self.as_raw_ptr(), self.metadata());
        } else {
            return T::from_raw_parts(self.as_raw_ptr());
        }
    }
}

template<typename T, typename U, typename P>
constexpr auto from_raw_parts_override(U const& self, P ptr) noexcept -> T {
    if constexpr (requires { self.metadata(); })
        return T::from_raw_parts(ptr, self.metadata());
    else
        return T::from_raw_parts(ptr);
}

#define RSTD_POINTER_TYPES(MUTABLE)                                                      \
private:                                                                                 \
    static constexpr bool Mutable = MUTABLE;                                             \
                                                                                         \
public:                                                                                  \
    using element_type = mtp::rm_ext<T>;                                                 \
    using storage_type = ptr_detail::storage_type_t<T>;                                  \
    using pointee_type = mtp::cond<Mutable, storage_type, mtp::add_const<storage_type>>; \
    using value_type   = mtp::cond<mtp::DSTArray<T>, element_type, pointee_type>;

template<typename T>
struct [[safety::borrowed]] ref {
    static_assert(! mtp::is_const<T>);

    USE_TRAIT(ref)
    RSTD_POINTER_TYPES(false)

private:
    ptr_detail::address_type_t<T> const* p { nullptr };

public:
    [[clang::annotate("safety::borrow_transfer", -1, "", "")]]
    constexpr decltype(auto) get() const noexcept {
        if (p == nullptr) ptr_detail::panic_empty_ref();
        [[unsafe]] {
            if constexpr (mtp::same_as<T, u8>) {
                return u8::from_byte(*p);
            } else {
                return static_cast<T const&>(*ptr_detail::element<T>(p));
            }
        }
    }

    constexpr auto deref() const noexcept -> ref<T> {
        if (p == nullptr) ptr_detail::panic_empty_ref();
        return *this;
    }

#include "address_methods.inc"
#include "ref_methods.inc"
#include "ref_scalar.inc"
};

template<mtp::DSTArray T>
struct [[safety::borrowed]]
ref<T> {
    static_assert(! mtp::is_const<T>);

    USE_TRAIT(ref)
    RSTD_POINTER_TYPES(false)

    using metadata_type = usize;

private:
    ptr_detail::address_type_t<T> const* p { nullptr };
    metadata_type                        length {};

public:
    template<rstd::size_t N, typename U>
    static constexpr auto from_array(U (&values [[clang::lifetimebound]])[N]) noexcept -> ref
        requires mtp::same_as<mtp::rm_const<U>, storage_type> &&
                 (! ptr_detail::byte_addressed<element_type>)
    {
        [[unsafe]] { return ref::from_raw_parts(values, usize(N)); }
    }

    constexpr decltype(auto) element_at(usize index) const noexcept {
        if (index >= length) [[unlikely]]
            ptr_detail::panic_slice_index();
        [[unsafe]] {
            if constexpr (mtp::same_as<element_type, u8>) {
                return u8::from_byte(p[index.to_primitive()]);
            } else {
                return static_cast<element_type const&>(
                    *ptr_detail::element<T>(p + index.to_primitive() * ptr_detail::stride<T>()));
            }
        }
    }

    template<typename U>
        requires cmp::EqualityComparable<element_type, U>
    constexpr auto operator==(const ref<U[]>& other) const
        noexcept(noexcept(cmp::eq(element_at(usize()), other.element_at(usize())))) -> bool {
        if (length != other.len()) return false;
        for (rstd::size_t index = 0; index < length.to_primitive(); ++index) {
            if (! cmp::eq(element_at(usize(index)), other.element_at(usize(index)))) return false;
        }
        return true;
    }

    template<typename U>
        requires cmp::PartiallyOrdered<element_type, U>
    constexpr auto operator<=>(const ref<U[]>& other) const
        noexcept(noexcept(cmp::compare_three_way(element_at(usize()), other.element_at(usize())))) {
        auto common = cmp::min(length, other.len());
        for (rstd::size_t index = 0; index < common.to_primitive(); ++index) {
            auto result =
                cmp::compare_three_way(element_at(usize(index)), other.element_at(usize(index)));
            if (result != 0) return result;
        }
        using Ordering =
            decltype(cmp::compare_three_way(element_at(usize()), other.element_at(usize())));
        return Ordering(length <=> other.len());
    }

    constexpr auto deref() const noexcept -> ref<T> { return *this; }

    constexpr auto begin() const noexcept { return ptr_detail::SliceIterator<ref>(*this, usize()); }

    constexpr auto end() const noexcept { return ptr_detail::SliceIterator<ref>(*this, length); }

#include "address_methods.inc"
#include "ref_methods.inc"
#include "slice_methods.inc"
};

template<typename T>
struct [[safety::borrowed]] mut_ref {
    static_assert(! mtp::is_const<T>);

    USE_TRAIT(mut_ref)
    RSTD_POINTER_TYPES(true)

private:
    ptr_detail::address_type_t<T>* p { nullptr };

public:
    constexpr mut_ref() noexcept               = default;
    constexpr mut_ref(mut_ref const&) noexcept = default;
    constexpr mut_ref(mut_ref&&) noexcept      = default;
    constexpr auto operator=(mut_ref const&) noexcept -> mut_ref&
        requires(! mtp::same_as<T, u8>)
    = default;
    constexpr auto operator=(mut_ref&&) noexcept -> mut_ref&
        requires(! mtp::same_as<T, u8>)
    = default;

    [[unsafe]]
    constexpr explicit mut_ref(byte* value [[clang::lifetimebound]]) noexcept
        requires mtp::same_as<T, u8>
        : p(value) {}

    [[clang::annotate("safety::borrow_transfer", -1, "", "")]]
    constexpr decltype(auto) get() const noexcept {
        if (p == nullptr) ptr_detail::panic_empty_ref();
        [[unsafe]] {
            if constexpr (mtp::same_as<T, u8>)
                return u8::from_byte(*p);
            else
                return static_cast<T const&>(*ptr_detail::element<T>(p));
        }
    }

    [[clang::annotate("safety::borrow_transfer", -1, "", "")]]
    constexpr decltype(auto) get_mut() noexcept {
        if (p == nullptr) ptr_detail::panic_empty_ref();
        if constexpr (mtp::same_as<T, u8>)
            return mut_ref(*this);
        else [[unsafe]] {
            return *ptr_detail::element<T>(p);
        }
    }

    constexpr auto operator=(u8 value) noexcept -> mut_ref&
        requires mtp::same_as<T, u8>
    {
        if (p == nullptr) ptr_detail::panic_empty_ref();
        [[unsafe]] { *p = value.to_byte(); }
        return *this;
    }

    constexpr auto operator=(mut_ref const& other) noexcept -> mut_ref&
        requires mtp::same_as<T, u8>
    {
        if (p == nullptr || other.p == nullptr) ptr_detail::panic_empty_ref();
        [[unsafe]] { *p = *other.p; }
        return *this;
    }

    constexpr auto operator=(mut_ref&& other) noexcept -> mut_ref&
        requires mtp::same_as<T, u8>
    {
        return *this = static_cast<mut_ref const&>(other);
    }

    constexpr operator u8() const noexcept
        requires mtp::same_as<T, u8>
    {
        return get();
    }

    constexpr auto deref() const noexcept -> ref<T> {
        if (p == nullptr) ptr_detail::panic_empty_ref();
        return this->as_ref();
    }
    constexpr auto deref_mut() noexcept -> mut_ref<T> {
        if (p == nullptr) ptr_detail::panic_empty_ref();
        return *this;
    }

#include "address_methods.inc"
#include "ref_methods.inc"
#include "ref_scalar.inc"
};

template<mtp::DSTArray T>
struct [[safety::borrowed]]
mut_ref<T> {
    static_assert(! mtp::is_const<T>);

    USE_TRAIT(mut_ref)
    RSTD_POINTER_TYPES(true)

private:
    ptr_detail::address_type_t<T>* p { nullptr };
    usize                          length {};

public:
    template<rstd::size_t N, typename U>
    static constexpr auto from_array(U (&values [[clang::lifetimebound]])[N]) noexcept -> mut_ref
        requires mtp::same_as<U, storage_type> && (! ptr_detail::byte_addressed<element_type>)
    {
        [[unsafe]] { return mut_ref::from_raw_parts(values, usize(N)); }
    }

    constexpr decltype(auto) element_at(usize index) const noexcept {
        if (index >= length) [[unlikely]]
            ptr_detail::panic_slice_index();
        [[unsafe]] {
            if constexpr (mtp::same_as<element_type, u8>) {
                return mut_ref<u8>(p + index.to_primitive());
            } else {
                return static_cast<element_type&>(
                    *ptr_detail::element<T>(p + index.to_primitive() * ptr_detail::stride<T>()));
            }
        }
    }

    constexpr auto deref() const noexcept -> ref<T> { return this->as_ref(); }
    constexpr auto deref_mut() noexcept -> mut_ref<T> { return *this; }

    constexpr auto begin() noexcept { return ptr_detail::SliceIterator<mut_ref>(*this, usize()); }

    constexpr auto end() noexcept { return ptr_detail::SliceIterator<mut_ref>(*this, length); }

    constexpr auto begin() const noexcept { return this->as_ref().begin(); }
    constexpr auto end() const noexcept { return this->as_ref().end(); }

#include "address_methods.inc"
#include "ref_methods.inc"
#include "slice_methods.inc"
};

template<typename T>
struct Impl<ops::Deref, ref<T>> : ImplBase<ref<T>> {
    using Target = T;

    constexpr auto deref() const noexcept -> ref<Target> { return this->self().deref(); }
};

template<typename T>
struct Impl<ops::Deref, mut_ref<T>> : ImplBase<mut_ref<T>> {
    using Target = T;

    constexpr auto deref() const noexcept -> ref<Target> { return this->self().deref(); }
};

template<typename T>
struct Impl<ops::DerefMut, mut_ref<T>> : ImplBase<mut_ref<T>> {
    constexpr auto deref_mut() noexcept -> mut_ref<ops::deref_target_t<mut_ref<T>>> {
        return this->self().deref_mut();
    }
};

template<typename T>
struct ptr {
    static_assert(! mtp::is_const<T>);
    using Self = ptr;
    RSTD_POINTER_TYPES(false)

    ptr_detail::address_type_t<T> const* p { nullptr };

    /// Dereferences a live, initialized and suitably aligned pointee.
    [[unsafe]]
    constexpr decltype(auto) get() const noexcept {
        [[unsafe]] {
            if constexpr (mtp::same_as<T, u8>) {
                return u8::from_byte(*p);
            } else {
                return static_cast<T const&>(*ptr_detail::element<T>(p));
            }
        }
    }

#include "address_methods.inc"
#include "ptr_methods.inc"
#include "ptr_scalar.inc"
};

template<mtp::DSTArray T>
struct ptr<T> {
    static_assert(! mtp::is_const<T>);
    using Self = ptr;
    RSTD_POINTER_TYPES(false)

    ptr_detail::address_type_t<T> const* p { nullptr };
    usize                                length {};

    /// The pointer must address a live range containing the indexed element.
    [[unsafe]]
    constexpr decltype(auto) element_at(usize index) const noexcept {
        [[unsafe]] {
            if constexpr (mtp::same_as<element_type, u8>) {
                return u8::from_byte(p[index.to_primitive()]);
            } else {
                return static_cast<element_type const&>(
                    *ptr_detail::element<T>(p + index.to_primitive() * ptr_detail::stride<T>()));
            }
        }
    }

#include "address_methods.inc"
#include "ptr_methods.inc"
#include "ptr_slice.inc"
};

template<typename T>
struct mut_ptr {
    static_assert(! mtp::is_const<T>);
    using Self = mut_ptr;
    RSTD_POINTER_TYPES(true)

    ptr_detail::address_type_t<T>* p { nullptr };

    /// Mutably borrows a live, initialized and suitably aligned pointee with exclusive access.
    [[unsafe]]
    constexpr decltype(auto) get() const noexcept {
        [[unsafe]] {
            if constexpr (mtp::same_as<T, u8>) {
                return mut_ref<u8>(p);
            } else {
                return static_cast<T&>(*ptr_detail::element<T>(p));
            }
        }
    }

#include "address_methods.inc"
#include "ptr_methods.inc"
#include "ptr_scalar.inc"
};

template<typename T>
    requires mtp::DSTArray<T>
struct mut_ptr<T> {
    static_assert(! mtp::is_const<T>);
    using Self = mut_ptr;
    RSTD_POINTER_TYPES(true)

    ptr_detail::address_type_t<T>* p { nullptr };
    usize                          length {};

    /// The pointer must address a live range containing the element with exclusive access.
    [[unsafe]]
    constexpr decltype(auto) element_at(usize index) const noexcept {
        [[unsafe]] {
            if constexpr (mtp::same_as<element_type, u8>) {
                return mut_ref<u8>(p + index.to_primitive());
            } else {
                return static_cast<element_type&>(
                    *ptr_detail::element<T>(p + index.to_primitive() * ptr_detail::stride<T>()));
            }
        }
    }

#include "address_methods.inc"
#include "ptr_methods.inc"
#include "ptr_slice.inc"
};

#undef RSTD_POINTER_TYPES

/// A borrowed reference to a contiguous sequence of `T`, analogous to Rust's `&[T]`.
/// \tparam T The element type.
export template<typename T>
using slice = ref<T[]>;

template<typename T, typename U>
    requires cmp::NothrowEqualityComparable<T, U>
struct Impl<cmp::PartialEq<slice<U>>, slice<T>> : cmp::PartialEqFromOperator<slice<T>, slice<U>> {};

template<typename T>
    requires Impled<T, cmp::Eq>
struct Impl<cmp::Eq, slice<T>> {};

template<typename T, typename U>
    requires cmp::NothrowPartiallyOrdered<T, U>
struct Impl<cmp::PartialOrd<slice<U>>, slice<T>> : cmp::PartialOrdFromOperator<slice<T>, slice<U>> {
};

template<typename T>
    requires Impled<T, cmp::Ord>
struct Impl<cmp::Ord, slice<T>> : cmp::OrdFromOperator<slice<T>> {};

template<typename T>
struct Impl<Copy, ptr<T>> {};

template<typename T>
struct Impl<Copy, mut_ptr<T>> {};

template<typename T>
struct Impl<Copy, ref<T>> {};

} // namespace rstd

namespace rstd::ptr_
{

/// Swaps initialized elements in non-overlapping storage, or does nothing for equal pointers.
export template<typename T>
    requires(! mtp::DST<T>) && requires(T& a, T& b) { rstd::mem::swap(a, b); }
[[unsafe]]
constexpr void
swap(mut_ptr<T> a,
     mut_ptr<T> b) noexcept(noexcept(rstd::mem::swap(*a.as_raw_ptr(), *b.as_raw_ptr()))) {
    if (a.as_raw_ptr() == b.as_raw_ptr()) return;
    [[unsafe]] { rstd::mem::swap(*a.as_raw_ptr(), *b.as_raw_ptr()); }
}

/// Destroys a live pointee without deallocating its storage. It must be dropped only once.
export template<typename T>
[[unsafe]]
void drop_in_place(mut_ptr<T> pointer) noexcept {
    if constexpr (mtp::DSTArray<T>) {
        using Element = mtp::rm_ext<T>;
        if constexpr (! mtp::triv_drop<Element>) {
            auto* data = pointer.as_raw_ptr();
            for (rstd::size_t i = 0; i < pointer.len().to_primitive(); ++i) {
                [[unsafe]] { rstd::destroy_at(data + i); }
            }
        }
    } else if constexpr (mtp::DST<T>) {
        [[unsafe]] { pointer.metadata()->drop(pointer.as_raw_ptr()); }
    } else if constexpr (! mtp::triv_drop<T>) {
        [[unsafe]] { rstd::destroy_at(pointer.as_raw_ptr()); }
    }
}

} // namespace rstd::ptr_
