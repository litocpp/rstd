module;
#include <rstd/macro.hpp>
export module rstd.alloc:sync;
export import rstd.core;
export import :alloc;
export import :shared_cmp;

using rstd::alloc::AllocError;
using rstd::alloc::Allocator;
using rstd::alloc::Layout;
using rstd::mem::maybe_uninit::maybe_uninit_traits;
using rstd::mem::maybe_uninit::MaybeUninit;
using rstd::ptr_::non_null::NonNull;
using rstd::sync::atomic::Atomic;
using rstd::sync::atomic::Ordering;
namespace mtp = rstd::mtp;
using namespace rstd::prelude;

constexpr usize ARC_MAX_REFCOUNT = usize::MAX / usize(2);
constexpr usize ARC_WEAK_LOCK    = usize::MAX;

struct ArcHeader;
struct ArcAllocationOps {
    void (*release)(ArcHeader*) noexcept;
    ref<dyn<Allocator>> (*allocator)(ArcHeader*) noexcept;
    ArcHeader* (*allocator_owner)(ArcHeader*) noexcept;
    bool allocator_bound;
};
template<typename T, typename A>
struct ArcAllocatorAccess;

struct ArcHeader {
#ifdef NDEBUG
    static constexpr bool count_nothrow = true;
#else
    static constexpr bool count_nothrow = ! rstd::panic_::can_unwind;
#endif
    Atomic<usize>           strong { usize(1) };
    Atomic<usize>           weak { usize(1) };
    const ArcAllocationOps* allocation;

    void inc_strong() noexcept(count_nothrow) {
        [[maybe_unused]]
        auto old = strong.fetch_add(usize(1), rstd::sync::atomic::Ordering::Relaxed);
        debug_assert(old < ARC_MAX_REFCOUNT);
    }

    void inc_weak() noexcept(count_nothrow) {
        auto count = weak.load(Ordering::Relaxed);
        for (;;) {
            if (count == ARC_WEAK_LOCK) {
                rstd::hint::spin_loop();
                count = weak.load(Ordering::Relaxed);
            } else {
                debug_assert(count < ARC_MAX_REFCOUNT);
                if (weak.compare_exchange_weak(
                        count, count + usize(1), Ordering::Acquire, Ordering::Relaxed))
                    return;
            }
        }
    }

    bool is_unique() noexcept {
        auto implicit = usize(1);
        if (! weak.compare_exchange_strong(
                implicit, ARC_WEAK_LOCK, Ordering::Acquire, Ordering::Relaxed))
            return false;
        // Exclude both a concurrent downgrade and an upgrade from an outstanding Weak.
        const auto unique = strong.load(Ordering::Acquire) == usize(1);
        weak.store(usize(1), Ordering::Release);
        return unique;
    }

    bool try_inc_strong() noexcept(count_nothrow) {
        usize current = strong.load(rstd::sync::atomic::Ordering::Acquire);
        while (current != usize()) {
            debug_assert(current < ARC_MAX_REFCOUNT);
            if (strong.compare_exchange_weak(current,
                                             current + usize(1),
                                             rstd::sync::atomic::Ordering::AcqRel,
                                             rstd::sync::atomic::Ordering::Acquire)) {
                return true;
            }
        }
        return false;
    }
};

export namespace alloc::sync
{
template<typename T>
class Arc;

/// Keeps an Arc's allocator alive without keeping its value alive.
class ArcAllocator {
    ArcHeader* header_ {};

    template<typename>
    friend class Arc;
    template<typename T, typename A>
    friend struct ::ArcAllocatorAccess;

