module;
#include <new>
#include <rstd/macro.hpp>
#include <rstd/runtime.h>

export module rstd.alloc:alloc;
export import rstd.core;

using namespace rstd::prelude;
using rstd::mut_ptr;
using rstd::alloc::Allocator;
using rstd::alloc::AllocError;
using rstd::alloc::Allocation;
using rstd::alloc::Layout;
using rstd::ptr_::non_null::NonNull;
using rstd::result::Result;

namespace alloc
{

/// Allocates memory with the given layout using the global allocator.
/// \param layout The memory layout describing size and alignment requirements.
/// \return A mutable pointer to the allocated memory.
export auto alloc(Layout layout) noexcept -> void* {
    return __rstd_alloc(layout.size().to_primitive(), layout.align().to_primitive());
}

/// Deallocates memory previously allocated with the given layout.
/// \param ptr A live allocation from this allocator, or null.
/// \param layout The layout that was used to allocate the memory.
export [[unsafe]]
void dealloc(void* ptr, Layout layout) noexcept {
    [[unsafe]] { __rstd_dealloc(ptr, layout.size().to_primitive(), layout.align().to_primitive()); }
}

/// Reallocates memory to a new size, preserving existing data up to the minimum of old and new sizes.
/// \param ptr A live allocation from this allocator, or null.
/// \param layout The layout that was used for the original allocation.
/// \param new_size The desired new size in bytes.
/// \return A mutable pointer to the reallocated memory.
export [[unsafe]]
auto realloc(void* ptr, Layout layout, usize new_size) noexcept -> void* {
    [[unsafe]] {
        return __rstd_realloc(ptr,
                              layout.size().to_primitive(),
                              layout.align().to_primitive(),
                              new_size.to_primitive());
    }
}

/// Allocates zero-initialized memory with the given layout.
/// \param layout The memory layout describing size and alignment requirements.
/// \return A mutable pointer to the zero-initialized allocated memory.
export auto alloc_zeroed(Layout layout) noexcept -> void* {
    return __rstd_alloc_zeroed(layout.size().to_primitive(), layout.align().to_primitive());
}

/// Panics on memory allocation failure.
/// \param layout The layout of the allocation that failed.
export [[gnu::cold]] [[noreturn]]
void handle_alloc_error(Layout                layout,
                        rstd::source_location loc =
                            rstd::source_location::current()) noexcept(! rstd::panic_::can_unwind) {
    rstd::panic_message("memory allocation failed", loc);
}

struct RawAllocationGuard {
    void*  pointer;
    Layout layout;
    ~RawAllocationGuard() {
        if (pointer != nullptr) {
            [[unsafe]] { ::alloc::dealloc(pointer, layout); }
        }
    }
};

/// Initializes storage with a clone of the borrowed value.
template<typename T>
[[unsafe]]
void clone_value_into(const rstd::mtp::rm_const<T>& source, T* destination) {
    auto* storage = const_cast<void*>(static_cast<const void*>(destination));
    [[unsafe]] { ::new (storage) T(as<Clone>(source).clone()); }
}

/// Clones into suitably aligned, non-overlapping uninitialized storage.
/// On failure, destroys the initialized prefix during unwinding.
template<typename T>
[[unsafe]]
void clone_slice_into(slice<T> source, mut_ptr<T> destination) {
    if (source.is_empty()) return;
    if constexpr (Impled<T, Copy>) {
        [[unsafe]] {
            rstd::ptr_::copy_nonoverlapping(
                ptr<T>::from_raw_parts(source.as_raw_ptr()), destination, source.len());
        }
    } else {
        struct Guard {
            mut_ptr<T> destination;
            usize      initialized {};
            ~Guard() {
                [[unsafe]] {
                    rstd::ptr_::drop_in_place(destination.template cast_array<T>(initialized));
                }
            }
        } guard { destination };
        for (const auto& element : source) {
            [[unsafe]] {
                ::alloc::clone_value_into(element, destination.add(guard.initialized).as_raw_ptr());
            }
            ++guard.initialized;
        }
        guard.initialized = {};
    }
}

/// Allocates byte storage globally and constructs one T. The caller owns the returned object.
/// Construction failure releases the storage; allocation failure invokes handle_alloc_error.
/// Pair with raw_delete using the exact allocated type, not delete or delete[].
export template<typename T, typename... Args>
    requires(! rstd::mtp::is_array<T>) && rstd::mtp::same_as<T, rstd::mtp::rm_cvf<T>> &&
            requires(T* pointer, Args&&... args) {
                rstd::construct_at(pointer, rstd::forward<Args>(args)...);
            }
auto raw_new(Args&&... args) noexcept(noexcept(rstd::construct_at(static_cast<T*>(nullptr),
                                                                  rstd::forward<Args>(args)...)))
    -> T* {
    auto  layout  = Layout::from_size_align_unchecked(usize(sizeof(T)), usize(alignof(T)));
    auto* storage = ::alloc::alloc(layout);
    if (storage == nullptr) handle_alloc_error(layout);
    RawAllocationGuard guard { storage, layout };
    [[unsafe]] {
        auto* value   = rstd::construct_at(static_cast<T*>(storage), rstd::forward<Args>(args)...);
        guard.pointer = nullptr;
        return value;
    }
}

/// Destroys one raw_new object and releases its storage, including when destruction throws.
/// Null is accepted. The pointer must retain the exact allocated type and allocation address.
export template<typename T>
    requires(! rstd::mtp::is_array<T>) && (! rstd::mtp::is_void<T>)
[[unsafe]]
void raw_delete(T* pointer) noexcept(rstd::mtp::noex_drop_v<T>) {
    if (pointer == nullptr) return;
    auto layout = Layout::from_size_align_unchecked(usize(sizeof(T)), usize(alignof(T)));
    [[unsafe]] {
        RawAllocationGuard guard { const_cast<rstd::mtp::rm_const<T>*>(pointer), layout };
        rstd::destroy_at(pointer);
    }
}

// Forward declaration of the global memory allocator.
export struct Global;

} // namespace alloc

