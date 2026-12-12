module;
#include <rstd/macro.hpp>

export module rstd.alloc:page_allocator;
export import :range;

using namespace rstd::prelude;

export namespace rstd::alloc
{
enum class PageMappingSelection
{
    FirstFit,
    LongestFreeRange
};
struct PageAllocatorOptions {
    usize                page_size { 4096 };
    usize                mapping_bytes { 256 * 1024 };
    usize                retained_bytes { 256 * 1024 };
    PageMappingSelection mapping_selection { PageMappingSelection::FirstFit };
};

struct PageAllocatorStatistics {
    usize mapped_bytes {};
    usize peak_mapped_bytes {};
    usize mappings {};
    usize mapping_allocations {};
    usize reserved_bytes {};
    usize live_bytes {};
    usize retained_bytes {};
    usize free_bytes {};
    usize discarded_free_bytes {};
    usize metadata_bytes {};
};

enum class PageMappingKind
{
    Ordinary,
    SizeDedicated,
    AlignmentDedicated,
    Count
};
struct PageMappingStatistics {
    usize mappings {}, mapped_bytes {}, allocations {};
};
struct PageAllocatorSnapshot {
    PageAllocatorStatistics                                        usage;
    array<PageMappingStatistics, unsigned(PageMappingKind::Count)> groups {};
    usize                                                          page_size {}, mapping_bytes {};
    usize empty_free_bytes {}, partial_free_bytes {}, partial_mappings_with_free {};
    usize largest_free_span_bytes {}, largest_partial_free_span_bytes {};
    bool  purge_supported {};
    usize purgeable_bytes {}, discarded_free_bytes {}, purged_bytes {}, failed_purges {};
};
struct PagePurgeOptions {
    // Includes failed attempts so a call also bounds work when the page source fails.
    usize max_bytes { 2 * 1024 * 1024 };
    usize max_ranges { 32 };
};
struct PagePurgeReport {
    bool  supported {};
    usize bytes {}, ranges {}, failed_ranges {};
};
struct PageTrimReport {
    usize bytes {};
    usize mappings {};
    usize failed_mappings {};
};

/// Optional fallible release of an original upstream allocation.
/// On failure the entire range must remain mapped and available to the allocator.
struct PageAllocatorRelease {
    void* context {};
    bool (*try_release)(void* context, void* pointer, Layout layout) noexcept {};
    // Discards backing for an exclusive page-aligned subrange while keeping it mapped.
    bool (*try_discard)(void* context, void* pointer, usize bytes) noexcept {};
};

/// Borrows the upstream and metadata allocators. Access and teardown require external synchronization.
class PageAllocator {
    using AllocatorRef = ref<dyn<Allocator>>;
    using Ranges       = ::alloc::RangeAllocator<AllocatorRef>;
    using Mask         = rstd::uint64_t;

    struct Span {
        ::alloc::RangeId id;
        Layout           layout;
    };
    struct AllocationLayout {
        Layout* layout;
        usize   capacity;
    };

    enum class PurgeState : unsigned char
    {
        Unmarked,
        Returned,
        Cold,
        Discarded
    };

    struct OrdinaryMapping {
        Ranges                                      ranges;
        ::alloc::vec::Vec<Span, AllocatorRef>       spans;
        ::alloc::vec::Vec<PurgeState, AllocatorRef> purge_states;
        usize                                       indexed_range {};
        usize                                       returned_pages {}, discarded_pages {};

        OrdinaryMapping(usize size, AllocatorRef metadata)
            : ranges(size.to_primitive(), metadata),
              spans(decltype(spans)::make_in(metadata)),
              purge_states(decltype(purge_states)::make_in(metadata)) {}

        auto metadata_bytes() const noexcept -> usize {
            return usize(sizeof(OrdinaryMapping) - sizeof(Ranges)) +
                   usize(ranges.counters().metadata_bytes) +
                   spans.capacity() * usize(sizeof(Span)) +
                   purge_states.capacity() * usize(sizeof(PurgeState));
        }
    };

