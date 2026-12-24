module;
#include <rstd/macro.hpp>
export module rstd.core:alloc;
import :num.types;
import :error.trait;
export import :alloc.global;
export import :alloc.layout;
export import :ptr.non_null;
export import :result;

using rstd::ptr_::non_null::NonNull;
using rstd::result::Result;
namespace rstd::alloc
{

/// The error type for fallible allocation operations.
export struct AllocError {};

/// A non-null byte storage range. Owners construct their payload separately.
/// Copies of this descriptor neither begin lifetimes nor transfer ownership.
export struct Allocation {
    void* pointer;
    usize size;

    template<typename T>
    auto as_mut_ptr() const noexcept -> mut_ptr<T> {
        using Storage = typename mut_ptr<T>::storage_type;
        return mut_ptr<T>::from_raw_parts(static_cast<Storage*>(pointer));
    }

    template<typename T>
    auto as_mut_slice(usize length) const noexcept -> mut_ptr<T[]> {
        using Storage = typename mut_ptr<T[]>::storage_type;
        return mut_ptr<T[]>::from_raw_parts(static_cast<Storage*>(pointer), length);
    }
};

/// Cloning this allocator preserves the allocation domain and release compatibility.
export struct AllocatorClone {};

/// Ownership may move between threads when access and final release are externally serialized.
export struct TransferableAllocator {};

/// Operations and final release may run on arbitrary threads, including concurrently.
export struct ThreadSafeAllocator {};

/// A high-level trait for CPU-accessible storage. Moving an allocator preserves its domain.
/// A successful resize invalidates the old pointer; failure leaves its allocation untouched.
/// Returned storage provides a byte array range of at least the requested size and alignment.
/// Offset within that range before converting to a payload pointer; a cast does not construct T.
/// Release layouts match the latest successful request alignment and a size within its returned range.
/// Zero-sized layouts accept a non-null, aligned dangling pointer; no initialized payload is implied.
/// Allocator methods, moves and allocator destruction must not throw.
export struct Allocator {
    static constexpr bool use_trait_view = true;

    template<typename Self, typename Delegate = void>
    struct Api {
        using Trait = Allocator;

    private:
        template<size_t I>
        static consteval bool operation_nothrow() {
            if constexpr (mtp::checking_trait_api<Delegate> || mtp::same_as<Self, dyn_tag>) {
                return false;
            } else if constexpr (trait_uses_default<I, Api>()) {
                if constexpr (I == 1) return operation_nothrow<0>();
                return false;
            } else {
                using Owner              = mtp::trait_owner_t<Allocator, Self>;
                constexpr auto operation = mtp::TraitApiHelper<Allocator, Owner>::template get<I>();
                if constexpr (I < 2)
                    return noexcept(
                        (mtp::declval<const Owner&>().*operation)(mtp::declval<Layout>()));
                else
                    return noexcept((mtp::declval<const Owner&>().*operation)(
                        nullptr, mtp::declval<Layout>(), mtp::declval<Layout>()));
            }
        }

    public:
        auto allocate(Layout layout) const noexcept(operation_nothrow<0>())
            -> Result<Allocation, AllocError> {
            return trait_call<0>(this, layout);
        }

        /// Initializes the full returned usable size, including excess capacity.
        auto allocate_zeroed(Layout layout) const noexcept(operation_nothrow<1>())
            -> Result<Allocation, AllocError> {
            if constexpr (mtp::checking_trait_api<Delegate>)
                rstd::unreachable();
            else if constexpr (trait_uses_default<1, Api>()) {
                auto result = allocate(layout);
                if (result.is_ok()) {
                    auto allocation = result.unwrap_unchecked();
                    [[unsafe]] { mem::memset(allocation.pointer, u8(), allocation.size); }
                }
                return result;
            } else {
                return trait_call<1>(this, layout);
            }
        }

        /// `ptr` must still belong to this allocator and match the release layout.
        [[unsafe]]
        void deallocate(void* ptr, Layout layout) const noexcept {
            [[unsafe]] { trait_call<2>(this, ptr, layout); }
        }

