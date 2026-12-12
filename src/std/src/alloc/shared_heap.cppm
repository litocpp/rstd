export module rstd:alloc.shared_heap;
import rstd.alloc;
import :alloc.shared_pool;
import :alloc.virtual_memory;
import :sync.mutex;
import :time;

using namespace rstd::prelude;

namespace rstd::alloc
{

class SharedPageAllocator {
    VirtualMemoryAllocator     upstream_;
    sync::Mutex<PageAllocator> pages_;

    static auto try_release(void* context, void* pointer, Layout layout) noexcept -> bool {
        [[unsafe]] {
            return static_cast<VirtualMemoryAllocator*>(context)->try_deallocate(pointer, layout);
        }
    }

    static auto try_discard(void* context, void* pointer, usize bytes) noexcept -> bool {
        [[unsafe]] {
            return static_cast<VirtualMemoryAllocator*>(context)->try_discard(pointer, bytes);
        }
    }

public:
    SharedPageAllocator(PageAllocatorOptions options, VirtualMemoryAllocator upstream)
        : upstream_(rstd::move(upstream)),
          pages_(options,
                 ::alloc::allocator_ref(upstream_),
                 ::alloc::allocator_ref(::alloc::GLOBAL),
                 PageAllocatorRelease { .context     = &upstream_,
                                        .try_release = try_release,
                                        .try_discard = VirtualMemoryAllocator::supports_discard()
                                                           ? try_discard
                                                           : nullptr }) {}

    auto page_size() const noexcept -> usize { return upstream_.page_size(); }

    auto lock_pages() const [[clang::lifetimebound]] -> sync::MutexGuard<PageAllocator> {
        return pages_.lock().unwrap_unchecked();
    }

    auto statistics() const -> PageAllocatorStatistics { return lock_pages()->statistics(); }
    auto snapshot() const -> PageAllocatorSnapshot { return lock_pages()->snapshot(); }

    auto trim(usize retain) const -> PageTrimReport { return lock_pages()->trim(retain); }
    auto purge(PagePurgeOptions options) const -> PagePurgeReport {
        return lock_pages()->purge(options);
    }
    auto maintain(PagePurgeOptions options) const -> PagePurgeReport {
        auto guard = pages_.try_lock();
        if (guard.is_err()) return { .supported = VirtualMemoryAllocator::supports_discard() };
        return guard.unwrap_unchecked()->maintain(
            time::Instant::now().duration_since_epoch().as_millis(), options);
    }
};

} // namespace rstd::alloc

namespace rstd
{

template<>
struct Impl<alloc::Allocator, alloc::SharedPageAllocator>
    : DefaultInImpl<alloc::Allocator, alloc::SharedPageAllocator> {
    auto allocate(alloc::Layout layout) const -> Result<alloc::Allocation, alloc::AllocError> {
        return this->self().lock_pages()->allocate(layout);
    }

    auto allocate_zeroed(alloc::Layout layout) const
        -> Result<alloc::Allocation, alloc::AllocError> {
        return this->self().lock_pages()->allocate_zeroed(layout);
    }

    [[unsafe]]
    void deallocate(void* pointer, alloc::Layout layout) const noexcept {
        [[unsafe]] { this->self().lock_pages()->deallocate(pointer, layout); }
    }

    [[unsafe]]
    auto grow(void* pointer, alloc::Layout old_layout, alloc::Layout new_layout) const
        -> Result<alloc::Allocation, alloc::AllocError> {
        [[unsafe]] { return this->self().lock_pages()->grow(pointer, old_layout, new_layout); }
    }

    [[unsafe]]
    auto grow_zeroed(void* pointer, alloc::Layout old_layout, alloc::Layout new_layout) const
        -> Result<alloc::Allocation, alloc::AllocError> {
        [[unsafe]] {
            return this->self().lock_pages()->grow_zeroed(pointer, old_layout, new_layout);
        }
    }

    [[unsafe]]
    auto shrink(void* pointer, alloc::Layout old_layout, alloc::Layout new_layout) const
        -> Result<alloc::Allocation, alloc::AllocError> {
        [[unsafe]] { return this->self().lock_pages()->shrink(pointer, old_layout, new_layout); }
    }
};

template<>
struct Impl<alloc::ThreadSafeAllocator, alloc::SharedPageAllocator> {};

} // namespace rstd

export namespace rstd::alloc
{

/// Owns the mappings shared by pools and arena allocators. Each derived allocator retains this domain.
class SharedHeap {
public:
    using SpanAllocator = ::alloc::sync::Arc<SharedPageAllocator>;

private:
    SpanAllocator pages_;

    explicit SharedHeap(SpanAllocator pages) noexcept: pages_(rstd::move(pages)) {}

public:
    SharedHeap(SharedHeap&&) noexcept                    = default;
    auto operator=(SharedHeap&&) noexcept -> SharedHeap& = default;

    static auto try_make(PageAllocatorOptions options = {}) -> Result<SharedHeap, AllocError> {
        VirtualMemoryAllocator source;
        options.page_size = source.page_size();
        if (! PageAllocator::valid_options(options)) return Err(AllocError {});
        auto pages = SpanAllocator::try_make(options, rstd::move(source));
        if (pages.is_err()) return Err(AllocError {});
        return Ok(SharedHeap(pages.unwrap_unchecked()));
    }

    auto clone() const -> SharedHeap { return SharedHeap(pages_.clone()); }

    /// Returns an owning allocator for spans, suitable as an arena upstream.
    auto allocator() const -> SpanAllocator { return pages_.clone(); }

    /// Empty-slab retention and optional per-thread caches are local to the new pool.
    auto try_make_pool(PoolOptions options, ThreadCacheOptions cache = {}) const
        -> Result<SharedPoolAllocator, AllocError> {
        return SharedPoolAllocator::try_make(options, allocator(), cache);
    }

    auto page_size() const noexcept -> usize { return pages_->page_size(); }

    /// Counts live spans and mappings. Query each pool for its live object and TLS counts.
    auto statistics() const -> PageAllocatorStatistics { return pages_->statistics(); }

    /// Inspects mapped ranges for an explicit diagnostic request.
    auto snapshot() const -> PageAllocatorSnapshot { return pages_->snapshot(); }

    /// Releases empty mappings after their span owners have returned all spans.
    auto trim(usize retain = {}) const -> PageTrimReport { return pages_->trim(retain); }

    /// Discards backing for returned pages while preserving their virtual addresses.
    auto purge(PagePurgeOptions options = {}) const -> PagePurgeReport {
        return pages_->purge(options);
    }

    /// Advances delayed page reclamation, skipping this pass if the heap is busy.
    auto maintain(PagePurgeOptions options = {}) const -> PagePurgeReport {
        return pages_->maintain(options);
    }
};

} // namespace rstd::alloc