    struct Mapping {
        Layout           backing_layout;
        byte*            base {};
        usize            base_address {};
        OrdinaryMapping* ordinary {};
        PageMappingKind  kind {};
        void*            dedicated_pointer {};
        Layout           dedicated_layout {};
        // A mapping is either in a partial range bucket or in the empty queue.
        Mapping* previous {};
        Mapping* next {};

        void unlink(Mapping*& first) noexcept {
            [[unsafe]] {
                if (previous)
                    previous->next = next;
                else
                    first = next;
                if (next) next->previous = previous;
                previous = next = nullptr;
            }
        }

        auto metadata_bytes() const noexcept -> usize {
            [[unsafe]] {
                return usize(sizeof(Mapping)) + (ordinary ? ordinary->metadata_bytes() : usize());
            }
        }
    };

    const PageAllocatorOptions                             options_;
    const PageAllocatorRelease                             release_;
    AllocatorRef                                           upstream_;
    AllocatorRef                                           metadata_;
    mutable ::alloc::vec::Vec<Mapping*, AllocatorRef>      mappings_;
    mutable PageAllocatorStatistics                        stats_ {};
    mutable array<usize, unsigned(PageMappingKind::Count)> mapping_allocations_ {};
    mutable usize                                          unreleased_dedicated_bytes_ {};
    mutable usize                                          purged_bytes_ {}, failed_purges_ {};
    mutable usize                                          purgeable_pages_ {};
    mutable Option<u64>                                    last_maintenance_ms_ {};
    mutable Mapping*                                       first_empty_ {};
    mutable Mapping*                                       last_empty_ {};
    mutable array<Mapping*, 64>                            partial_ {};
    mutable Mask                                           nonempty_ {};

    static auto page_layout(usize size, usize page) noexcept -> Option<Layout> {
        if (! page.is_power_of_two()) return None();
        auto layout = Layout::from_size_align(size, page);
        if (layout.is_none()) return None();
        return Some(layout->pad_to_align());
    }

    static auto address(const void* pointer) noexcept -> usize {
        [[unsafe]] { return usize(reinterpret_cast<uintptr_t>(pointer)); }
    }

    static auto matches(Layout a, Layout b) noexcept -> bool {
        return a.size() == b.size() && a.align() == b.align();
    }

    template<typename T, typename... Args>
    auto make_metadata(Args&&... args) const -> T* {
        auto memory = as<Allocator>(metadata_).allocate(Layout::make<T>());
        if (memory.is_err()) return nullptr;
        [[unsafe]] {
            return rstd::construct_at(static_cast<T*>(memory->pointer),
                                      rstd::forward<Args>(args)...);
        }
    }

    template<typename T>
    [[unsafe]]
    void drop_metadata(T* pointer) const noexcept {
        [[unsafe]] {
            rstd::destroy_at(pointer);
            as<Allocator>(metadata_).deallocate(pointer, Layout::make<T>());
        }
    }

    [[unsafe]]
    void destroy_mapping(Mapping* mapping) const noexcept {
        [[unsafe]] {
            if (mapping->ordinary) drop_metadata(mapping->ordinary);
            drop_metadata(mapping);
        }
    }

    auto lower_bound(usize base) const noexcept -> usize {
        usize begin {};
        auto  end = mappings_.len();
        [[unsafe]] {
            while (begin < end) {
                auto mid = begin + (end - begin) / usize(2);
                if (mappings_[mid]->base_address < base)
                    begin = mid + usize(1);
                else
                    end = mid;
            }
        }
        return begin;
    }

    auto mapping_for(void* pointer) const noexcept -> Mapping* {
        auto target = address(pointer);
        auto index  = lower_bound(target);
        [[unsafe]] {
            if (index < mappings_.len() && mappings_[index]->base_address == target)
                return mappings_[index];
            if (index == usize()) return nullptr;
            auto* mapping = mappings_[index - usize(1)];
            return target - mapping->base_address < mapping->backing_layout.size() ? mapping
                                                                                   : nullptr;
        }
    }

