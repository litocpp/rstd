export module rstd:async.frame_pool;
import rstd.alloc;
import :alloc.shared_heap;
import :alloc.virtual_memory;
import :sync.mutex;
import :thread;
import :time;

using namespace rstd::prelude;
using rstd::u64;
using rstd::alloc::Allocation;
using rstd::alloc::Allocator;
using rstd::alloc::AllocError;
using rstd::alloc::Layout;
using rstd::alloc::PoolAllocator;
using rstd::alloc::PoolOptions;
using rstd::alloc::PoolSizeClasses;
using rstd::alloc::PoolStatistics;
using rstd::alloc::PoolTrimReport;
using rstd::alloc::SharedHeap;
using rstd::alloc::VirtualMemoryAllocator;
using rstd::alloc::VirtualMemoryStatistics;
using ::alloc::sync::Arc;
using rstd::sync::Mutex;
using rstd::thread::ThreadId;
using rstd::time::Duration;
using rstd::time::Instant;

namespace rstd::async
{

export struct FrameAllocatorOptions {
    PoolOptions pool { .size_classes = PoolSizeClasses::Fine, .target_blocks_per_slab = usize(64) };
    // Fixed for the allocation domain; enabling records adds per-block storage and clock reads.
    bool record_allocations {};
};

export struct FrameAllocationStatistics {
    bool  enabled {};
    usize allocations {}, deallocations {}, failures {};
    usize live_allocations {}, peak_live_allocations {}, requested_bytes {};
    usize live_bytes {}, peak_live_bytes {}, record_bytes {}, remote_deallocations {};
    // Completed allocation lifetimes: <1ms, <10ms, <100ms, <1s, <10s, <60s, <600s, >=600s.
    array<usize, 8> lifetime_counts {};
};

export struct FrameSizeStatistics {
    usize capacity {}, allocations {}, deallocations {};
    usize live_allocations {}, peak_live_allocations {}, live_bytes {}, peak_live_bytes {};
};

export struct FrameAllocatorSnapshot {
    PoolStatistics            pool;
    VirtualMemoryStatistics   upstream; // Dedicated slab mappings only.
    FrameAllocationStatistics records;
    // Classes describe the pool input, including diagnostic storage; the last is dedicated.
    array<FrameSizeStatistics, 65> classes;
    usize                          control_bytes; // Standalone control mapping only.
    bool                           shared_upstream {};
};

struct FrameAllocationRecord {
    Instant  created;
    ThreadId thread;
};

class FrameAllocatorState {
public:
    VirtualMemoryAllocator            upstream;
    Option<SharedHeap::SpanAllocator> shared_upstream;
    PoolAllocator                     pool;
    FrameAllocationStatistics         records;
    array<FrameSizeStatistics, 65>    classes {};
    usize                             control_bytes;

    FrameAllocatorState(FrameAllocatorOptions             options,
                        usize                             control_bytes,
                        Option<SharedHeap::SpanAllocator> pages)
        : shared_upstream(rstd::move(pages)),
          pool(options.pool,
               shared_upstream.is_some() ? ::alloc::allocator_ref(*shared_upstream)
                                         : ::alloc::allocator_ref(upstream)),
          control_bytes(control_bytes) {
        records.enabled = options.record_allocations;
    }

    auto recorded_layout(Layout input, usize& offset) const -> Option<Layout> {
        return Layout::make<FrameAllocationRecord>().extend(input, offset);
    }

    auto size_index(Layout input) const -> usize {
        auto bucket = pool.classify(input);
        return bucket.is_some() ? bucket->index : usize(64);
    }

    auto allocate(Layout input) -> Result<Allocation, AllocError> {
        if (input.size() == usize()) return Ok(Allocation { input.dangling(), usize() });
        if (! records.enabled) return pool.allocate(input);

        usize offset {};
        auto  layout = recorded_layout(input, offset);
        if (layout.is_none()) {
            ++records.failures;
            return Err(AllocError {});
        }
        auto allocation = pool.allocate(*layout);
        if (allocation.is_err()) {
            ++records.failures;
            return Err(AllocError {});
        }
        byte* base;
        [[unsafe]] {
            base = static_cast<byte*>(allocation->pointer);
            rstd::construct_at(reinterpret_cast<FrameAllocationRecord*>(base),
                               FrameAllocationRecord { Instant::now(), thread::current_id() });
        }
        ++records.allocations;
        ++records.live_allocations;
        records.peak_live_allocations = records.peak_live_allocations.max(records.live_allocations);
        records.requested_bytes += input.size();
        records.live_bytes += input.size();
        records.peak_live_bytes = records.peak_live_bytes.max(records.live_bytes);
        records.record_bytes += offset;

        auto& bucket = classes[size_index(*layout)];
        if (auto classification = pool.classify(*layout); classification.is_some())
            bucket.capacity = classification->capacity;
        ++bucket.allocations;
        ++bucket.live_allocations;
        bucket.peak_live_allocations = bucket.peak_live_allocations.max(bucket.live_allocations);
        bucket.live_bytes += input.size();
        bucket.peak_live_bytes = bucket.peak_live_bytes.max(bucket.live_bytes);
        [[unsafe]] { return Ok(Allocation { base + offset.to_primitive(), input.size() }); }
    }

