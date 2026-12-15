module;
#include <rstd/macro.hpp>
export module rstd:alloc.shared_pool;
import rstd.alloc;
import :sync.mutex;
using namespace rstd::prelude;

namespace rstd::alloc
{
/// Per-thread cache limits. A zero byte capacity disables caching.
export struct ThreadCacheOptions {
    usize capacity_bytes {};
    usize max_block_bytes { 4096 };
};

constinit sync::atomic::Atomic<u64> last_pool_cache_domain;

auto next_pool_cache_domain() noexcept -> u64 {
    constexpr auto relaxed  = sync::atomic::Ordering::Relaxed;
    auto           previous = last_pool_cache_domain.load(relaxed);
    for (;;) {
        auto next = previous.checked_add(u64(1));
        if (next.is_none()) rstd::panic { "shared pool cache domain exhausted" };
        if (last_pool_cache_domain.compare_exchange_weak(previous, *next, relaxed, relaxed))
            return *next;
    }
}

struct SharedPoolState {
    const ThreadCacheOptions       cache;
    const u64                      cache_domain;
    PoolAllocator::CacheAccounting accounting;
    rstd::sync::Mutex<empty>       mutex;
    PoolAllocator                  pool;

    SharedPoolState(PoolOptions options, ThreadCacheOptions cache, ref<dyn<Allocator>> upstream)
        : cache(cache),
          cache_domain(cache.capacity_bytes == usize() ? u64() : next_pool_cache_domain()),
          pool(options, upstream, cache.capacity_bytes == usize() ? nullptr : &accounting) {}

    auto pool_state() const noexcept -> const SharedPoolState* { return this; }

    auto cacheable(PoolSizeClass size_class) const noexcept -> bool {
        return size_class.capacity <= cache.max_block_bytes &&
               PoolAllocator::cache_block_bytes(size_class) <= cache.capacity_bytes;
    }
};

struct SharedPoolStateAccess {
    template<typename Self, typename = void>
    struct Api {
        using Trait = SharedPoolStateAccess;

        auto pool_state() const noexcept -> const SharedPoolState* { return trait_call<0>(this); }
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::pool_state>;
};

template<typename A>
struct OwnedSharedPoolState {
    RSTD_ATTR_NO_UNIQUE_ADDRESS A upstream;
    SharedPoolState               state;

    OwnedSharedPoolState(PoolOptions options, ThreadCacheOptions cache, A&& source)
        : upstream(rstd::move(source)), state(options, cache, ::alloc::allocator_ref(upstream)) {}

    auto pool_state() const noexcept -> const SharedPoolState* { return &state; }
};

using SharedPoolOwner = ::alloc::sync::Arc<dyn<SharedPoolStateAccess>>;

constexpr usize POOL_CACHE_BATCH { 8 };
constexpr usize POOL_CACHE_BIN_LIMIT { 16 };

struct PoolCacheEntry {
    u64                      domain;
    const SharedPoolState*   state {};
    Option<SharedPoolOwner>  owner;
    PoolAllocator::CacheList bins[PoolAllocator::MAX_CLASSES];
    usize                    bytes {};

    void pin(const SharedPoolState* pool, const SharedPoolOwner& source) noexcept {
        if (state) return;
        owner = Some(source.clone());
        state = pool;
    }

    void unpin_empty() noexcept {
        if (bytes != usize()) return;
        state    = nullptr;
        auto pin = owner.take();
    }

    /// The pool lock must be held.
    [[unsafe]]
    void return_blocks() noexcept {
        [[unsafe]] {
            for (auto& bin : bins) state->pool.flush_cache(bin);
        }
        bytes = {};
    }

    void drain() noexcept {
        domain = {};
        if (! state) return;
        [[unsafe]] {
            auto guard = state->mutex.lock().unwrap_unchecked();
            return_blocks();
        }
        unpin_empty();
    }
};

struct PoolThreadCaches;
constinit thread_local PoolThreadCaches* pool_thread_caches {};
constinit thread_local bool              pool_cache_unavailable {};

struct PoolThreadCaches {
    PoolCacheEntry entries[4];

    ~PoolThreadCaches() {
        pool_cache_unavailable = true;
        pool_thread_caches     = nullptr;
        for (auto& entry : entries) entry.drain();
    }

    auto entry_for(u64 domain) noexcept -> PoolCacheEntry* {
        if (domain == u64()) return nullptr;
        for (auto& entry : entries)
            if (entry.domain == domain) return &entry;
        return nullptr;
    }