    void keep_empty(Mapping& mapping) const noexcept {
        [[unsafe]] {
            mapping.previous = last_empty_;
            if (last_empty_)
                last_empty_->next = &mapping;
            else
                first_empty_ = &mapping;
            last_empty_ = &mapping;
        }
        stats_.retained_bytes += mapping.backing_layout.size();
    }

    void remove_empty(Mapping& mapping) const noexcept {
        if (! mapping.next) last_empty_ = mapping.previous;
        mapping.unlink(first_empty_);
        stats_.retained_bytes -= mapping.backing_layout.size();
    }

    // Partial mappings always have less free space than the unrounded mapping size.
    auto bucket(usize bytes) const noexcept -> usize {
        return (bytes - usize(1)) / options_.mapping_bytes.div_ceil(partial_.len());
    }

    void index_partial(Mapping& mapping) const noexcept {
        if (options_.mapping_selection != PageMappingSelection::LongestFreeRange) return;
        [[unsafe]] {
            auto&      ordinary = *mapping.ordinary;
            const auto size     = ordinary.ranges.counters().allocation_count == 0
                                      ? usize()
                                      : usize(ordinary.ranges.largest_free_range());
            auto&      previous = ordinary.indexed_range;
            if (size == previous) return;
            if (previous != usize()) {
                const auto index = bucket(previous);
                auto&      first = partial_[index];
                mapping.unlink(first);
                if (! first) nonempty_ &= ~(Mask(1) << index.to_primitive());
            }
            previous = size;
            if (size == usize()) return;
            const auto index = bucket(size);
            auto&      first = partial_[index];
            mapping.next     = first;
            if (first) first->previous = &mapping;
            first = &mapping;
            nonempty_ |= Mask(1) << index.to_primitive();
        }
    }

    auto select_mapping(usize reserved) const noexcept -> Mapping* {
        [[unsafe]] {
            if (options_.mapping_selection == PageMappingSelection::FirstFit) {
                Mapping* empty = nullptr;
                for (auto* mapping : mappings_) {
                    if (! mapping->ordinary) continue;
                    const auto& ranges = mapping->ordinary->ranges;
                    const auto  counts = ranges.counters();
                    if (counts.allocation_count == 0) {
                        if (! empty) empty = mapping;
                        continue;
                    }
                    if (usize(counts.free_bytes) >= reserved &&
                        usize(ranges.largest_free_range()) >= reserved)
                        return mapping;
                }
                return empty;
            }

            // For mappings larger than 64 pages a bucket can hold multiple lengths.
            auto buckets = nonempty_ & (~Mask(0) << bucket(reserved).to_primitive());
            while (buckets) {
                auto*    first = partial_[usize(__builtin_ctzll(buckets))];
                Mapping* best  = nullptr;
                for (auto* mapping = first; mapping; mapping = mapping->next) {
                    const auto& candidate = *mapping->ordinary;
                    if (candidate.indexed_range < reserved) continue;
                    if (! best || candidate.indexed_range < best->ordinary->indexed_range ||
                        (candidate.indexed_range == best->ordinary->indexed_range &&
                         candidate.ranges.counters().allocation_count >
                             best->ordinary->ranges.counters().allocation_count))
                        best = mapping;
                }
                if (best) return best;
                buckets &= buckets - 1;
            }
            for (auto* mapping = first_empty_; mapping; mapping = mapping->next)
                if (mapping->ordinary) return mapping;
            return nullptr;
        }
    }

    auto try_unmap(const Mapping& mapping) const noexcept -> bool {
        [[unsafe]] {
            if (release_.try_release)
                return release_.try_release(release_.context, mapping.base, mapping.backing_layout);
            as<Allocator>(upstream_).deallocate(mapping.base, mapping.backing_layout);
            return true;
        }
    }

    /// The original storage has already been released.
    [[unsafe]]
    void remove_mapping(Mapping* mapping) const noexcept {
        [[unsafe]] {
            auto index = lower_bound(mapping->base_address);
            debug_assert(index < mappings_.len() && mappings_[index] == mapping);
            --stats_.mappings;
            stats_.mapped_bytes -= mapping->backing_layout.size();
            if (mapping->ordinary)
                stats_.discarded_free_bytes -=
                    mapping->ordinary->discarded_pages * options_.page_size;
            stats_.metadata_bytes -= mapping->metadata_bytes();
            mappings_.remove(index);
            destroy_mapping(mapping);
        }
    }