namespace alloc_ = alloc;

// Keep this implementation before Global so the default operations dispatch
// through impl_() without constructing the trait object.
template<>
struct rstd::Impl<rstd::alloc::Allocator, alloc_::Global> : ImplBase<alloc_::Global> {
    auto allocate(Layout layout) const noexcept -> Result<Allocation, AllocError> {
        if (layout.size() == usize()) return Ok(Allocation { layout.dangling(), layout.size() });
        auto p = ::alloc::alloc(layout);
        if (p == nullptr) return Err(AllocError {});
        return Ok(Allocation { p, layout.size() });
    }

    auto allocate_zeroed(Layout layout) const noexcept -> Result<Allocation, AllocError> {
        if (layout.size() == usize()) return Ok(Allocation { layout.dangling(), layout.size() });
        auto p = ::alloc::alloc_zeroed(layout);
        if (p == nullptr) return Err(AllocError {});
        return Ok(Allocation { p, layout.size() });
    }

    [[unsafe]]
    void deallocate(void* ptr, Layout layout) const noexcept {
        if (layout.size() != usize()) {
            [[unsafe]] { ::alloc::dealloc(ptr, layout); }
        }
    }

private:
    [[unsafe]]
    auto resize(void* pointer, Layout old_layout, Layout new_layout) const
        noexcept(! rstd::panic_::can_unwind) -> Result<Allocation, AllocError> {
        if (old_layout.size() == usize()) return allocate(new_layout);
        if (new_layout.size() == usize()) {
            [[unsafe]] { deallocate(pointer, old_layout); }
            return Ok(Allocation { new_layout.dangling(), new_layout.size() });
        }
        if (old_layout.align() != new_layout.align()) {
            [[unsafe]] {
                return trait_view<Allocator>(this->self())
                    .resize(pointer, old_layout, new_layout, false);
            }
        }
        if (old_layout.size() == new_layout.size())
            return Ok(Allocation { pointer, new_layout.size() });
        void* replacement;
        [[unsafe]] { replacement = ::alloc::realloc(pointer, old_layout, new_layout.size()); }
        if (replacement == nullptr) return Err(AllocError {});
        return Ok(Allocation { replacement, new_layout.size() });
    }

public:
    [[unsafe]]
    auto grow(void* pointer, Layout old_layout, Layout new_layout) const
        noexcept(! rstd::panic_::can_unwind) -> Result<Allocation, AllocError> {
        debug_assert(new_layout.size() >= old_layout.size());
        [[unsafe]] { return resize(pointer, old_layout, new_layout); }
    }

