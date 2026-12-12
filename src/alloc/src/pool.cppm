module;
#include <rstd/macro.hpp>
export module rstd.alloc:pool;
import :alloc;
using namespace rstd::prelude;

export namespace rstd::alloc
{
enum class PoolSizeClasses
{
    PowersOfTwo,
    Fine
};
enum class PoolSlabSelection
{
    FirstAvailable,
    PreferFuller
};
struct PoolOptions {
    usize slab_bytes { 262144 }, max_pooled_block_bytes { 65536 }, retained_bytes { 1048576 };
    PoolSizeClasses size_classes { PoolSizeClasses::PowersOfTwo };
    // Zero keeps fixed slabs; otherwise slab_bytes caps their size before rounding.
    usize             target_blocks_per_slab {}, min_slab_bytes { 16384 }, slab_granularity { 1 };
    PoolSlabSelection slab_selection { PoolSlabSelection::FirstAvailable };
    // A nonzero initial count grows with the class's current slots up to a nonzero target.
    usize initial_blocks_per_slab {};
};
struct PoolSizeClass {
    usize index, capacity;
};
struct PoolStatistics {
    usize live_bytes {}, live_block_bytes {}, peak_live_bytes {}, reserved_bytes {};
    usize retained_bytes {}, metadata_bytes {}, slabs {}, allocations {}, reuses {}, failures {};
    // Resize requests include failures; copied_bytes counts successful moving resize payloads.
    usize grows {}, shrinks {}, in_place_resizes {}, copied_bytes {};
    usize trims {}, released_bytes {};
    usize cached_block_bytes {}, cache_hits {}, cache_refills {}, cache_flushes {};

    constexpr auto free_bytes() const noexcept -> usize {
        return reserved_bytes.saturating_sub(live_block_bytes);
    }
};
struct PoolSlabStatistics {
    usize slabs {}, reserved_bytes {}, slots {}, occupied_slots {};
    usize reusable_slot_bytes {}, slab_header_bytes {}, padding_bytes {};
    // Empty, four partial occupancy intervals ending at 25%, 50%, 75% and 100%, then full.
    array<usize, 6> occupancy {};
};
struct PoolClassStatistics {
    // A single slab size or slot count is reported only when uniform, otherwise zero.
    usize              capacity_bytes {}, stride_bytes {}, slab_bytes {}, slots_per_slab {};
    PoolSlabStatistics slabs;
    usize              min_slab_bytes {}, max_slab_bytes {};
    usize              min_slots_per_slab {}, max_slots_per_slab {};
};
struct PoolSnapshot {
    static constexpr unsigned               MAX_CLASSES = 68;
    PoolStatistics                          usage;
    array<PoolClassStatistics, MAX_CLASSES> classes {};
    PoolSlabStatistics                      dedicated;
};
struct PoolTrimReport {
    usize bytes {}, slabs {};
};

class PoolAllocator {
public:
    static constexpr unsigned MAX_CLASSES = PoolSnapshot::MAX_CLASSES;

private:
    static constexpr unsigned PARTIAL_BANDS = 4;
    static constexpr usize    MAX_CAPACITY { 131072 };
    struct Slab;
    struct alignas(16) Block {
        Slab* slab;
        union {
            Block*       next;
            rstd::size_t size;
        };
    };
    static_assert(sizeof(Block) == 16);
    struct Slab {
        Slab * previous {}, *next {}, *available_previous {}, *available_next {};
        Slab * empty_previous {}, *empty_next {};
        Block* free {};
        Layout layout;
        usize  index, stride, live {}, slots;
    };

public:
    class CacheList {
        friend class PoolAllocator;

        Block* head_ {};
        usize  size_ {};

        void push(Block* block) noexcept {
            [[unsafe]] {
                block->next = head_;
                head_       = block;
                ++size_;
            }
        }
        auto pop() noexcept -> Block* {
            [[unsafe]] {
                auto* block = head_;
                head_       = block->next;
                --size_;
                return block;
            }
        }