    void mark_pages(OrdinaryMapping& mapping,
                    usize            first,
                    usize            count,
                    PurgeState       state) const noexcept {
        if (mapping.purge_states.is_empty()) return;
        const auto end = first + count;
        for (auto index = first; index < end; ++index) {
            auto& previous = mapping.purge_states[index];
            if (previous == PurgeState::Discarded) {
                --mapping.discarded_pages;
                stats_.discarded_free_bytes -= options_.page_size;
            } else if (previous == PurgeState::Returned || previous == PurgeState::Cold) {
                --mapping.returned_pages;
                --purgeable_pages_;
            }
            previous = state;
        }
        if (state == PurgeState::Returned) {
            mapping.returned_pages += count;
            purgeable_pages_ += count;
        } else if (state == PurgeState::Discarded) {
            mapping.discarded_pages += count;
            stats_.discarded_free_bytes += count * options_.page_size;
        }
    }

    auto reserve_span(OrdinaryMapping& mapping, Layout request, usize reserved) const
        -> Result<usize, ::alloc::RangeError> {
        auto range =
            mapping.ranges.allocate(reserved.to_primitive(), options_.page_size.to_primitive());
        if (range.is_err()) return Err(range.unwrap_err_unchecked());
        auto offset          = usize(range->offset);
        auto index           = offset / options_.page_size;
        mapping.spans[index] = Span { range->id, request };
        // Empty mappings leave the purge set until their first span is borrowed again.
        if (mapping.ranges.counters().allocation_count == 1)
            purgeable_pages_ += mapping.returned_pages;
        mark_pages(mapping, index, reserved / options_.page_size, PurgeState::Unmarked);
        return Ok(offset);
    }

    auto allocate_from_existing(Layout request, usize reserved) const
        -> Result<Option<Allocation>, AllocError> {
        auto* mapping = select_mapping(reserved);
        if (! mapping) return Ok(Option<Allocation>(None()));
        [[unsafe]] {
            auto&      ordinary = *mapping->ordinary;
            const auto before   = ordinary.ranges.counters();
            auto       result   = reserve_span(ordinary, request, reserved);
            stats_.metadata_bytes +=
                usize(ordinary.ranges.counters().metadata_bytes - before.metadata_bytes);
            if (result.is_err()) return Err(AllocError {});
            if (before.allocation_count == 0) remove_empty(*mapping);
            index_partial(*mapping);
            stats_.reserved_bytes += reserved;
            stats_.live_bytes += request.size();
            return Ok(Option<Allocation>(
                Some(Allocation { mapping->base + result->to_primitive(), request.size() })));
        }
    }