    [[unsafe]]
    auto grow_zeroed(void* pointer, Layout old_layout, Layout new_layout) const
        noexcept(! rstd::panic_::can_unwind) -> Result<Allocation, AllocError> {
        [[unsafe]] {
            auto result = grow(pointer, old_layout, new_layout);
            if (result.is_ok() && new_layout.size() > old_layout.size()) {
                auto tail =
                    static_cast<rstd::byte*>(result->pointer) + old_layout.size().to_primitive();
                rstd::mem::memset(tail, u8(), new_layout.size() - old_layout.size());
            }
            return result;
        }
    }

    [[unsafe]]
    auto shrink(void* pointer, Layout old_layout, Layout new_layout) const
        noexcept(! rstd::panic_::can_unwind) -> Result<Allocation, AllocError> {
        debug_assert(new_layout.size() <= old_layout.size());
        [[unsafe]] { return resize(pointer, old_layout, new_layout); }
    }
};

namespace alloc
{

/// The global memory allocator, implementing the `Allocator` trait.
export struct Global {};

/// The singleton instance of the global allocator.
export Global GLOBAL {};

/// Borrows an allocator through its runtime trait interface.
export template<typename A>
    requires rstd::Impled<A, Allocator>
auto allocator_ref(A& allocator [[clang::lifetimebound]]) noexcept -> ref<dyn<Allocator>> {
    return dyn<Allocator>::from_ref(allocator).as_ref();
}

} // namespace alloc

namespace rstd
{
template<typename A>
concept AllocatorPointee = Impled<A, alloc::Allocator> || mtp::same_as<A, dyn<alloc::Allocator>>;

template<typename Pointer>
struct ForwardAllocatorImpl : ImplBase<Pointer> {
private:
    decltype(auto) allocator() const {
        auto target = this->self().deref();
        if constexpr (mtp::same_as<decltype(target), ref<dyn<alloc::Allocator>>>) {
            return typename decltype(target)::delegate_t(*target);
        } else {
            return as<alloc::Allocator>(*target);
        }
    }

public:
    auto allocate(Layout layout) const -> Result<Allocation, AllocError> {
        return allocator().allocate(layout);
    }

    auto allocate_zeroed(Layout layout) const -> Result<Allocation, AllocError> {
        return allocator().allocate_zeroed(layout);
    }

    [[unsafe]]
    void deallocate(void* ptr, Layout layout) const noexcept {
        [[unsafe]] { allocator().deallocate(ptr, layout); }
    }

    [[unsafe]]
    auto grow(void* ptr, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        [[unsafe]] { return allocator().grow(ptr, old_layout, new_layout); }
    }

    [[unsafe]]
    auto grow_zeroed(void* ptr, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        [[unsafe]] { return allocator().grow_zeroed(ptr, old_layout, new_layout); }
    }

    [[unsafe]]
    auto shrink(void* ptr, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        [[unsafe]] { return allocator().shrink(ptr, old_layout, new_layout); }
    }
};

/// The pointee must outlive the borrowed allocator and its allocations.
template<AllocatorPointee A>
struct Impl<alloc::Allocator, ref<A>> : ForwardAllocatorImpl<ref<A>> {};
template<AllocatorPointee A>
struct Impl<alloc::AllocatorClone, ref<A>> {};
} // namespace rstd

template<>
struct rstd::Impl<rstd::alloc::AllocatorClone, ::alloc::Global> {};
template<>
struct rstd::Impl<rstd::alloc::ThreadSafeAllocator, ::alloc::Global> {};

export namespace rstd::alloc
{
template<typename A>
concept CloneableAllocator = Impled<A, Allocator, AllocatorClone> &&
                             (Impled<A, clone::Clone> || requires(const A& a) { A(a); });

template<typename A>
    requires CloneableAllocator<A>
inline constexpr bool clone_allocator_nothrow = [] {
    if constexpr (mtp::same_as<A, ::alloc::Global>)
        return true;
    else if constexpr (Impled<A, clone::Clone>)
        return noexcept(A(as<clone::Clone>(mtp::declval<const A&>()).clone()));
    else
        return noexcept(A(mtp::declval<const A&>()));
}();

template<typename A>
    requires CloneableAllocator<A>
auto clone_allocator(const A& allocator) noexcept(clone_allocator_nothrow<A>) -> A {
    if constexpr (mtp::same_as<A, ::alloc::Global>)
        return allocator;
    else if constexpr (Impled<A, clone::Clone>)
        return as<clone::Clone>(allocator).clone();
    else
        return A(allocator);
}
} // namespace rstd::alloc