    public:
        CacheList() noexcept                           = default;
        CacheList(const CacheList&)                    = delete;
        auto operator=(const CacheList&) -> CacheList& = delete;
        auto size() const noexcept -> usize { return size_; }
    };

    class CacheAccounting {
        friend class PoolAllocator;

        sync::atomic::Atomic<usize> live_bytes, peak_live_bytes, cached_block_bytes, allocations;
    };

private:
    ref<dyn<Allocator>>                                     upstream_;
    PoolOptions                                             options_;
    CacheAccounting*                                        cache_accounting_;
    mutable PoolStatistics                                  stats_;
    mutable Slab*                                           slabs_ {};
    mutable Slab *                                          empty_head_ {}, *empty_tail_ {};
    mutable array<array<Slab*, PARTIAL_BANDS>, MAX_CLASSES> partial_ {};
    mutable array<Slab*, MAX_CLASSES>                       empty_ {};
    mutable array<usize, MAX_CLASSES>                       class_slots_ {};

    static constexpr auto relaxed = sync::atomic::Ordering::Relaxed;

    static auto block_from(const void* pointer) noexcept -> const Block* {
        [[unsafe]] {
            return reinterpret_cast<const Block*>(static_cast<const byte*>(pointer) -
                                                  sizeof(Block));
        }
    }
    static auto block_from(void* pointer) noexcept -> Block* {
        [[unsafe]] { return const_cast<Block*>(block_from(static_cast<const void*>(pointer))); }
    }
    void record_peak(usize live) const noexcept {
        [[unsafe]] {
            if (! cache_accounting_) {
                stats_.peak_live_bytes = stats_.peak_live_bytes.max(live);
                return;
            }
            auto& peak     = cache_accounting_->peak_live_bytes;
            auto  previous = peak.load(relaxed);
            while (previous < live &&
                   ! peak.compare_exchange_weak(previous, live, relaxed, relaxed)) {
            }
        }
    }
    void record_size_change(usize previous, usize current) const noexcept {
        [[unsafe]] {
            if (! cache_accounting_) {
                stats_.live_bytes -= previous;
                stats_.live_bytes += current;
                record_peak(stats_.live_bytes);
            } else if (current > previous) {
                auto delta = current - previous;
                record_peak(cache_accounting_->live_bytes.fetch_add(delta, relaxed) + delta);
            } else if (previous > current) {
                cache_accounting_->live_bytes.fetch_sub(previous - current, relaxed);
            }
        }
    }
    auto allocate_block(Block* block, Layout layout) const noexcept -> Allocation {
        [[unsafe]] {
            block->size = layout.size().to_primitive();
            record_size_change(usize(), layout.size());
            return { reinterpret_cast<byte*>(block) + sizeof(Block), layout.size() };
        }
    }
    void deallocate_block(Block* block) const noexcept {
        [[unsafe]] { record_size_change(usize(block->size), usize()); }
    }