    auto
    allocate_mapping(Layout request, Layout backing, usize reserved, PageMappingKind kind) const
        -> Result<Allocation, AllocError> {
        const bool ordinary = kind == PageMappingKind::Ordinary;
        if (mappings_.try_reserve(usize(1)).is_err()) return Err(AllocError {});
        auto* mapping = make_metadata<Mapping>();
        if (! mapping) return Err(AllocError {});

        usize offset {};
        [[unsafe]] {
            mapping->backing_layout = backing;
            mapping->kind           = kind;
            if (ordinary) {
                auto* ranges      = make_metadata<OrdinaryMapping>(backing.size(), metadata_);
                mapping->ordinary = ranges;
                const auto count  = backing.size() / options_.page_size;
                if (! ranges || ranges->spans.try_reserve(count).is_err() ||
                    (release_.try_discard &&
                     ranges->purge_states.try_reserve_exact(count).is_err())) {
                    destroy_mapping(mapping);
                    return Err(AllocError {});
                }
                ranges->spans.resize_with(count, [] {
                    return Span {};
                });
                if (release_.try_discard)
                    ranges->purge_states.resize_with(count, [] {
                        return PurgeState::Unmarked;
                    });
                auto result = reserve_span(*ranges, request, reserved);
                if (result.is_err()) {
                    destroy_mapping(mapping);
                    return Err(AllocError {});
                }
                offset = *result;
            }
            auto memory = as<Allocator>(upstream_).allocate(backing);
            if (memory.is_err()) {
                destroy_mapping(mapping);
                return Err(AllocError {});
            }
            mapping->base         = static_cast<byte*>(memory->pointer);
            mapping->base_address = address(mapping->base);
            if (! ordinary) {
                auto mask = request.align() - usize(1);
                offset    = (request.align() - (mapping->base_address & mask)) & mask;
                mapping->dedicated_pointer = mapping->base + offset.to_primitive();
                mapping->dedicated_layout  = request;
            }
            stats_.metadata_bytes += mapping->metadata_bytes();
            stats_.mapped_bytes += backing.size();
            stats_.peak_mapped_bytes = stats_.peak_mapped_bytes.max(stats_.mapped_bytes);
            ++stats_.mappings;
            stats_.mapping_allocations = stats_.mapping_allocations.saturating_add(usize(1));
            auto& allocations          = mapping_allocations_[usize(unsigned(kind))];
            allocations                = allocations.saturating_add(usize(1));
            stats_.reserved_bytes += ordinary ? reserved : backing.size();
            stats_.live_bytes += request.size();
            auto* pointer = mapping->base + offset.to_primitive();
            if (ordinary) index_partial(*mapping);
            mappings_.insert(lower_bound(mapping->base_address), rstd::move(mapping));
            return Ok(Allocation { pointer, request.size() });
        }
    }

    /// Finds the original request and its reusable capacity without reading user storage.
    [[unsafe]]
    auto allocation_layout(Mapping& mapping, void* pointer) const noexcept
        -> Option<AllocationLayout> {
        [[unsafe]] {
            auto offset = address(pointer) - mapping.base_address;
            if (! mapping.ordinary) {
                if (mapping.dedicated_pointer != pointer) return None();
                return Some(AllocationLayout { &mapping.dedicated_layout,
                                               mapping.backing_layout.size() - offset });
            }
            if (offset % options_.page_size != usize()) return None();
            auto& span = mapping.ordinary->spans[offset / options_.page_size];
            if (span.layout.size() == usize()) return None();
            auto allocation = mapping.ordinary->ranges.get(span.id).unwrap();
            return Some(AllocationLayout { &span.layout, usize(allocation.size) });
        }
    }

    [[unsafe]]
    auto resize(void* pointer, Layout old_layout, Layout new_layout, bool zero) const
        -> Result<Allocation, AllocError> {
        [[unsafe]] {
            if (old_layout.size() != usize() && new_layout.size() != usize()) {
                auto* mapping = mapping_for(pointer);
                auto  current =
                    mapping ? allocation_layout(*mapping, pointer) : None<AllocationLayout>();
                if (! current || ! matches(*current->layout, old_layout))
                    rstd::panic { "invalid page allocation" };

                auto aligned = (address(pointer) & (new_layout.align() - usize(1))) == usize();
                if (aligned && new_layout.size() <= current->capacity) {
                    if (zero && new_layout.size() > old_layout.size()) {
                        auto* added =
                            static_cast<byte*>(pointer) + old_layout.size().to_primitive();
                        mem::memset(added, u8(), new_layout.size() - old_layout.size());
                    }
                    stats_.live_bytes = stats_.live_bytes - old_layout.size() + new_layout.size();
                    *current->layout  = new_layout;
                    return Ok(Allocation { pointer, new_layout.size() });
                }
            }
            auto allocation = zero ? allocate_zeroed(new_layout) : allocate(new_layout);
            if (allocation.is_ok()) {
                auto copied = old_layout.size().min(new_layout.size());
                if (copied != usize()) mem::memcpy(allocation->pointer, pointer, copied);
                deallocate(pointer, old_layout);
            }
            return allocation;
        }
    }

public:
    static auto valid_options(PageAllocatorOptions options) noexcept -> bool {
        return options.mapping_bytes != usize() &&
               page_layout(options.mapping_bytes, options.page_size).is_some();
    }