    auto get_or_attach(u64 domain) noexcept -> PoolCacheEntry* {
        if (auto* existing = entry_for(domain)) return existing;
        PoolCacheEntry* available {};
        for (auto& entry : entries) {
            if (entry.state) continue;
            available = &entry;
            if (entry.domain == u64()) break;
        }
        // An empty registration holds no reference to its former owner.
        [[unsafe]] {
            if (available) available->domain = domain;
        }
        return available;
    }
};

auto pool_caches_for_allocation() noexcept -> PoolThreadCaches* {
#if RSTD_WASM_SINGLE_THREAD
    return nullptr;
#else
    if (pool_cache_unavailable) return nullptr;
    if (! pool_thread_caches) {
        pool_cache_unavailable = true;
        thread_local PoolThreadCaches caches;
        pool_thread_caches     = &caches;
        pool_cache_unavailable = false;
    }
    return pool_thread_caches;
#endif
}

export class SharedPoolAllocator {
    SharedPoolOwner        owner_;
    const SharedPoolState* state_;

    explicit SharedPoolAllocator(SharedPoolOwner owner)
        : owner_(rstd::move(owner)), state_(owner_->pool_state()) {}

    static auto from_owner(Result<SharedPoolOwner, AllocError> owner)
        -> Result<SharedPoolAllocator, AllocError> {
        if (owner.is_err()) return Err(AllocError {});
        return Ok(SharedPoolAllocator(owner.unwrap_unchecked()));
    }

public:
    SharedPoolAllocator(SharedPoolAllocator&& other) noexcept
        : owner_(rstd::move(other.owner_)), state_(rstd::exchange(other.state_, nullptr)) {}
    auto operator=(SharedPoolAllocator&& other) noexcept -> SharedPoolAllocator& {
        if (this != &other) {
            owner_ = rstd::move(other.owner_);
            state_ = rstd::exchange(other.state_, nullptr);
        }
        return *this;
    }

    template<typename C>
        requires Impled<C, Allocator, ThreadSafeAllocator>
    static auto try_make_in(C control, PoolOptions options = {}, ThreadCacheOptions cache = {})
        -> Result<SharedPoolAllocator, AllocError> {
        return try_make_in(rstd::move(control), options, ::alloc::Global {}, cache);
    }

    template<typename C, typename A>
        requires Impled<C, Allocator, ThreadSafeAllocator> && Impled<A, Allocator> &&
                 (Impled<A, ThreadSafeAllocator> || Impled<A, TransferableAllocator>)
    static auto
    try_make_in(C control, PoolOptions options, A upstream, ThreadCacheOptions cache = {})
        -> Result<SharedPoolAllocator, AllocError> {
        return from_owner(SharedPoolOwner::try_emplace_in<OwnedSharedPoolState<A>>(
            rstd::move(control), options, cache, rstd::move(upstream)));
    }

    static auto try_make(PoolOptions options = {}, ThreadCacheOptions cache = {})
        -> Result<SharedPoolAllocator, AllocError> {
        return try_make_in(::alloc::Global {}, options, cache);
    }

    template<typename A>
        requires Impled<A, Allocator> &&
                 (Impled<A, ThreadSafeAllocator> || Impled<A, TransferableAllocator>)
    static auto try_make(PoolOptions options, A upstream, ThreadCacheOptions cache = {})
        -> Result<SharedPoolAllocator, AllocError> {
        return try_make_in(::alloc::Global {}, options, rstd::move(upstream), cache);
    }

    /// The upstream must allow access on any thread and outlive the pool, including its caches.
    template<typename C>
        requires Impled<C, Allocator, ThreadSafeAllocator>
    [[unsafe]]
    static auto try_make_borrowed_in(C                   control,
                                     PoolOptions         options,
                                     ref<dyn<Allocator>> upstream [[clang::lifetimebound]],
                                     ThreadCacheOptions  cache = {})
        -> Result<SharedPoolAllocator, AllocError> {
        return from_owner(SharedPoolOwner::try_emplace_in<SharedPoolState>(
            rstd::move(control), options, cache, upstream));
    }

    /// The upstream must allow access on any thread and outlive the pool, including its caches.
    [[unsafe]]
    static auto try_make_borrowed(PoolOptions         options,
                                  ref<dyn<Allocator>> upstream [[clang::lifetimebound]],
                                  ThreadCacheOptions  cache = {})
        -> Result<SharedPoolAllocator, AllocError> {
        [[unsafe]] { return try_make_borrowed_in(::alloc::Global {}, options, upstream, cache); }
    }