    auto size_class(usize size) const -> PoolSizeClass {
        usize capacity(16), index;
        if (options_.size_classes == PoolSizeClasses::Fine) {
            usize base, step(16);
            if (size > usize(65536)) {
                base  = usize(65536);
                step  = usize(16384);
                index = usize(64);
            } else if (size > usize(16384)) {
                base  = usize(16384);
                step  = usize(4096);
                index = usize(52);
            } else if (size > usize(4096)) {
                base  = usize(4096);
                step  = usize(1024);
                index = usize(40);
            } else if (size > usize(1024)) {
                base  = usize(1024);
                step  = usize(256);
                index = usize(28);
            } else if (size > usize(256)) {
                base  = usize(256);
                step  = usize(64);
                index = usize(16);
            }
            auto offset = (size - base - usize(1)) / step;
            index += offset;
            capacity = base + (offset + usize(1)) * step;
        } else {
            while (capacity < size) {
                capacity *= usize(2);
                ++index;
            }
        }
        return { index, capacity };
    }
    static auto uniform_size(usize value, usize& low, usize& high) noexcept -> usize {
        low  = low == usize() ? value : low.min(value);
        high = high.max(value);
        return low == high ? low : usize();
    }
    static auto occupancy_band(usize occupied, usize slots) noexcept -> usize {
        return (occupied * usize(PARTIAL_BANDS) - usize(1)) / slots;
    }
    auto partial_band(const Slab& slab) const noexcept -> usize {
        if (options_.slab_selection == PoolSlabSelection::FirstAvailable) return usize();
        return occupancy_band(slab.live, slab.slots);
    }
    auto first_partial(usize index) const noexcept -> Slab* {
        const auto& bands = partial_[index];
        if (options_.slab_selection == PoolSlabSelection::FirstAvailable) return bands[usize()];
        for (auto end = bands.len(); end != usize(); --end)
            if (auto* slab = bands[end - usize(1)]) return slab;
        return nullptr;
    }
    void make_available(Slab* slab, Slab*& head) const {
        [[unsafe]] {
            slab->available_next = head;
            if (head) head->available_previous = slab;
            head = slab;
        }
    }
    void remove_available(Slab* slab, Slab*& head) const {
        [[unsafe]] {
            if (slab->available_previous)
                slab->available_previous->available_next = slab->available_next;
            else
                head = slab->available_next;
            if (slab->available_next)
                slab->available_next->available_previous = slab->available_previous;
            slab->available_next = slab->available_previous = nullptr;
        }
    }
    void make_empty(Slab* slab) const {
        [[unsafe]] {
            make_available(slab, empty_[slab->index]);
            slab->empty_previous = empty_tail_;
            if (empty_tail_)
                empty_tail_->empty_next = slab;
            else
                empty_head_ = slab;
            empty_tail_ = slab;
            stats_.retained_bytes += slab->layout.size();
        }
    }
    void remove_empty(Slab* slab) const {
        [[unsafe]] {
            remove_available(slab, empty_[slab->index]);
            if (slab->empty_previous)
                slab->empty_previous->empty_next = slab->empty_next;
            else
                empty_head_ = slab->empty_next;
            if (slab->empty_next)
                slab->empty_next->empty_previous = slab->empty_previous;
            else
                empty_tail_ = slab->empty_previous;
            slab->empty_previous = slab->empty_next = nullptr;
            stats_.retained_bytes -= slab->layout.size();
        }
    }
    void release(Slab* slab) const noexcept {
        [[unsafe]] {
            auto layout = slab->layout;
            if (slab->index != usize::MAX) {
                debug_assert(slab->live == usize());
                remove_empty(slab);
                class_slots_[slab->index] -= slab->slots;
            }
            if (slab->previous)
                slab->previous->next = slab->next;
            else
                slabs_ = slab->next;
            if (slab->next) slab->next->previous = slab->previous;
            stats_.metadata_bytes -= usize(sizeof(Slab)) + slab->slots * usize(sizeof(Block));
            stats_.reserved_bytes -= layout.size();
            stats_.released_bytes += layout.size();
            --stats_.slabs;
            rstd::destroy_at(slab);
            as<Allocator>(upstream_).deallocate(slab, layout);
        }
    }
    auto new_slab(usize index, usize payload, usize alignment) const -> Slab* {
        [[unsafe]] {
            auto header = usize(sizeof(Slab)).checked_add(usize(sizeof(Block)));
            if (header.is_none()) return nullptr;
            auto offset = header->checked_add(alignment - usize(1));
            if (offset.is_none()) return nullptr;
            *offset   = (*offset / alignment) * alignment;
            auto size = offset->checked_add(payload);
            if (size.is_none()) return nullptr;
            bool pooled = index != usize::MAX;
            auto stride = payload + usize(sizeof(Block));
            if (pooled) {
                auto budget = size->max(options_.slab_bytes);
                if (options_.target_blocks_per_slab != usize()) {
                    auto overhead = *offset - usize(sizeof(Block));
                    auto count = options_.target_blocks_per_slab.min((budget - overhead) / stride);
                    if (options_.initial_blocks_per_slab != usize())
                        count =
                            count.min(options_.initial_blocks_per_slab.max(class_slots_[index]));
                    *size = (overhead + count * stride).max(options_.min_slab_bytes.min(budget));
                } else
                    *size = budget;
            }
            auto rounded = Layout::from_size_align(*size, options_.slab_granularity);
            if (rounded.is_none()) return nullptr;
            *size       = rounded->pad_to_align().size();
            auto layout = Layout::from_size_align(*size, alignment);
            if (layout.is_none()) return nullptr;
            auto memory = as<Allocator>(upstream_).allocate(*layout);
            if (memory.is_err()) return nullptr;
            auto* base  = static_cast<byte*>(memory->pointer);
            auto  slots = pooled ? (*size - *offset + usize(sizeof(Block))) / stride : usize(1);
            auto* slab  = rstd::construct_at(reinterpret_cast<Slab*>(base),
                                             Slab { .next   = slabs_,
                                                    .layout = *layout,
                                                    .index  = index,
                                                    .stride = stride,
                                                    .slots  = slots });
            if (slabs_) slabs_->previous = slab;
            slabs_ = slab;
            for (usize i; i < slots; ++i) {
                auto* block = rstd::construct_at(
                    reinterpret_cast<Block*>(
                        base + (*offset - usize(sizeof(Block)) + i * stride).to_primitive()),
                    Block { .slab = slab, .next = slab->free });
                slab->free = block;
            }
            stats_.reserved_bytes += *size;
            stats_.metadata_bytes += usize(sizeof(Slab)) + slots * usize(sizeof(Block));
            ++stats_.slabs;
            if (pooled) {
                class_slots_[index] += slots;
                make_empty(slab);
            }
            return slab;
        }
    }
    auto acquire_slot(Layout layout, Option<PoolSizeClass> size_class, bool& reused) const
        -> Block* {
        [[unsafe]] {
            const bool pooled = size_class.is_some();
            const auto index  = pooled ? size_class->index : usize::MAX;
            auto*      slab   = pooled ? first_partial(index) : nullptr;
            if (pooled && ! slab) slab = empty_[index];
            reused = slab != nullptr;
            if (! slab)
                slab = new_slab(index,
                                pooled ? size_class->capacity : layout.size(),
                                layout.align().max(usize(16)));
            if (! slab) return nullptr;
            const bool was_empty = slab->live == usize();
            const auto old_band  = pooled && ! was_empty ? partial_band(*slab) : usize();
            if (pooled && was_empty) remove_empty(slab);
            auto* block = slab->free;
            slab->free  = block->next;
            ++slab->live;
            stats_.live_block_bytes += slab->stride;
            if (pooled) {
                const auto band  = partial_band(*slab);
                auto&      bands = partial_[index];
                if (! was_empty && (! slab->free || old_band != band))
                    remove_available(slab, bands[old_band]);
                if (slab->free && (was_empty || old_band != band))
                    make_available(slab, bands[band]);
            }
            return block;
        }
    }
    void release_slot(Block* block) const noexcept {
        [[unsafe]] {
            auto*      slab     = block->slab;
            const bool was_full = slab->free == nullptr;
            const auto old_band = was_full ? usize() : partial_band(*slab);
            --slab->live;
            stats_.live_block_bytes -= slab->stride;
            if (slab->index == usize::MAX) {
                release(slab);
                return;
            }
            block->next = slab->free;
            slab->free  = block;
            auto& bands = partial_[slab->index];
            if (slab->live == usize()) {
                if (! was_full) remove_available(slab, bands[old_band]);
                make_empty(slab);
                if (slab->layout.size() > options_.retained_bytes)
                    release(slab);
                else
                    while (stats_.retained_bytes > options_.retained_bytes) release(empty_head_);
            } else {
                const auto band = partial_band(*slab);
                if (! was_full && old_band != band) remove_available(slab, bands[old_band]);
                if (was_full || old_band != band) make_available(slab, bands[band]);
            }
        }
    }
    auto resize(void* pointer, Layout old_layout, Layout new_layout, bool zeroed) const
        -> Result<Allocation, AllocError> {
        if (old_layout.size() != usize() && new_layout.size() != usize()) {
            [[unsafe]] {
                auto* block    = block_from(pointer);
                auto  capacity = block->slab->stride - usize(sizeof(Block));
                if (new_layout.size() <= capacity && reinterpret_cast<rstd::uintptr_t>(pointer) %
                                                             new_layout.align().to_primitive() ==
                                                         0) {
                    if (zeroed && new_layout.size() > old_layout.size())
                        rstd::mem::memset(static_cast<byte*>(pointer) +
                                              old_layout.size().to_primitive(),
                                          u8(),
                                          new_layout.size() - old_layout.size());
                    record_size_change(usize(block->size), new_layout.size());
                    block->size = new_layout.size().to_primitive();
                    ++stats_.in_place_resizes;
                    return Ok(Allocation { pointer, new_layout.size() });
                }
            }
        }
        auto result = zeroed ? allocate_zeroed(new_layout) : allocate(new_layout);
        if (result.is_err()) return result;
        auto copied = old_layout.size().min(new_layout.size());
        [[unsafe]] {
            if (copied != usize()) rstd::mem::memcpy(result->pointer, pointer, copied);
            stats_.copied_bytes += copied;
            deallocate(pointer, old_layout);
        }
        return result;
    }

public:
    /// The upstream must remain valid until this allocator returns its slabs.
    explicit PoolAllocator(PoolOptions         options = {},
                           ref<dyn<Allocator>> upstream
                           [[clang::lifetimebound]] = ::alloc::allocator_ref(::alloc::GLOBAL),
                           CacheAccounting* cache_accounting = nullptr)
        : upstream_(upstream), options_(options), cache_accounting_(cache_accounting) {}
    PoolAllocator(const PoolAllocator&) = delete;
    PoolAllocator(PoolAllocator&&)      = delete;
    ~PoolAllocator() {
        debug_assert(statistics().live_bytes == usize());
        debug_assert(statistics().cached_block_bytes == usize());
        while (slabs_) release(slabs_);
    }
    auto class_count() const -> usize {
        auto limit = options_.max_pooled_block_bytes.min(MAX_CAPACITY);
        if (limit < usize(16)) return usize();
        auto bucket = size_class(limit);
        return bucket.index + usize(bucket.capacity == limit ? 1 : 0);
    }
    auto classify(Layout layout) const -> Option<PoolSizeClass> {
        if (layout.size() == usize() || layout.size() > MAX_CAPACITY || layout.align() > usize(16))
            return None();
        auto bucket = size_class(layout.size());
        if (bucket.capacity > options_.max_pooled_block_bytes) return None();
        return Some(bucket);
    }
    auto good_size(Layout layout) const -> usize {
        auto bucket = classify(layout);
        return bucket.is_some() ? bucket->capacity : layout.size();
    }
    // Pointer queries require a live, nonzero allocation from this pool.
    auto allocation_size(const void* pointer) const noexcept -> usize {
        [[unsafe]] { return usize(block_from(pointer)->size); }
    }
    auto usable_size(const void* pointer) const noexcept -> usize {
        [[unsafe]] { return block_from(pointer)->slab->stride - usize(sizeof(Block)); }
    }
    auto allocate(Layout layout) const -> Result<Allocation, AllocError> {
        if (layout.size() == usize()) return Ok(Allocation { layout.dangling(), usize() });
        bool  reused;
        auto* block = acquire_slot(layout, classify(layout), reused);
        if (! block) {
            ++stats_.failures;
            return Err(AllocError {});
        }
        ++stats_.allocations;
        if (reused) ++stats_.reuses;
        return Ok(allocate_block(block, layout));
    }
    /// The allocation and layouts must satisfy the Allocator growth contract.
    [[unsafe]]
    auto grow(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        debug_assert(new_layout.size() >= old_layout.size());
        ++stats_.grows;
        return resize(pointer, old_layout, new_layout, false);
    }
    /// The allocation and layouts must satisfy the Allocator growth contract.
    [[unsafe]]
    auto grow_zeroed(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        debug_assert(new_layout.size() >= old_layout.size());
        ++stats_.grows;
        return resize(pointer, old_layout, new_layout, true);
    }
    /// The allocation and layouts must satisfy the Allocator shrink contract.
    [[unsafe]]
    auto shrink(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        debug_assert(new_layout.size() <= old_layout.size());
        ++stats_.shrinks;
        return resize(pointer, old_layout, new_layout, false);
    }
    auto allocate_zeroed(Layout layout) const -> Result<Allocation, AllocError> {
        auto result = allocate(layout);
        if (result.is_ok() && layout.size() != usize())
            rstd::mem::memset(result->pointer, u8(), layout.size());
        return result;
    }
    /// The pointer must be a live allocation from this pool with the matching layout.
    [[unsafe]]
    void deallocate(void* pointer, Layout layout) const noexcept {
        if (layout.size() == usize()) return;
        [[unsafe]] {
            auto* block = block_from(pointer);
            deallocate_block(block);
            release_slot(block);
        }
    }
    auto trim(usize retain_bytes = {}) const -> PoolTrimReport {
        [[unsafe]] {
            PoolTrimReport report;
            while (empty_head_ && stats_.retained_bytes > retain_bytes) {
                report.bytes += empty_head_->layout.size();
                ++report.slabs;
                release(empty_head_);
            }
            ++stats_.trims;
            return report;
        }
    }