    PageAllocator(PageAllocatorOptions options,
                  AllocatorRef         upstream [[clang::lifetimebound]],
                  AllocatorRef         metadata [[clang::lifetimebound]]
                  ,
                  PageAllocatorRelease release = {}) noexcept
        : options_(options),
          release_(release),
          upstream_(upstream),
          metadata_(metadata),
          mappings_(decltype(mappings_)::make_in(metadata)) {}

    PageAllocator(const PageAllocator&)            = delete;
    PageAllocator& operator=(const PageAllocator&) = delete;
    PageAllocator(PageAllocator&&)                 = delete;
    PageAllocator& operator=(PageAllocator&&)      = delete;

    ~PageAllocator() {
        debug_assert(stats_.live_bytes == usize());
        [[unsafe]] {
            while (auto last = mappings_.pop()) {
                auto* mapping = *last;
                if (! try_unmap(*mapping) && ! try_unmap(*mapping))
                    rstd::panic { "page mapping release failed" };
                destroy_mapping(mapping);
            }
        }
    }

    auto allocate(Layout layout) const -> Result<Allocation, AllocError> {
        if (layout.size() == usize()) return Ok(Allocation { layout.dangling(), usize() });
        auto mapping = page_layout(options_.mapping_bytes, options_.page_size);
        auto span    = page_layout(layout.size(), options_.page_size);
        if (mapping.is_none() || mapping->size() == usize() || span.is_none())
            return Err(AllocError {});

        auto reserved = span->size();
        if (layout.align() <= options_.page_size && reserved < mapping->size() / usize(2)) {
            auto existing = allocate_from_existing(layout, reserved);
            if (existing.is_err()) return Err(AllocError {});
            auto allocation = existing.unwrap_unchecked();
            if (allocation.is_some()) return Ok(*allocation);
            return allocate_mapping(layout, *mapping, reserved, PageMappingKind::Ordinary);
        }

        // Since the backing is page aligned, an over-aligned request needs at most align - page
        // bytes of leading padding. Release always uses the original mapping.
        auto extra = layout.align().saturating_sub(options_.page_size);
        auto total = reserved.checked_add(extra);
        if (total.is_none()) return Err(AllocError {});
        auto backing = Layout::from_size_align(*total, options_.page_size);
        if (backing.is_none()) return Err(AllocError {});
        const auto kind =
            extra == usize() ? PageMappingKind::SizeDedicated : PageMappingKind::AlignmentDedicated;
        return allocate_mapping(layout, *backing, reserved, kind);
    }

    auto allocate_zeroed(Layout layout) const -> Result<Allocation, AllocError> {
        auto allocation = allocate(layout);
        if (allocation.is_ok() && allocation->size != usize()) {
            [[unsafe]] { mem::memset(allocation->pointer, u8(), allocation->size); }
        }
        return allocation;
    }

    /// The pointer and layout must refer to a live allocation from this allocator.
    [[unsafe]]
    void deallocate(void* pointer, Layout layout) const noexcept {
        if (layout.size() == usize()) return;
        [[unsafe]] {
            auto* mapping = mapping_for(pointer);
            auto  current =
                mapping ? allocation_layout(*mapping, pointer) : None<AllocationLayout>();
            if (! current || ! matches(*current->layout, layout))
                rstd::panic { "invalid page allocation" };
            const auto capacity = current->capacity;
            stats_.live_bytes -= layout.size();
            if (mapping->ordinary) {
                auto& ordinary = *mapping->ordinary;
                auto  index    = (address(pointer) - mapping->base_address) / options_.page_size;
                auto& span     = ordinary.spans[index];
                auto  result   = ordinary.ranges.deallocate(span.id);
                if (result.is_err()) rstd::panic { "invalid page span" };
                span = {};
                mark_pages(ordinary, index, capacity / options_.page_size, PurgeState::Returned);
                stats_.reserved_bytes -= capacity;
                index_partial(*mapping);
                if (ordinary.ranges.counters().allocation_count == 0) {
                    purgeable_pages_ -= ordinary.returned_pages;
                    keep_empty(*mapping);
                    if (stats_.retained_bytes > options_.retained_bytes)
                        trim(options_.retained_bytes);
                }
                return;
            }
            stats_.reserved_bytes -= mapping->backing_layout.size();
            if (try_unmap(*mapping)) {
                remove_mapping(mapping);
            } else {
                mapping->dedicated_pointer = nullptr;
                mapping->dedicated_layout  = {};
                unreleased_dedicated_bytes_ += mapping->backing_layout.size();
                keep_empty(*mapping);
            }
        }
    }