    template<typename C, typename A = ::alloc::Global>
    static auto control_layout() -> Option<Layout> {
        return ::alloc::sync::Arc<OwnedSharedPoolState<A>>::template allocation_layout_in<C>();
    }

    auto clone() const -> SharedPoolAllocator { return SharedPoolAllocator(owner_.clone()); }

    auto good_size(Layout layout) const -> usize {
        [[unsafe]] { return state_->pool.good_size(layout); }
    }

    // Pointer queries require a live, nonzero allocation from this pool.
    auto allocation_size(const void* pointer) const -> usize {
        [[unsafe]] { return state_->pool.allocation_size(pointer); }
    }
    auto usable_size(const void* pointer) const -> usize {
        [[unsafe]] { return state_->pool.usable_size(pointer); }
    }

    auto allocate(Layout layout) const -> Result<Allocation, AllocError> {
        [[unsafe]] {
            if (state_->cache.capacity_bytes != usize()) {
                auto size_class = state_->pool.classify(layout);
                if (size_class.is_some() && state_->cacheable(*size_class))
                    if (auto* caches = pool_caches_for_allocation())
                        if (auto* entry = caches->get_or_attach(state_->cache_domain))
                            return allocate_cached(*entry, *size_class, layout);
            }
            auto guard = state_->mutex.lock().unwrap_unchecked();
            return state_->pool.allocate(layout);
        }
    }

    /// The live allocation must belong to this pool and match `old_layout`; the new size may not shrink.
    [[unsafe]]
    auto grow(void* p, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        [[unsafe]] {
            auto guard = state_->mutex.lock().unwrap_unchecked();
            return state_->pool.grow(p, old_layout, new_layout);
        }
    }

    /// Has the same ownership and layout requirements as `grow`.
    [[unsafe]]
    auto grow_zeroed(void* p, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        [[unsafe]] {
            auto guard = state_->mutex.lock().unwrap_unchecked();
            return state_->pool.grow_zeroed(p, old_layout, new_layout);
        }
    }

    /// The live allocation must belong to this pool and match `old_layout`; the new size may not grow.
    [[unsafe]]
    auto shrink(void* p, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        [[unsafe]] {
            auto guard = state_->mutex.lock().unwrap_unchecked();
            return state_->pool.shrink(p, old_layout, new_layout);
        }
    }

    auto allocate_zeroed(Layout layout) const -> Result<Allocation, AllocError> {
        auto result = allocate(layout);
        if (result.is_ok() && result->size != usize())
            rstd::mem::memset(result->pointer, u8(), result->size);
        return result;
    }

    /// The live allocation must belong to this pool and match `layout`.
    [[unsafe]]
    void deallocate(void* pointer, Layout layout) const noexcept {
        if (layout.size() == usize()) return;
        [[unsafe]] {
            if (state_->cache.capacity_bytes != usize() && pool_thread_caches)
                if (auto* entry = pool_thread_caches->entry_for(state_->cache_domain))
                    if (deallocate_cached(*entry, pointer, layout)) return;
            auto guard = state_->mutex.lock().unwrap_unchecked();
            state_->pool.deallocate(pointer, layout);
        }
    }

    /// Returns this thread's cached objects to the central pool.
    void flush_thread_cache() const noexcept {
        [[unsafe]] {
            if (pool_thread_caches)
                if (auto* entry = pool_thread_caches->entry_for(state_->cache_domain))
                    entry->drain();
        }
    }

    /// Trims after flushing this thread. Other threads may still hold cached objects.
    auto trim(usize retain = {}) const -> PoolTrimReport {
        [[unsafe]] {
            auto* entry =
                pool_thread_caches ? pool_thread_caches->entry_for(state_->cache_domain) : nullptr;
            PoolTrimReport report;
            {
                auto guard = state_->mutex.lock().unwrap_unchecked();
                if (entry) entry->domain = {};
                if (! entry || entry->bytes == usize()) return state_->pool.trim(retain);
                const auto before = state_->pool.statistics();
                entry->return_blocks();
                state_->pool.trim(retain);
                const auto after = state_->pool.statistics();
                report           = { before.reserved_bytes - after.reserved_bytes,
                                     before.slabs - after.slabs };
            }
            entry->unpin_empty();
            return report;
        }
    }

    auto snapshot() const -> PoolSnapshot {
        [[unsafe]] {
            auto guard = state_->mutex.lock().unwrap_unchecked();
            return state_->pool.snapshot();
        }
    }