    [[unsafe]]
    void deallocate(void* pointer, Layout input) noexcept {
        if (input.size() == usize()) return;
        if (! records.enabled) {
            [[unsafe]] { pool.deallocate(pointer, input); }
            return;
        }
        usize                  offset {};
        auto                   layout = recorded_layout(input, offset).unwrap_unchecked();
        byte*                  base;
        FrameAllocationRecord* record;
        Duration               age;
        [[unsafe]] {
            base   = static_cast<byte*>(pointer) - offset.to_primitive();
            record = reinterpret_cast<FrameAllocationRecord*>(base);
            age    = record->created.elapsed();
            if (record->thread != thread::current_id()) ++records.remote_deallocations;
        }
        constexpr array<unsigned, 7> limits { 1u, 10u, 100u, 1000u, 10000u, 60000u, 600000u };
        usize                        lifetime;
        while (lifetime < usize(7) && age >= Duration::from_millis(u64(limits[lifetime])))
            ++lifetime;
        ++records.lifetime_counts[lifetime];
        ++records.deallocations;
        --records.live_allocations;
        records.live_bytes -= input.size();
        records.record_bytes -= offset;
        auto& bucket = classes[size_index(layout)];
        ++bucket.deallocations;
        --bucket.live_allocations;
        bucket.live_bytes -= input.size();
        [[unsafe]] {
            rstd::destroy_at(record);
            pool.deallocate(base, layout);
        }
    }
};

/// Owns the shared pool; borrowed frame allocator references must not outlive its last owner.
export class FrameAllocator {
    using State = Mutex<FrameAllocatorState>;
    Arc<State> state_;

    explicit FrameAllocator(Arc<State> state): state_(rstd::move(state)) {}

    static auto normalize_options(FrameAllocatorOptions& options, usize page_size) noexcept
        -> bool {
        if (! options.pool.slab_granularity.is_power_of_two()) return false;
        options.pool.slab_granularity = options.pool.slab_granularity.max(page_size);
        // Keep the existing diagnostic class indices and dedicated bucket.
        options.pool.max_pooled_block_bytes = options.pool.max_pooled_block_bytes.min(usize(65536));
        return true;
    }

    static auto from_state(Result<Arc<State>, AllocError> state)
        -> Result<FrameAllocator, AllocError> {
        if (state.is_err()) return Err(AllocError {});
        return Ok(FrameAllocator(state.unwrap_unchecked()));
    }

public:
    FrameAllocator(const FrameAllocator&)                        = delete;
    FrameAllocator(FrameAllocator&&) noexcept                    = default;
    auto operator=(FrameAllocator&&) noexcept -> FrameAllocator& = default;

    static auto try_make(FrameAllocatorOptions options = {}) -> Result<FrameAllocator, AllocError> {
        auto control = VirtualMemoryAllocator {};
        if (! normalize_options(options, control.page_size())) return Err(AllocError {});
        auto layout = Arc<State>::template allocation_layout_in<VirtualMemoryAllocator>();
        if (layout.is_none()) return Err(AllocError {});
        auto bytes = control.allocation_size(*layout);
        if (bytes.is_none()) return Err(AllocError {});
        return from_state(Arc<State>::try_make_in(
            rstd::move(control), options, *bytes, Option<SharedHeap::SpanAllocator>()));
    }

    /// Uses the heap for frame slabs and their shared control storage.
    static auto try_make_in(const SharedHeap& heap, FrameAllocatorOptions options = {})
        -> Result<FrameAllocator, AllocError> {
        if (! normalize_options(options, heap.page_size())) return Err(AllocError {});
        auto pages   = heap.allocator();
        auto control = pages.clone();
        return from_state(Arc<State>::try_make_in(
            rstd::move(control), options, usize(), Some(rstd::move(pages))));
    }

    auto clone() const -> FrameAllocator { return FrameAllocator(state_.clone()); }

    auto allocate(Layout layout) const -> Result<Allocation, AllocError> {
        return state_->lock().unwrap_unchecked()->allocate(layout);
    }

    auto allocate_zeroed(Layout layout) const -> Result<Allocation, AllocError> {
        auto result = allocate(layout);
        if (result.is_ok() && layout.size() != usize())
            rstd::mem::memset(result->pointer, u8(), layout.size());
        return result;
    }

    /// The live allocation must belong to this pool and match `layout`.
    [[unsafe]]
    void deallocate(void* pointer, Layout layout) const noexcept {
        [[unsafe]] { state_->lock().unwrap_unchecked()->deallocate(pointer, layout); }
    }

    auto trim(usize retain_bytes = {}) const -> PoolTrimReport {
        return state_->lock().unwrap_unchecked()->pool.trim(retain_bytes);
    }

    auto snapshot(Option<rstd::alloc::PoolSnapshot&> details = {}) const -> FrameAllocatorSnapshot {
        auto state = state_->lock().unwrap_unchecked();
        if (details) *details = state->pool.snapshot();
        return { .pool            = details ? details->usage : state->pool.statistics(),
                 .upstream        = state->upstream.statistics(),
                 .records         = state->records,
                 .classes         = state->classes,
                 .control_bytes   = state->control_bytes,
                 .shared_upstream = state->shared_upstream.is_some() };
    }
};

} // namespace rstd::async

namespace rstd
{
template<>
struct Impl<alloc::Allocator, async::FrameAllocator>
    : DefaultInImpl<alloc::Allocator, async::FrameAllocator> {
    auto allocate(alloc::Layout layout) const { return this->self().allocate(layout); }
    auto allocate_zeroed(alloc::Layout layout) const {
        return this->self().allocate_zeroed(layout);
    }
    [[unsafe]]
    void deallocate(void* pointer, alloc::Layout layout) const noexcept {
        [[unsafe]] { this->self().deallocate(pointer, layout); }
    }
};
template<>
struct Impl<alloc::AllocatorClone, async::FrameAllocator> {};
template<>
struct Impl<alloc::ThreadSafeAllocator, async::FrameAllocator> {};
template<>
struct Impl<clone::Clone, async::FrameAllocator>
    : DefaultInImpl<clone::Clone, async::FrameAllocator> {
    auto clone() const -> async::FrameAllocator { return this->self().clone(); }
};
} // namespace rstd