    [[unsafe]]
    auto grow(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        debug_assert(new_layout.size() >= old_layout.size());
        [[unsafe]] { return resize(pointer, old_layout, new_layout, false); }
    }

    [[unsafe]]
    auto grow_zeroed(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        debug_assert(new_layout.size() >= old_layout.size());
        [[unsafe]] { return resize(pointer, old_layout, new_layout, true); }
    }

    [[unsafe]]
    auto shrink(void* pointer, Layout old_layout, Layout new_layout) const
        -> Result<Allocation, AllocError> {
        debug_assert(new_layout.size() <= old_layout.size());
        [[unsafe]] { return resize(pointer, old_layout, new_layout, false); }
    }

    auto trim(usize retain = {}) const noexcept -> PageTrimReport {
        PageTrimReport result;
        [[unsafe]] {
            for (auto* mapping = first_empty_; mapping && stats_.retained_bytes > retain;) {
                auto* next = mapping->next;
                if (try_unmap(*mapping)) {
                    auto size = mapping->backing_layout.size();
                    if (! mapping->ordinary) unreleased_dedicated_bytes_ -= size;
                    remove_empty(*mapping);
                    remove_mapping(mapping);
                    result.bytes += size;
                    ++result.mappings;
                } else {
                    ++result.failed_mappings;
                }
                mapping = next;
            }
        }
        return result;
    }

private:
    auto purge_pages(PagePurgeOptions options, bool delayed) const noexcept -> PagePurgeReport {
        PagePurgeReport result { .supported = release_.try_discard != nullptr };
        if (purgeable_pages_ == usize()) return result;
        auto eligible = [delayed](PurgeState state) {
            return state == PurgeState::Cold || (! delayed && state == PurgeState::Returned);
        };
        auto remaining_pages  = options.max_bytes / options_.page_size;
        auto remaining_ranges = options.max_ranges;
        [[unsafe]] {
            for (auto* mapping : mappings_) {
                if (remaining_pages == usize() || remaining_ranges == usize()) break;
                auto* ordinary = mapping->ordinary;
                if (! ordinary || ordinary->returned_pages == usize() ||
                    ordinary->ranges.counters().allocation_count == 0)
                    continue;
                auto& states = ordinary->purge_states;
                for (usize index {}; index < states.len() && remaining_pages != usize() &&
                                     remaining_ranges != usize();) {
                    if (! eligible(states[index])) {
                        if (states[index] == PurgeState::Returned) states[index] = PurgeState::Cold;
                        ++index;
                        continue;
                    }
                    const auto first = index;
                    const auto limit = index + remaining_pages.min(states.len() - index);
                    do {
                        ++index;
                    } while (index < limit && eligible(states[index]));
                    const auto count = index - first;
                    const auto bytes = count * options_.page_size;
                    remaining_pages -= count;
                    --remaining_ranges;
                    auto* pointer = mapping->base + (first * options_.page_size).to_primitive();
                    if (release_.try_discard(release_.context, pointer, bytes)) {
                        mark_pages(*ordinary, first, count, PurgeState::Discarded);
                        result.bytes += bytes;
                        ++result.ranges;
                    } else {
                        // Give later ranges a turn if the same discard keeps failing.
                        if (delayed) mark_pages(*ordinary, first, count, PurgeState::Returned);
                        ++result.failed_ranges;
                    }
                }
            }
        }
        purged_bytes_  = purged_bytes_.saturating_add(result.bytes);
        failed_purges_ = failed_purges_.saturating_add(result.failed_ranges);
        return result;
    }

public:
    /// Discards returned pages within partially occupied mappings regardless of age.
    auto purge(PagePurgeOptions options = {}) const noexcept -> PagePurgeReport {
        return purge_pages(options, false);
    }