    static constexpr auto cache_block_bytes(PoolSizeClass size_class) noexcept -> usize {
        return size_class.capacity + usize(sizeof(Block));
    }
    /// The pointer must be a live allocation from this pool.
    [[unsafe]]
    auto cache_size_class(const void* pointer) const noexcept -> Option<PoolSizeClass> {
        [[unsafe]] {
            const auto* slab = block_from(pointer)->slab;
            if (slab->index == usize::MAX) return None();
            return Some(PoolSizeClass { slab->index, slab->stride - usize(sizeof(Block)) });
        }
    }
    /// The pool lock must be held. The list and size class must belong to this pool.
    /// Cached slots keep their slabs alive until flushed back to the pool.
    [[unsafe]]
    auto refill_cache(CacheList& list, PoolSizeClass size_class, usize count) const -> usize {
        auto  layout = Layout::from_size_align(size_class.capacity, usize(16)).unwrap_unchecked();
        usize added;
        [[unsafe]] {
            while (added < count) {
                bool  reused;
                auto* block = acquire_slot(layout, Some(size_class), reused);
                if (! block) break;
                if (added == usize() && reused) ++stats_.reuses;
                list.push(block);
                ++added;
            }
            if (added == usize())
                ++stats_.failures;
            else {
                cache_accounting_->cached_block_bytes.fetch_add(
                    added * cache_block_bytes(size_class), relaxed);
                ++stats_.cache_refills;
            }
        }
        return added;
    }
    /// The pool lock must be held. All slots in the list must belong to one class in this pool.
    [[unsafe]]
    auto flush_cache(CacheList& list, usize count = usize::MAX) const noexcept -> usize {
        auto slots = list.size().min(count);
        if (slots == usize()) return usize();
        [[unsafe]] {
            auto bytes = list.head_->slab->stride * slots;
            for (usize i; i < slots; ++i) release_slot(list.pop());
            cache_accounting_->cached_block_bytes.fetch_sub(bytes, relaxed);
            ++stats_.cache_flushes;
            return bytes;
        }
    }
    /// The non-empty list must belong to this pool and contain slots compatible with the layout.
    [[unsafe]]
    auto allocate_cached(CacheList& list, Layout layout) const noexcept -> Allocation {
        [[unsafe]] {
            auto* block = list.pop();
            cache_accounting_->cached_block_bytes.fetch_sub(block->slab->stride, relaxed);
            cache_accounting_->allocations.fetch_add(usize(1), relaxed);
            return allocate_block(block, layout);
        }
    }
    /// The live block and destination list must belong to the same pool and size class.
    [[unsafe]]
    void deallocate_cached(CacheList& list, void* pointer) const noexcept {
        [[unsafe]] {
            auto* block = block_from(pointer);
            deallocate_block(block);
            list.push(block);
            cache_accounting_->cached_block_bytes.fetch_add(block->slab->stride, relaxed);
        }
    }