    explicit ArcAllocator(ArcHeader* header) noexcept: header_(header) {
        if (header_) {
            [[unsafe]] { header_->inc_weak(); }
        }
    }
    void reset() noexcept {
        auto* header = rstd::exchange(header_, nullptr);
        if (header) {
            [[unsafe]] {
                if (header->weak.fetch_sub(usize(1), rstd::sync::atomic::Ordering::AcqRel) ==
                    usize(1)) {
                    rstd::sync::atomic::fence(rstd::sync::atomic::Ordering::Acquire);
                    header->allocation->release(header);
                }
            }
        }
    }

public:
    ArcAllocator()                                       = default;
    ArcAllocator(const ArcAllocator&)                    = delete;
    auto operator=(const ArcAllocator&) -> ArcAllocator& = delete;
    ArcAllocator(ArcAllocator&& other) noexcept: header_(rstd::exchange(other.header_, nullptr)) {}
    auto operator=(ArcAllocator&& other) noexcept -> ArcAllocator& {
        if (this != &other) {
            reset();
            header_ = rstd::exchange(other.header_, nullptr);
        }
        return *this;
    }
    ~ArcAllocator() { reset(); }
    auto clone() const noexcept -> ArcAllocator { return ArcAllocator(header_); }
    auto as_ref() const noexcept [[clang::lifetimebound]] -> ref<dyn<Allocator>> {
        if (! header_) return ::alloc::allocator_ref(::alloc::GLOBAL);
        [[unsafe]] { return header_->allocation->allocator(header_); }
    }
    auto allocate(Layout layout) const -> Result<rstd::alloc::Allocation, rstd::alloc::AllocError> {
        return as_ref()->allocate(layout);
    }
    auto allocate_zeroed(Layout layout) const
        -> Result<rstd::alloc::Allocation, rstd::alloc::AllocError> {
        return as_ref()->allocate_zeroed(layout);
    }
    [[unsafe]]
    void deallocate(void* pointer, Layout layout) const noexcept {
        [[unsafe]] { as_ref()->deallocate(pointer, layout); }
    }
    [[unsafe]]
    auto grow(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<rstd::alloc::Allocation, rstd::alloc::AllocError> {
        [[unsafe]] { return as_ref()->grow(pointer, old_layout, new_layout); }
    }
    [[unsafe]]
    auto grow_zeroed(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<rstd::alloc::Allocation, rstd::alloc::AllocError> {
        [[unsafe]] { return as_ref()->grow_zeroed(pointer, old_layout, new_layout); }
    }
    [[unsafe]]
    auto shrink(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<rstd::alloc::Allocation, rstd::alloc::AllocError> {
        [[unsafe]] { return as_ref()->shrink(pointer, old_layout, new_layout); }
    }
};
} // namespace alloc::sync

struct ArcAllocationLayout {
    Layout layout;
    usize  value_offset;
    usize  allocator_offset;
};

template<typename T, typename A>
consteval auto arc_allocation_layout() -> Option<ArcAllocationLayout> {
    usize value_offset {};
    auto  checked = Layout::make<ArcHeader>().extend(Layout::make<T>(), value_offset);
    if (checked.is_none()) return None();
    auto  layout = checked->pad_to_align();
    usize allocator_offset {};
    if constexpr (! mtp::same_as<A, ::alloc::Global>) {
        auto extended = layout.extend(Layout::make<A>(), allocator_offset);
        if (extended.is_none()) return None();
        layout = extended->pad_to_align();
    }
    return Some(ArcAllocationLayout { layout, value_offset, allocator_offset });
}

template<typename T, typename A>
inline constexpr auto ARC_ALLOCATION_LAYOUT = arc_allocation_layout<T, A>();

constexpr auto arc_value_offset(usize alignment) noexcept -> usize {
    constexpr auto prefix = Layout::make<ArcHeader>().size().to_primitive();
    auto           mask   = alignment.to_primitive() - 1;
    return usize((prefix + mask) & ~mask);
}

template<typename T>
auto arc_header(mut_ptr<T> pointer) noexcept -> ArcHeader* {
    auto offset = [&] {
        if constexpr (mtp::DSTArray<T>) {
            constexpr auto offset = arc_value_offset(Layout::make<mtp::rm_ext<T>>().align());
            return offset;
        } else if constexpr (mtp::DST<T>) {
            [[unsafe]] { return arc_value_offset(pointer.metadata()->align); }
        } else {
            constexpr auto offset = arc_value_offset(Layout::make<T>().align());
            return offset;
        }
    }();
    [[unsafe]] {
        auto* value = reinterpret_cast<rstd::byte*>(pointer.as_raw_ptr());
        return rstd::launder(reinterpret_cast<ArcHeader*>(value - offset.to_primitive()));
    }
}

// The slice prefix precedes ArcHeader, so the value still locates the header at its usual offset.
template<typename T, typename A>
struct alignas(ArcHeader) alignas(typename mut_ptr<T>::storage_type) alignas(A) ArcSliceStorage {
    [[no_unique_address]]
    A      allocator;
    Layout layout;
};

template<typename T, typename A>
auto arc_slice_storage(ArcHeader* header) noexcept -> ArcSliceStorage<T, A>* {
    using Storage = ArcSliceStorage<T, A>;
    [[unsafe]] {
        auto* base = reinterpret_cast<rstd::byte*>(header) - sizeof(Storage);
        return rstd::launder(reinterpret_cast<Storage*>(base));
    }
}

template<typename T, typename A>
struct ArcAllocatorAccess {
    static auto stored(ArcHeader* header) noexcept -> A& {
        if constexpr (mtp::DSTArray<T>) {
            return arc_slice_storage<mtp::rm_ext<T>, A>(header)->allocator;
        } else {
            constexpr auto offset = ARC_ALLOCATION_LAYOUT<T, A>->allocator_offset;
            return *rstd::launder(reinterpret_cast<A*>(reinterpret_cast<rstd::byte*>(header) +
                                                       offset.to_primitive()));
        }
    }
    static auto allocator(ArcHeader* header) noexcept -> ref<dyn<Allocator>> {
        if constexpr (mtp::same_as<A, ::alloc::Global>)
            return ::alloc::allocator_ref(::alloc::GLOBAL);
        else if constexpr (mtp::same_as<A, ::alloc::sync::ArcAllocator>)
            return stored(header).as_ref();
        else
            return ::alloc::allocator_ref(stored(header));
    }
    static auto owner(ArcHeader* header) noexcept -> ArcHeader* {
        if constexpr (mtp::same_as<A, ::alloc::Global>)
            return nullptr;
        else if constexpr (mtp::same_as<A, ::alloc::sync::ArcAllocator>)
            return stored(header).header_;
        else
            return header;
    }
};

template<typename T, typename A>
void arc_release_allocation(ArcHeader* header) noexcept {
    constexpr auto allocation = *ARC_ALLOCATION_LAYOUT<T, A>;
    if constexpr (mtp::same_as<A, ::alloc::Global>) {
        rstd::destroy_at(header);
        rstd::as<Allocator>(::alloc::GLOBAL).deallocate(header, allocation.layout);
    } else {
        auto* stored    = rstd::launder(reinterpret_cast<A*>(
            reinterpret_cast<rstd::byte*>(header) + allocation.allocator_offset.to_primitive()));
        auto  allocator = rstd::move(*stored);
        rstd::destroy_at(stored);
        rstd::destroy_at(header);
        rstd::as<Allocator>(allocator).deallocate(header, allocation.layout);
    }
}

template<typename T, typename A>
void arc_release_slice(ArcHeader* header) noexcept {
    auto*      storage   = arc_slice_storage<T, A>(header);
    auto       allocator = rstd::move(storage->allocator);
    const auto layout    = storage->layout;
    rstd::destroy_at(header);
    rstd::destroy_at(storage);
    [[unsafe]] { rstd::as<Allocator>(allocator).deallocate(storage, layout); }
}

template<typename T, typename A>
auto arc_try_clone_slice_in(A allocator, slice<T> source) -> Result<mut_ptr<T[]>, AllocError> {
    static_assert(__is_nothrow_constructible(A, A&&), "allocator moves must not throw");
    using Storage                = ArcSliceStorage<T, A>;
    using Element                = typename mut_ptr<T>::storage_type;
    constexpr auto prefix        = Layout::make<Storage>();
    constexpr auto header_layout = Layout::make<ArcHeader>();
    auto           elements      = Layout::array<T>(source.len());
    if (! elements) return Err<AllocError, mut_ptr<T[]>>({});
    usize header_offset;
    auto  with_header = prefix.extend(header_layout, header_offset);
    if (! with_header) return Err<AllocError, mut_ptr<T[]>>({});
    usize data_offset;
    auto  combined = with_header->extend(*elements, data_offset);
    if (! combined) return Err<AllocError, mut_ptr<T[]>>({});
    const auto layout     = combined->pad_to_align();
    auto       allocation = rstd::as<Allocator>(allocator).allocate(layout);
    if (allocation.is_err()) return Err<AllocError, mut_ptr<T[]>>({});
    auto* base = static_cast<rstd::byte*>(allocation.unwrap_unchecked().pointer);
    rstd::construct_at(reinterpret_cast<Storage*>(base), rstd::move(allocator), layout);
    auto* header =
        rstd::construct_at(reinterpret_cast<ArcHeader*>(base + header_offset.to_primitive()));
    static constexpr ArcAllocationOps operations { &arc_release_slice<T, A>,
                                                   &ArcAllocatorAccess<T[], A>::allocator,
                                                   &ArcAllocatorAccess<T[], A>::owner,
                                                   false };
    header->allocation = &operations;
    struct Guard {
        ArcHeader* header;
        ~Guard() {
            if (header) arc_release_slice<T, A>(header);
        }
    } guard { header };
    auto* data = reinterpret_cast<Element*>(base + data_offset.to_primitive());
    [[unsafe]] { ::alloc::clone_slice_into(source, mut_ptr<T>::from_raw_parts(data)); }
    guard.header = nullptr;
    return Ok<mut_ptr<T[]>, AllocError>(mut_ptr<T[]>::from_raw_parts(data, source.len()));
}

template<typename T, bool AllocatorBound = false, typename A, typename F>
auto arc_try_allocate_value_with(A& allocator, F&& initialize) -> Result<mut_ptr<T>, AllocError> {
    static_assert(__is_nothrow_constructible(A, A&&), "allocator moves must not throw");
    if constexpr (ARC_ALLOCATION_LAYOUT<T, A>.is_none()) {
        return Err<AllocError, mut_ptr<T>>({});
    } else {
        constexpr auto allocation = *ARC_ALLOCATION_LAYOUT<T, A>;
        auto           result     = rstd::as<Allocator>(allocator).allocate(allocation.layout);
        if (result.is_err()) return Err<AllocError, mut_ptr<T>>({});

        auto* base   = static_cast<rstd::byte*>(result.unwrap_unchecked().pointer);
        auto* header = rstd::construct_at(reinterpret_cast<ArcHeader*>(base));
        static constexpr ArcAllocationOps operations { &arc_release_allocation<T, A>,
                                                       &ArcAllocatorAccess<T, A>::allocator,
                                                       &ArcAllocatorAccess<T, A>::owner,
                                                       AllocatorBound };
        header->allocation = &operations;
        if constexpr (! mtp::same_as<A, ::alloc::Global>) {
            rstd::construct_at(
                reinterpret_cast<A*>(base + allocation.allocator_offset.to_primitive()),
                rstd::move(allocator));
        }
        struct Guard {
            ArcHeader* header;
            ~Guard() {
                if (header) header->allocation->release(header);
            }
        } guard { header };
        auto* data = base + allocation.value_offset.to_primitive();
        initialize(reinterpret_cast<T*>(data), header->allocation->allocator(header));
        guard.header  = nullptr;
        using Storage = typename mut_ptr<T>::storage_type;
        return Ok<mut_ptr<T>, AllocError>(
            mut_ptr<T>::from_raw_parts(reinterpret_cast<Storage*>(data)));
    }
}

template<typename T, typename A, typename... Args>
auto arc_try_allocate_value_in(A allocator, Args&&... args) -> Result<mut_ptr<T>, AllocError> {
    return arc_try_allocate_value_with<T>(allocator, [&](T* value, ref<dyn<Allocator>>) {
        rstd::construct_at(value, rstd::forward<Args>(args)...);
    });
}

template<typename T>
void arc_deallocate(mut_ptr<T> pointer) noexcept {
    auto* header = arc_header(pointer);
    [[unsafe]] { header->allocation->release(header); }
}

template<typename T>
void arc_drop_weak(mut_ptr<T> pointer) noexcept {
    auto* header = arc_header(pointer);
    [[unsafe]] {
        if (header->weak.fetch_sub(usize(1), rstd::sync::atomic::Ordering::AcqRel) == usize(1)) {
            rstd::sync::atomic::fence(rstd::sync::atomic::Ordering::Acquire);
            arc_deallocate(pointer);
        }
    }
}

template<typename T>
void arc_drop_strong(mut_ptr<T> pointer) noexcept {
    auto* header = arc_header(pointer);
    [[unsafe]] {
        if (header->strong.fetch_sub(usize(1), rstd::sync::atomic::Ordering::AcqRel) == usize(1)) {
            rstd::sync::atomic::fence(rstd::sync::atomic::Ordering::Acquire);
            rstd::ptr_::drop_in_place(pointer);
            arc_drop_weak(pointer);
        }
    }
}

template<typename T>
struct ArcData {
    mut_ptr<T> pointer {};
};

namespace alloc::sync
{

/// A thread-safe reference-counting pointer, analogous to Rust's `Arc<T>`.
export template<typename T>
class Arc;

/// A non-owning weak reference to an `Arc` allocation.
export template<typename T>
class Weak;

/// An owning raw representation used for low-level interop.
export template<typename T>
class ArcRaw {
    mut_ptr<T> pointer {};

    friend class Arc<T>;
    constexpr explicit ArcRaw(mut_ptr<T> pointer) noexcept: pointer(pointer) {}

public:
    auto as_ptr() const noexcept -> mut_ptr<T> { return pointer; }

    auto into_ptr() noexcept -> mut_ptr<T> {
        auto result = pointer;
        pointer.reset();
        return result;
    }

    /// A non-null pointer must represent an unclaimed strong token for an Arc of this type.
    [[unsafe]]
    static auto from_ptr(mut_ptr<T> pointer) noexcept -> ArcRaw {
        return ArcRaw { pointer };
    }

    auto into_raw() noexcept -> voidp
        requires Impled<T, Sized>
    {
        return static_cast<voidp>(into_ptr().as_raw_ptr());
    }

    /// A non-null pointer must come from into_raw and still represent an unclaimed strong token.
    [[unsafe]]
    static auto from_raw(voidp pointer) noexcept -> ArcRaw
        requires Impled<T, Sized>
    {
        [[unsafe]] { return from_ptr(mut_ptr<T>::from_raw_parts(static_cast<T*>(pointer))); }
    }
};

/// A thread-safe reference-counting pointer, analogous to Rust's `Arc<T>`.
export template<typename T>
class [[safety::owner]] Arc : public Clone::Members<Arc<T>> {
    ArcData<T> self;

    template<typename>
    friend class Weak;

    template<typename>
    friend class Arc;

    template<typename A>
    static constexpr bool allocation_nothrow =
        mtp::same_as<A, ::alloc::Global> && ! rstd::panic_::can_unwind;

    constexpr explicit Arc(ArcData<T> data) noexcept: self(data) {}

    auto read_view() const noexcept [[clang::lifetimebound]] -> ref<T> {
        [[unsafe]] { return self.pointer.as_ref(); }
    }

    auto write_view() noexcept [[clang::lifetimebound]] -> mut_ref<T> {
        [[unsafe]] { return self.pointer.as_mut_ref(); }
    }

public:
    USE_TRAIT(Arc)
    RSTD_PARTIAL_EQ()

    using element_type = T;

    constexpr Arc(const Arc&)            = delete;
    constexpr Arc& operator=(const Arc&) = delete;

    constexpr Arc(Arc&& other) noexcept: self(rstd::exchange(other.self, {})) {}
    constexpr Arc& operator=(Arc&& other) noexcept {
        if (this != &other) {
            reset();
            self = rstd::exchange(other.self, {});
        }
        return *this;
    }

    ~Arc() { reset(); }

    auto clone() const noexcept(ArcHeader::count_nothrow) -> Arc {
        if (self.pointer != nullptr) {
            [[unsafe]] { arc_header(self.pointer)->inc_strong(); }
        }
        return Arc { self };
    }

    void reset() noexcept {
        if (self.pointer != nullptr) {
            arc_drop_strong(self.pointer);
            self.pointer.reset();
        }
    }

    template<typename A>
    static constexpr auto allocation_layout_in() -> Option<Layout>
        requires Impled<T, Sized>
    {
        if constexpr (ARC_ALLOCATION_LAYOUT<T, A>.is_none())
            return None();
        else {
            constexpr auto layout = ARC_ALLOCATION_LAYOUT<T, A>->layout;
            return Some(Layout(layout));
        }
    }

    /// The allocator must support concurrent operations and final release on another thread.
    template<typename A, typename... Args>
    static auto try_make_in(A allocator, Args&&... args) noexcept(
        allocation_nothrow<A> &&
        noexcept(rstd::construct_at(mtp::declval<T*>(), rstd::forward<Args>(args)...)))
        -> Result<Arc, AllocError>
        requires Impled<T, Sized> && Impled<A, Allocator, rstd::alloc::ThreadSafeAllocator>
    {
        auto result =
            arc_try_allocate_value_in<T>(rstd::move(allocator), rstd::forward<Args>(args)...);
        if (result.is_err()) return Err<AllocError, Arc>({});
        return Ok<Arc, AllocError>(Arc { ArcData<T> { .pointer = result.unwrap_unchecked() } });
    }

    /// Moves an rvalue allocator only after allocating the control block.
    /// The factory borrows the allocator at its final address in the control block.
    /// The borrow remains valid until the value is destroyed; it must not escape that lifetime.
    /// Values created this way cannot be extracted with try_unwrap.
    template<typename A, typename F>
    static auto try_make_in_with(A&& allocator, F factory) -> Result<Arc, AllocError>
        requires Impled<T, Sized> &&
                 Impled<mtp::rm_cvf<A>, Allocator, rstd::alloc::ThreadSafeAllocator> &&
                 __is_constructible
                 (mtp::rm_cvf<A>, A&&) &&
                     requires(ref<dyn<Allocator>> borrowed)
    {
        T(factory(borrowed));
    }
    {
        using StoredAllocator = mtp::rm_cvf<A>;
        auto make             = [&](StoredAllocator& owned) -> Result<Arc, AllocError> {
            auto result = arc_try_allocate_value_with<T, true>(
                owned, [&](T* value, ref<dyn<Allocator>> borrowed) {
                    rstd::construct_at(value, factory(borrowed));
                });
            if (result.is_err()) return Err<AllocError, Arc>({});
            return Ok<Arc, AllocError>(Arc { ArcData<T> { .pointer = result.unwrap_unchecked() } });
        };
        if constexpr (mtp::same_as<A, StoredAllocator>) {
            return make(allocator);
        } else {
            auto owned = StoredAllocator(rstd::forward<A>(allocator));
            return make(owned);
        }
    }

    template<typename A, typename F>
    static auto make_in_with(A&& allocator, F factory) -> Arc
        requires requires { try_make_in_with(rstd::forward<A>(allocator), rstd::move(factory)); }
    {
        auto result = try_make_in_with(rstd::forward<A>(allocator), rstd::move(factory));
        if (result.is_err()) rstd::panic { "Arc allocation failed" };
        return result.unwrap_unchecked();
    }

    auto allocator_owner() const noexcept -> ArcAllocator {
        if (self.pointer == nullptr) return {};
        auto* header = arc_header(self.pointer);
        return ArcAllocator(header->allocation->allocator_owner(header));
    }

    /// Constructs the concrete value at its final address before erasing its type.
    template<typename Concrete, typename A, typename... Args>
    static auto try_emplace_in(A&& allocator, Args&&... args) noexcept(
        allocation_nothrow<A> &&
        noexcept(rstd::construct_at(mtp::declval<Concrete*>(), rstd::forward<Args>(args)...)))
        -> Result<Arc, AllocError>
        requires(! Impled<T, Sized>) && Impled<A, Allocator, rstd::alloc::ThreadSafeAllocator> &&
                Impled<Concrete, Sized> && mtp::dyn_traits<T>::template
    Impled<Concrete>&& __is_constructible(Concrete, Args&&...) {
        auto result = arc_try_allocate_value_in<Concrete>(rstd::forward<A>(allocator),
                                                          rstd::forward<Args>(args)...);
        if (result.is_err()) return Err<AllocError, Arc>({});
        return Ok<Arc, AllocError>(
            Arc { ArcData<T> { .pointer = T::from_ptr(result.unwrap_unchecked().as_raw_ptr()) } });
    }

    /// Allocation failure leaves the input untouched.
    template<typename A, typename U>
    static auto try_make_in(A allocator, U&& value) noexcept(
        noexcept(try_emplace_in<mtp::rm_cvf<U>>(rstd::move(allocator), rstd::forward<U>(value))))
        -> Result<Arc, AllocError>
        requires Impled<A, Allocator, rstd::alloc::ThreadSafeAllocator> && (! Impled<T, Sized>) &&
                 Impled<mtp::rm_cvf<U>, Sized> && mtp::dyn_traits<T>::template
    Impled<mtp::rm_cvf<U>> {
        return try_emplace_in<mtp::rm_cvf<U>>(rstd::move(allocator), rstd::forward<U>(value));
    }

    template<typename A, typename... Args>
    static auto make_in(A allocator, Args&&... args) noexcept(
        ! rstd::panic_::can_unwind &&
        noexcept(try_make_in(rstd::move(allocator), rstd::forward<Args>(args)...))) -> Arc
        requires requires { try_make_in(rstd::move(allocator), rstd::forward<Args>(args)...); }
    {
        auto result = try_make_in(rstd::move(allocator), rstd::forward<Args>(args)...);
        if (result.is_err()) rstd::panic { "Arc allocation failed" };
        return result.unwrap_unchecked();
    }

    /// Clones a borrowed value into a new reference-counted allocation.
    template<typename A>
    static auto try_clone_from_ref_in(A allocator, const T& source) -> Result<Arc, AllocError>
        requires Impled<T, Sized, Clone> && Impled<A, Allocator, rstd::alloc::ThreadSafeAllocator>
    {
        auto result =
            arc_try_allocate_value_with<T>(allocator, [&](T* pointer, ref<dyn<Allocator>>) {
                [[unsafe]] { ::alloc::clone_value_into(source, pointer); }
            });
        if (result.is_err()) return Err<AllocError, Arc>({});
        return Ok<Arc, AllocError>(Arc { ArcData<T> { .pointer = result.unwrap_unchecked() } });
    }

    /// Clones a borrowed slice with its control block and elements in one allocation.
    template<typename A, typename U>
    static auto try_clone_from_ref_in(A allocator, ref<U> source) -> Result<Arc, AllocError>
        requires Impled<A, Allocator, rstd::alloc::ThreadSafeAllocator> && mtp::same_as<U, T> &&
                 mtp::DSTArray<U> && (! mtp::is_const<U>) && Impled<mtp::rm_ext<U>, Clone>
    {
        auto result = arc_try_clone_slice_in(rstd::move(allocator), source);
        if (result.is_err()) return Err<AllocError, Arc>({});
        return Ok<Arc, AllocError>(Arc { ArcData<T> { .pointer = result.unwrap_unchecked() } });
    }

    template<typename A, typename Source>
    static auto clone_from_ref_in(A allocator, const Source& source) -> Arc
        requires requires { try_clone_from_ref_in(rstd::move(allocator), source); }
    {
        auto result = try_clone_from_ref_in(rstd::move(allocator), source);
        if (result.is_err()) rstd::panic { "Arc allocation failed" };
        return result.unwrap_unchecked();
    }

    template<typename... Args>
    static auto try_make(Args&&... args) noexcept(noexcept(
        try_make_in(::alloc::Global {}, rstd::forward<Args>(args)...))) -> Result<Arc, AllocError>
        requires requires { try_make_in(::alloc::Global {}, rstd::forward<Args>(args)...); }
    {
        return try_make_in(::alloc::Global {}, rstd::forward<Args>(args)...);
    }

    template<typename... Args>
    static auto make(Args&&... args) noexcept(noexcept(make_in(::alloc::Global {},
                                                               rstd::forward<Args>(args)...)))
        -> Arc
        requires requires { try_make_in(::alloc::Global {}, rstd::forward<Args>(args)...); }
    {
        return make_in(::alloc::Global {}, rstd::forward<Args>(args)...);
    }

    template<typename A>
    static auto try_make_uninit_in(A allocator) -> Result<Arc<MaybeUninit<T>>, AllocError>
        requires Impled<T, Sized> && Impled<A, Allocator, rstd::alloc::ThreadSafeAllocator>
    {
        return Arc<MaybeUninit<T>>::try_make_in(rstd::move(allocator), MaybeUninit<T>::uninit());
    }

    template<typename A>
    static auto make_uninit_in(A allocator) -> Arc<MaybeUninit<T>>
        requires Impled<T, Sized> && Impled<A, Allocator, rstd::alloc::ThreadSafeAllocator>
    {
        return Arc<MaybeUninit<T>>::make_in(rstd::move(allocator), MaybeUninit<T>::uninit());
    }

    static auto make_uninit() -> Arc<MaybeUninit<T>>
        requires Impled<T, Sized>
    {
        return make_uninit_in(::alloc::Global {});
    }

    /// `raw` must hold an unclaimed strong token, or a null pointer.
    [[unsafe]]
    static auto from_raw(ArcRaw<T> raw) noexcept -> Arc {
        return Arc { ArcData<T> { .pointer = raw.into_ptr() } };
    }

    /// The pointer must come from this Arc type and remain protected by a strong owner.
    /// Adds one strong ownership token, which must be released or adopted with from_raw.
    [[unsafe]]
    static void increment_strong_count(mut_ptr<T> pointer) noexcept {
        [[unsafe]] { arc_header(pointer)->inc_strong(); }
    }

    /// Consumes one strong ownership token. The value may be destroyed by this call.
    [[unsafe]]
    static void decrement_strong_count(mut_ptr<T> pointer) noexcept {
        arc_drop_strong(pointer);
    }

    /// The pointer must remain protected by a strong owner throughout the query.
    [[unsafe]]
    static auto strong_count_from_raw(mut_ptr<T> pointer) noexcept -> usize {
        [[unsafe]] {
            return arc_header(pointer)->strong.load(rstd::sync::atomic::Ordering::Acquire);
        }
    }

    /// Borrows a live Arc pointer and retains its allocator without retaining its value.
    [[unsafe]]
    static auto allocator_owner_from_raw(mut_ptr<T> pointer) noexcept -> ArcAllocator {
        auto* header = arc_header(pointer);
        [[unsafe]] { return ArcAllocator(header->allocation->allocator_owner(header)); }
    }

    /// The payload must be initialized and all shared owners must honor its new type.
    [[unsafe, safety::consumes]]
    auto assume_init()
        requires(! mtp::same_as<typename maybe_uninit_traits<T>::value_type, void>)
    {
        using Value  = maybe_uninit_traits<T>::value_type;
        auto owner   = rstd::move(*this);
        auto pointer = owner.self.pointer.template cast<Value>();
        owner.self.pointer.reset();
        return Arc<Value> { ArcData<Value> { .pointer = pointer } };
    }

    [[safety::borrow(shared)]]
    auto deref() const noexcept [[clang::lifetimebound]] -> ref<T> {
        return read_view();
    }

    explicit operator bool() const noexcept { return self.pointer != nullptr; }

    usize strong_count() const noexcept {
        return self.pointer != nullptr
                   ? arc_header(self.pointer)->strong.load(rstd::sync::atomic::Ordering::Acquire)
                   : usize();
    }

    usize weak_count() const noexcept {
        if (self.pointer == nullptr) return usize();
        auto* header = arc_header(self.pointer);
        auto  weak   = header->weak.load(rstd::sync::atomic::Ordering::Acquire);
        if (weak == ARC_WEAK_LOCK) return usize();
        auto strong = header->strong.load(rstd::sync::atomic::Ordering::Acquire);
        if (strong == usize()) return weak;
        return weak > usize() ? weak - usize(1) : usize();
    }

    auto downgrade() const noexcept -> Weak<T>;

    /// Raw interop pointer. Access to the value must obey the shared ownership contract.
    auto as_ptr() const noexcept -> mut_ptr<T> {
        if (self.pointer == nullptr) [[unlikely]] {
            rstd::panic { "Arc::as_ptr called on an empty Arc" };
        }
        return self.pointer;
    }

    static bool ptr_eq(const Arc& left, const Arc& right) noexcept {
        return left.self.pointer.as_raw_ptr() == right.self.pointer.as_raw_ptr();
    }

    static bool is_unique(const Arc& arc) noexcept {
        return arc.self.pointer != nullptr && arc_header(arc.self.pointer)->is_unique();
    }

    /// Exclusively borrows the value if this is its sole strong owner and there are no weak owners.
    [[safety::borrow(exclusive)]]
    auto get_mut() & noexcept [[clang::lifetimebound]] -> Option<mut_ref<T>> {
        if (is_unique(*this)) return Some(write_view());
        return None();
    }

    [[safety::consumes]]
    auto try_unwrap() -> Result<T, Arc>
        requires Impled<T, Sized>
    {
        auto owner = rstd::move(*this);
        if (owner.self.pointer != nullptr) {
            auto* header = arc_header(owner.self.pointer);
            if (header->allocation->allocator_bound) return Err(rstd::move(owner));
            usize expected(rstd::size_t(1));
            if (header->strong.compare_exchange_strong(expected,
                                                       usize(),
                                                       rstd::sync::atomic::Ordering::Relaxed,
                                                       rstd::sync::atomic::Ordering::Relaxed)) {
                rstd::sync::atomic::fence(rstd::sync::atomic::Ordering::Acquire);
                auto pointer = owner.self.pointer;
                owner.self.pointer.reset();
                T value = rstd::move(*pointer);
                rstd::ptr_::drop_in_place(pointer);
                arc_drop_weak(pointer);
                return Ok(rstd::move(value));
            }
        }
        return Err(rstd::move(owner));
    }

    [[safety::consumes]]
    auto into_raw() noexcept -> ArcRaw<T> {
        auto owner   = rstd::move(*this);
        auto pointer = owner.self.pointer;
        owner.self.pointer.reset();
        return ArcRaw<T> { pointer };
    }
};

/// A non-owning weak reference to an `Arc` allocation.
export template<typename T>
class Weak : public Clone::Members<Weak<T>> {
    ArcData<T> self;

    template<typename, typename>
    friend struct rstd::Impl;
    friend class Arc<T>;

    constexpr explicit Weak(ArcData<T> data) noexcept: self(data) {}

public:
    using element_type = T;

    constexpr Weak(const Weak&)            = delete;
    constexpr Weak& operator=(const Weak&) = delete;

    constexpr Weak(Weak&& other) noexcept: self(rstd::exchange(other.self, {})) {}
    constexpr Weak& operator=(Weak&& other) noexcept {
        if (this != &other) {
            reset();
            self = rstd::exchange(other.self, {});
        }
        return *this;
    }

    ~Weak() { reset(); }

    auto clone() const noexcept(ArcHeader::count_nothrow) -> Weak {
        if (self.pointer != nullptr) arc_header(self.pointer)->inc_weak();
        return Weak { self };
    }

    static constexpr auto make() noexcept -> Weak { return Weak { ArcData<T> {} }; }

    void reset() noexcept {
        if (self.pointer != nullptr) {
            arc_drop_weak(self.pointer);
            self.pointer.reset();
        }
    }

    auto upgrade() const noexcept -> Arc<T> {
        if (self.pointer != nullptr && arc_header(self.pointer)->try_inc_strong()) {
            return Arc<T> { self };
        }
        return Arc<T> { ArcData<T> {} };
    }

    auto strong_count() const noexcept -> usize {
        return self.pointer != nullptr
                   ? arc_header(self.pointer)->strong.load(rstd::sync::atomic::Ordering::Acquire)
                   : usize();
    }

    auto weak_count() const noexcept -> usize {
        return self.pointer != nullptr
                   ? arc_header(self.pointer)->weak.load(rstd::sync::atomic::Ordering::Acquire)
                   : usize();
    }

    bool expired() const noexcept { return strong_count() == usize(); }

    auto as_ptr() const noexcept -> mut_ptr<T> { return self.pointer; }
};

template<typename T>
auto Arc<T>::downgrade() const noexcept -> Weak<T> {
    Weak<T> result { self };
    if (self.pointer != nullptr) arc_header(self.pointer)->inc_weak();
    return result;
}

} // namespace alloc::sync

namespace rstd
{

template<>
struct Impl<fmt::Display, ::alloc::sync::Arc<dyn<error::Error>>>
    : ImplBase<::alloc::sync::Arc<dyn<error::Error>>> {
    auto fmt(fmt::Formatter& formatter) const -> bool {
        auto value = this->self().deref();
        return as<fmt::Display>(value).fmt(formatter);
    }
};
template<>
struct Impl<fmt::Debug, ::alloc::sync::Arc<dyn<error::Error>>>
    : ImplBase<::alloc::sync::Arc<dyn<error::Error>>> {
    auto fmt(fmt::Formatter& formatter) const -> bool {
        auto value = this->self().deref();
        return as<fmt::Debug>(value).fmt(formatter);
    }
};
template<>
struct Impl<error::Error, ::alloc::sync::Arc<dyn<error::Error>>>
    : ImplBase<::alloc::sync::Arc<dyn<error::Error>>> {
    auto source() const noexcept -> Option<error::ErrorRef> {
        auto value = this->self().deref();
        return value->source();
    }
};

template<typename T>
    requires Impled<T, fmt::Display, Sized>
struct Impl<fmt::Display, ::alloc::sync::Arc<T>> : ImplBase<::alloc::sync::Arc<T>> {
    auto fmt(fmt::Formatter& formatter) const -> bool {
        const T& value = *this->self();
        return as<fmt::Display>(value).fmt(formatter);
    }
};

template<typename T>
    requires Impled<T, fmt::Debug, Sized>
struct Impl<fmt::Debug, ::alloc::sync::Arc<T>> : ImplBase<::alloc::sync::Arc<T>> {
    auto fmt(fmt::Formatter& formatter) const -> bool {
        const T& value = *this->self();
        return as<fmt::Debug>(value).fmt(formatter);
    }
};

template<typename T>
    requires Impled<T, error::Error, Sized>
struct Impl<error::Error, ::alloc::sync::Arc<T>> : ImplBase<::alloc::sync::Arc<T>> {
    auto source() const noexcept -> Option<error::ErrorRef> {
        const T& value = *this->self();
        return as<error::Error>(value).source();
    }
};

template<typename T>
    requires SharedValueComparable<T>
struct Impl<cmp::PartialEq<::alloc::sync::Arc<T>>, ::alloc::sync::Arc<T>>
    : SharedOwnerPartialEq<::alloc::sync::Arc<T>, T> {};

template<typename T>
    requires Impled<SharedValue<T>, cmp::Eq>
struct Impl<cmp::Eq, ::alloc::sync::Arc<T>> {};

template<typename T>
struct Impl<ops::Deref, ::alloc::sync::Arc<T>> : ImplBase<::alloc::sync::Arc<T>> {
    using Target = T;

    auto deref() const noexcept -> ref<Target> { return this->self().deref(); }
};

} // namespace rstd

namespace rstd
{
template<AllocatorPointee A>
struct Impl<alloc::Allocator, ::alloc::sync::Arc<A>> : ForwardAllocatorImpl<::alloc::sync::Arc<A>> {
};
template<AllocatorPointee A>
struct Impl<alloc::AllocatorClone, ::alloc::sync::Arc<A>> {};
template<typename A>
    requires Impled<A, alloc::ThreadSafeAllocator>
struct Impl<alloc::ThreadSafeAllocator, ::alloc::sync::Arc<A>> {};
} // namespace rstd

export namespace alloc::sync
{
/// Erases the allocator type only after checking concurrent operation and cross-thread release.
class SharedAllocator {
    Option<Arc<rstd::dyn<rstd::alloc::Allocator>>> owner_;
    explicit SharedAllocator(Arc<rstd::dyn<rstd::alloc::Allocator>> owner)
        : owner_(Some(rstd::move(owner))) {}

public:
    SharedAllocator()                                              = default;
    SharedAllocator(const SharedAllocator&)                        = delete;
    auto operator=(const SharedAllocator&) -> SharedAllocator&     = delete;
    SharedAllocator(SharedAllocator&&) noexcept                    = default;
    auto operator=(SharedAllocator&&) noexcept -> SharedAllocator& = default;

    template<typename A>
        requires rstd::Impled<A, rstd::alloc::Allocator, rstd::alloc::ThreadSafeAllocator>
    static auto try_make(A allocator) -> Result<SharedAllocator, rstd::alloc::AllocError> {
        return try_make_in(::alloc::Global {}, rstd::move(allocator));
    }
    template<typename C, typename A>
        requires rstd::Impled<C, Allocator, rstd::alloc::ThreadSafeAllocator> &&
                 rstd::Impled<A, Allocator, rstd::alloc::ThreadSafeAllocator>
    static auto try_make_in(C control_allocator, A allocator)
        -> Result<SharedAllocator, rstd::alloc::AllocError> {
        auto owner = Arc<rstd::dyn<Allocator>>::try_make_in(rstd::move(control_allocator),
                                                            rstd::move(allocator));
        if (owner.is_err()) return Err(rstd::alloc::AllocError {});
        return Ok(SharedAllocator(owner.unwrap_unchecked()));
    }
    template<typename A>
        requires rstd::Impled<A, rstd::alloc::Allocator, rstd::alloc::ThreadSafeAllocator>
    static auto make(A allocator) -> SharedAllocator {
        auto result = try_make(rstd::move(allocator));
        if (result.is_err()) rstd::panic { "shared allocator allocation failed" };
        return result.unwrap_unchecked();
    }
    auto clone() const -> SharedAllocator {
        return owner_.is_some() ? SharedAllocator(owner_->clone()) : SharedAllocator {};
    }
    auto as_ref() const noexcept [[clang::lifetimebound]]
    -> ref<rstd::dyn<rstd::alloc::Allocator>> {
        return owner_.is_some() ? owner_->deref() : ::alloc::allocator_ref(::alloc::GLOBAL);
    }
    auto allocate(Layout layout) const -> Result<rstd::alloc::Allocation, rstd::alloc::AllocError> {
        return as_ref()->allocate(layout);
    }
    auto allocate_zeroed(Layout layout) const
        -> Result<rstd::alloc::Allocation, rstd::alloc::AllocError> {
        return as_ref()->allocate_zeroed(layout);
    }
    [[unsafe]]
    auto deallocate(void* pointer, Layout layout) const noexcept -> void {
        [[unsafe]] { return as_ref()->deallocate(pointer, layout); }
    }
    [[unsafe]]
    auto grow(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<rstd::alloc::Allocation, rstd::alloc::AllocError> {
        [[unsafe]] { return as_ref()->grow(pointer, old_layout, new_layout); }
    }
    [[unsafe]]
    auto grow_zeroed(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<rstd::alloc::Allocation, rstd::alloc::AllocError> {
        [[unsafe]] { return as_ref()->grow_zeroed(pointer, old_layout, new_layout); }
    }
    [[unsafe]]
    auto shrink(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<rstd::alloc::Allocation, rstd::alloc::AllocError> {
        [[unsafe]] { return as_ref()->shrink(pointer, old_layout, new_layout); }
    }
};
} // namespace alloc::sync
template<>
struct rstd::Impl<rstd::alloc::AllocatorClone, ::alloc::sync::SharedAllocator> {};
template<>
struct rstd::Impl<rstd::alloc::ThreadSafeAllocator, ::alloc::sync::SharedAllocator> {};

template<>
struct rstd::Impl<rstd::clone::Clone, ::alloc::sync::SharedAllocator>
    : rstd::ImplBase<::alloc::sync::SharedAllocator> {
    auto clone() const -> ::alloc::sync::SharedAllocator { return this->self().clone(); }
};

template<>
struct rstd::Impl<rstd::alloc::AllocatorClone, ::alloc::sync::ArcAllocator> {};
template<>
struct rstd::Impl<rstd::alloc::ThreadSafeAllocator, ::alloc::sync::ArcAllocator> {};
template<>
struct rstd::Impl<rstd::clone::Clone, ::alloc::sync::ArcAllocator>
    : rstd::ImplBase<::alloc::sync::ArcAllocator> {
    auto clone() const -> ::alloc::sync::ArcAllocator { return this->self().clone(); }
};