    /// Advances at most one generation per second of monotonic time.
    auto maintain(u64 now_ms, PagePurgeOptions options = {}) const noexcept -> PagePurgeReport {
        if (last_maintenance_ms_ && now_ms.saturating_sub(*last_maintenance_ms_) < u64(1000))
            return { .supported = release_.try_discard != nullptr };
        last_maintenance_ms_ = Some(now_ms);
        return purge_pages(options, true);
    }

    auto snapshot() const noexcept -> PageAllocatorSnapshot {
        PageAllocatorSnapshot result;
        result.usage                = statistics();
        result.page_size            = options_.page_size;
        result.purge_supported      = release_.try_discard != nullptr;
        result.purgeable_bytes      = purgeable_pages_ * options_.page_size;
        result.discarded_free_bytes = result.usage.discarded_free_bytes;
        result.purged_bytes         = purged_bytes_;
        result.failed_purges        = failed_purges_;
        if (const auto layout = page_layout(options_.mapping_bytes, options_.page_size))
            result.mapping_bytes = layout->size();
        for (usize i {}; i < result.groups.len(); ++i)
            result.groups[i].allocations = mapping_allocations_[i];
        [[unsafe]] {
            for (auto* mapping : mappings_) {
                auto& group = result.groups[usize(unsigned(mapping->kind))];
                ++group.mappings;
                group.mapped_bytes += mapping->backing_layout.size();
                if (! mapping->ordinary) continue;
                const auto usage               = mapping->ordinary->ranges.statistics();
                const auto largest             = usize(usage.largest_free_range);
                result.largest_free_span_bytes = result.largest_free_span_bytes.max(largest);
                if (usage.allocation_count == 0) {
                    result.empty_free_bytes += usize(usage.free_bytes);
                } else if (usage.free_bytes != 0) {
                    result.partial_free_bytes += usize(usage.free_bytes);
                    ++result.partial_mappings_with_free;
                    result.largest_partial_free_span_bytes =
                        result.largest_partial_free_span_bytes.max(largest);
                }
            }
        }
        return result;
    }

    auto statistics() const noexcept -> PageAllocatorStatistics {
        auto result = stats_;
        result.metadata_bytes += mappings_.capacity() * usize(sizeof(Mapping*));
        result.free_bytes =
            result.mapped_bytes - result.reserved_bytes - unreleased_dedicated_bytes_;
        return result;
    }
};
} // namespace rstd::alloc

namespace rstd
{
template<>
struct Impl<alloc::Allocator, alloc::PageAllocator>
    : DefaultInImpl<alloc::Allocator, alloc::PageAllocator> {
    auto allocate(alloc::Layout layout) const { return this->self().allocate(layout); }
    auto allocate_zeroed(alloc::Layout layout) const {
        return this->self().allocate_zeroed(layout);
    }
    [[unsafe]]
    void deallocate(void* pointer, alloc::Layout layout) const noexcept {
        [[unsafe]] { this->self().deallocate(pointer, layout); }
    }
    [[unsafe]]
    auto grow(void* pointer, alloc::Layout old_layout, alloc::Layout new_layout) const {
        [[unsafe]] { return this->self().grow(pointer, old_layout, new_layout); }
    }
    [[unsafe]]
    auto grow_zeroed(void* pointer, alloc::Layout old_layout, alloc::Layout new_layout) const {
        [[unsafe]] { return this->self().grow_zeroed(pointer, old_layout, new_layout); }
    }
    [[unsafe]]
    auto shrink(void* pointer, alloc::Layout old_layout, alloc::Layout new_layout) const {
        [[unsafe]] { return this->self().shrink(pointer, old_layout, new_layout); }
    }
};
} // namespace rstd