    /// Concurrent cache operations may update the usage counters independently.
    auto statistics() const -> PoolStatistics {
        [[unsafe]] {
            auto guard = state_->mutex.lock().unwrap_unchecked();
            return state_->pool.statistics();
        }
    }

private:
    [[unsafe]]
    auto allocate_cached(PoolCacheEntry& entry, PoolSizeClass size_class, Layout layout) const
        -> Result<Allocation, AllocError> {
        [[unsafe]] {
            auto& bin   = entry.bins[size_class.index.to_primitive()];
            auto  bytes = PoolAllocator::cache_block_bytes(size_class);
            if (bin.size() == usize()) {
                auto limit =
                    ((state_->cache.capacity_bytes - entry.bytes) / bytes).min(POOL_CACHE_BATCH);
                if (limit == usize()) {
                    auto guard = state_->mutex.lock().unwrap_unchecked();
                    return state_->pool.allocate(layout);
                }
                // Acquiring a slab can enter an upstream pool using the same TLS registry.
                entry.pin(state_, owner_);
                usize filled;
                {
                    auto guard = state_->mutex.lock().unwrap_unchecked();
                    filled     = state_->pool.refill_cache(bin, size_class, limit);
                }
                if (filled == usize()) {
                    entry.unpin_empty();
                    return Err(AllocError {});
                }
                entry.bytes += filled * bytes;
            }
            auto allocation = state_->pool.allocate_cached(bin, layout);
            entry.bytes -= bytes;
            entry.unpin_empty();
            return Ok(allocation);
        }
    }

    [[unsafe]]
    auto deallocate_cached(PoolCacheEntry& entry, void* pointer, Layout layout) const noexcept
        -> bool {
        [[unsafe]] {
            auto size_class = state_->pool.cache_size_class(pointer);
            if (size_class.is_none() || ! state_->cacheable(*size_class)) return false;
            auto& bin        = entry.bins[size_class->index.to_primitive()];
            auto  bytes      = PoolAllocator::cache_block_bytes(*size_class);
            auto  free_bytes = state_->cache.capacity_bytes - entry.bytes;
            if (free_bytes < bytes || bin.size() == POOL_CACHE_BIN_LIMIT) {
                auto guard    = state_->mutex.lock().unwrap_unchecked();
                auto released = state_->pool.flush_cache(bin, POOL_CACHE_BATCH);
                entry.bytes -= released;
                if (free_bytes + released < bytes) {
                    state_->pool.deallocate(pointer, layout);
                    return true;
                }
            }
            entry.pin(state_, owner_);
            state_->pool.deallocate_cached(bin, pointer);
            entry.bytes += bytes;
            return true;
        }
    }
};
} // namespace rstd::alloc

namespace rstd
{
template<>
struct Impl<alloc::Allocator, alloc::SharedPoolAllocator>
    : DefaultInImpl<alloc::Allocator, alloc::SharedPoolAllocator> {
    auto allocate(alloc::Layout l) const { return this->self().allocate(l); }
    [[unsafe]]
    auto grow(void* p, alloc::Layout old_layout, alloc::Layout new_layout) const {
        [[unsafe]] { return this->self().grow(p, old_layout, new_layout); }
    }
    [[unsafe]]
    auto grow_zeroed(void* p, alloc::Layout old_layout, alloc::Layout new_layout) const {
        [[unsafe]] { return this->self().grow_zeroed(p, old_layout, new_layout); }
    }
    [[unsafe]]
    auto shrink(void* p, alloc::Layout old_layout, alloc::Layout new_layout) const {
        [[unsafe]] { return this->self().shrink(p, old_layout, new_layout); }
    }
    auto allocate_zeroed(alloc::Layout l) const { return this->self().allocate_zeroed(l); }
    [[unsafe]]
    void deallocate(void* p, alloc::Layout l) const noexcept {
        [[unsafe]] { this->self().deallocate(p, l); }
    }
};
template<>
struct Impl<alloc::AllocatorClone, alloc::SharedPoolAllocator> {};
template<>
struct Impl<alloc::ThreadSafeAllocator, alloc::SharedPoolAllocator> {};
template<>
struct Impl<clone::Clone, alloc::SharedPoolAllocator>
    : DefaultInImpl<clone::Clone, alloc::SharedPoolAllocator> {
    auto clone() const -> alloc::SharedPoolAllocator { return this->self().clone(); }
};
} // namespace rstd