        /// `ptr` and `old_layout` must describe an owned allocation. The new size may not shrink.
        [[unsafe]]
        auto grow(void* ptr, Layout old_layout, Layout new_layout) const
            noexcept(operation_nothrow<3>()) -> Result<Allocation, AllocError> {
            if constexpr (mtp::checking_trait_api<Delegate>)
                rstd::unreachable();
            else if constexpr (trait_uses_default<3, Api>()) {
                debug_assert(new_layout.size() >= old_layout.size());
                [[unsafe]] { return resize(ptr, old_layout, new_layout, false); }
            } else {
                [[unsafe]] { return trait_call<3>(this, ptr, old_layout, new_layout); }
            }
        }

        /// Accepts the same allocation and layout as `grow` and zeroes the added bytes.
        [[unsafe]]
        auto grow_zeroed(void* ptr, Layout old_layout, Layout new_layout) const
            noexcept(operation_nothrow<4>()) -> Result<Allocation, AllocError> {
            if constexpr (mtp::checking_trait_api<Delegate>)
                rstd::unreachable();
            else if constexpr (trait_uses_default<4, Api>()) {
                debug_assert(new_layout.size() >= old_layout.size());
                [[unsafe]] { return resize(ptr, old_layout, new_layout, true); }
            } else {
                [[unsafe]] { return trait_call<4>(this, ptr, old_layout, new_layout); }
            }
        }

        /// `ptr` and `old_layout` must describe an owned allocation. The new size may not grow.
        [[unsafe]]
        auto shrink(void* ptr, Layout old_layout, Layout new_layout) const
            noexcept(operation_nothrow<5>()) -> Result<Allocation, AllocError> {
            if constexpr (mtp::checking_trait_api<Delegate>)
                rstd::unreachable();
            else if constexpr (trait_uses_default<5, Api>()) {
                debug_assert(new_layout.size() <= old_layout.size());
                if (new_layout.size() == old_layout.size() &&
                    new_layout.align() == old_layout.align())
                    return Ok(Allocation { ptr, new_layout.size() });
                [[unsafe]] { return resize(ptr, old_layout, new_layout, false); }
            } else {
                [[unsafe]] { return trait_call<5>(this, ptr, old_layout, new_layout); }
            }
        }

    private:
        friend struct rstd::Impl<Allocator, Self>;

        /// Also used by allocator overrides when the alignment changes.
        [[unsafe]]
        auto resize(void* ptr, Layout old_layout, Layout new_layout, bool zeroed) const
            -> Result<Allocation, AllocError> {
            auto result = zeroed ? allocate_zeroed(new_layout) : allocate(new_layout);
            if (result.is_ok()) {
                auto count =
                    old_layout.size() < new_layout.size() ? old_layout.size() : new_layout.size();
                [[unsafe]] {
                    if (count != usize())
                        mem::memcpy(result.unwrap_unchecked().pointer, ptr, count);
                    deallocate(ptr, old_layout);
                }
            }
            return result;
        }
    };

private:
    RSTD_DETAIL_TRAIT_SLOT(allocate_zeroed)
    RSTD_DETAIL_TRAIT_SLOT(grow)
    RSTD_DETAIL_TRAIT_SLOT(grow_zeroed)
    RSTD_DETAIL_TRAIT_SLOT(shrink)

public:
    template<typename T>
    using Funcs = TraitFuncs<&T::allocate,
                             allocate_zeroed_slot<T>(),
                             &T::deallocate,
                             grow_slot<T>(),
                             grow_zeroed_slot<T>(),
                             shrink_slot<T>()>;
};
} // namespace rstd::alloc

namespace rstd
{
using alloc::Allocator;
using alloc::AllocError;
using alloc::Allocation;
using alloc::Layout;

template<>
struct Impl<fmt::Display, alloc::AllocError> : ImplBase<alloc::AllocError> {
    auto fmt(fmt::Formatter& formatter) const -> bool {
        return formatter.write_raw("memory allocation failed",
                                   sizeof("memory allocation failed") - 1);
    }
};

template<>
struct Impl<fmt::Debug, alloc::AllocError> : ImplBase<alloc::AllocError> {
    auto fmt(fmt::Formatter& formatter) const -> bool {
        return formatter.write_raw("AllocError", sizeof("AllocError") - 1);
    }
};

template<>
struct Impl<error::Error, alloc::AllocError> {};

} // namespace rstd