    // Occupied slots include any blocks lent to TLS caches.
    auto snapshot() const noexcept -> PoolSnapshot {
        PoolSnapshot result;
        result.usage = statistics();
        [[unsafe]] {
            for (auto* slab = slabs_; slab; slab = slab->next) {
                auto* usage = &result.dedicated;
                if (slab->index != usize::MAX) {
                    auto& size_class          = result.classes[slab->index];
                    size_class.capacity_bytes = slab->stride - usize(sizeof(Block));
                    size_class.stride_bytes   = slab->stride;
                    size_class.slab_bytes     = uniform_size(
                        slab->layout.size(), size_class.min_slab_bytes, size_class.max_slab_bytes);
                    size_class.slots_per_slab = uniform_size(
                        slab->slots, size_class.min_slots_per_slab, size_class.max_slots_per_slab);
                    usage = &size_class.slabs;
                }
                ++usage->slabs;
                usage->reserved_bytes += slab->layout.size();
                usage->slots += slab->slots;
                usage->occupied_slots += slab->live;
                usage->reusable_slot_bytes += (slab->slots - slab->live) * slab->stride;
                usage->slab_header_bytes += usize(sizeof(Slab));
                usage->padding_bytes +=
                    slab->layout.size() - usize(sizeof(Slab)) - slab->slots * slab->stride;
                const auto band = slab->live == usize() ? usize()
                                  : slab->live == slab->slots
                                      ? usize(PARTIAL_BANDS + 1)
                                      : occupancy_band(slab->live, slab->slots) + usize(1);
                ++usage->occupancy[band];
            }
        }
        return result;
    }

    auto statistics() const noexcept -> PoolStatistics {
        [[unsafe]] {
            auto result = stats_;
            if (cache_accounting_) {
                result.live_bytes = cache_accounting_->live_bytes.load(relaxed);
                result.peak_live_bytes =
                    cache_accounting_->peak_live_bytes.load(relaxed).max(result.live_bytes);
                result.cached_block_bytes = cache_accounting_->cached_block_bytes.load(relaxed);
                auto cache_allocations    = cache_accounting_->allocations.load(relaxed);
                result.live_block_bytes -= result.cached_block_bytes;
                result.allocations += cache_allocations;
                result.cache_hits = cache_allocations.saturating_sub(result.cache_refills);
                result.reuses += result.cache_hits;
            }
            return result;
        }
    }
};
} // namespace rstd::alloc
namespace rstd
{
template<>
struct Impl<alloc::Allocator, alloc::PoolAllocator>
    : DefaultInImpl<alloc::Allocator, alloc::PoolAllocator> {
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
} // namespace rstd
