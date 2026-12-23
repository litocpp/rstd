#include <rstd/test/gtest.hpp>
#if defined(__linux__)
#include <sys/mman.h>
#endif

import rstd;

using namespace rstd::prelude;
using rstd::alloc::AllocError;
using rstd::alloc::Allocation;
using rstd::alloc::Allocator;
using rstd::alloc::SharedHeap;
using rstd::alloc::Layout;
using rstd::alloc::PageAllocator;
using rstd::alloc::PageAllocatorOptions;
using rstd::alloc::PageAllocatorRelease;
using rstd::alloc::PageMappingSelection;
using rstd::alloc::PoolOptions;
using rstd::alloc::ThreadCacheOptions;

namespace
{
struct TestAllocator {
    bool          fail {};
    mutable usize allocations {};
    mutable usize releases {};
};

auto layout(usize bytes, usize align = usize(16)) -> Layout {
    return Layout::from_size_align(bytes, align).unwrap();
}
} // namespace

template<>
struct rstd::Impl<Allocator, TestAllocator> : rstd::ImplBase<TestAllocator> {
    auto allocate(Layout value) const -> Result<Allocation, AllocError> {
        if (this->self().fail) return Err(AllocError {});
        auto result = rstd::as<Allocator>(::alloc::GLOBAL).allocate(value);
        if (result.is_ok()) ++this->self().allocations;
        return result;
    }

    void deallocate(void* ptr, Layout value) const noexcept {
        ++this->self().releases;
        [[unsafe]] { rstd::as<Allocator>(::alloc::GLOBAL).deallocate(ptr, value); }
    }
};

TEST(SharedHeap, ReusesReturnedSpansAcrossPoolsAndReleasesIdleMappings) {
    auto        heap = SharedHeap::try_make().unwrap();
    PoolOptions small_options { .retained_bytes         = usize(),
                                .target_blocks_per_slab = usize(8),
                                .min_slab_bytes         = heap.page_size(),
                                .slab_granularity       = heap.page_size() };
    auto        large_options    = small_options;
    large_options.min_slab_bytes = heap.page_size() * usize(2);
    auto small                   = heap.try_make_pool(small_options).unwrap();
    auto large                   = heap.try_make_pool(large_options).unwrap();

    auto input  = layout(usize(32));
    auto other  = layout(usize(321));
    auto first  = small.allocate(input).unwrap();
    auto spans  = heap.allocator();
    auto anchor = rstd::as<Allocator>(spans).allocate(layout(heap.page_size())).unwrap();
    EXPECT_EQ(heap.statistics().mappings, usize(1));
    [[unsafe]] { small.deallocate(first.pointer, input); }
    EXPECT_EQ(small.statistics().reserved_bytes, usize());
    auto second = large.allocate(other).unwrap();
    EXPECT_EQ(heap.statistics().mapping_allocations, usize(1));
    EXPECT_EQ(large.statistics().live_bytes, other.size());
    EXPECT_EQ(heap.trim().mappings, usize());
    [[unsafe]] {
        large.deallocate(second.pointer, other);
        rstd::as<Allocator>(spans).deallocate(anchor.pointer, layout(heap.page_size()));
    }
    EXPECT_EQ(heap.statistics().reserved_bytes, usize());
    auto released = heap.trim();
    EXPECT_EQ(released.mappings, usize(1));
    EXPECT_EQ(released.failed_mappings, usize());
    EXPECT_EQ(heap.statistics().mapped_bytes, usize());
}

TEST(SharedHeap, PreservesLayoutForZeroResizeAndOveralignedAllocations) {
    auto heap             = SharedHeap::try_make().unwrap();
    auto spans            = heap.allocator();
    auto zero             = layout(usize(), heap.page_size());
    auto empty_allocation = rstd::as<Allocator>(spans).allocate(zero).unwrap();
    EXPECT_EQ(empty_allocation.pointer, zero.dangling());
    EXPECT_EQ(heap.statistics().mappings, usize());
    auto input    = layout(usize(67), heap.page_size() * usize(8));
    auto original = rstd::as<Allocator>(spans).allocate_zeroed(input).unwrap();
    [[unsafe]] {
        auto* bytes = static_cast<unsigned char*>(original.pointer);
        EXPECT_EQ(reinterpret_cast<rstd::size_t>(bytes) % input.align().to_primitive(), 0u);
        EXPECT_EQ(bytes[0], 0u);
        EXPECT_EQ(bytes[66], 0u);
        bytes[0]    = 42;
        auto target = layout(usize(96), input.align());
        auto grown =
            rstd::as<Allocator>(spans).grow_zeroed(original.pointer, input, target).unwrap();
        EXPECT_EQ(grown.pointer, original.pointer);
        bytes = static_cast<unsigned char*>(grown.pointer);
        EXPECT_EQ(bytes[0], 42u);
        EXPECT_EQ(bytes[67], 0u);
        EXPECT_EQ(bytes[95], 0u);
        auto shrunk = rstd::as<Allocator>(spans).shrink(grown.pointer, target, zero).unwrap();
        EXPECT_EQ(shrunk.pointer, zero.dangling());
        EXPECT_EQ(heap.statistics().mapped_bytes, usize());
    }
}

TEST(SharedHeap, FailedMappingAndResizePreserveIndicesAndOriginalAllocation) {
    TestAllocator upstream {};
    TestAllocator metadata {};
    PageAllocator pages(PageAllocatorOptions {},
                        ::alloc::allocator_ref(upstream),
                        ::alloc::allocator_ref(metadata));
    auto          source = layout(usize(100));
    auto          target = layout(usize(512 * 1024));
    EXPECT_EQ(pages.statistics().mapped_bytes, usize());
    metadata.fail = true;
    EXPECT_TRUE(pages.allocate(source).is_err());
    EXPECT_EQ(upstream.allocations, upstream.releases);
    metadata.fail = false;
    upstream.fail = true;
    EXPECT_TRUE(pages.allocate(source).is_err());
    EXPECT_EQ(pages.statistics().mapped_bytes, usize());
    upstream.fail = false;
    auto first    = pages.allocate(source).unwrap();
    [[unsafe]] { static_cast<unsigned char*>(first.pointer)[0] = 19; }
    auto before   = pages.statistics();
    upstream.fail = true;
    [[unsafe]] {
        auto grown = rstd::as<Allocator>(pages).grow(first.pointer, source, target);
        EXPECT_TRUE(grown.is_err());
        EXPECT_EQ(static_cast<unsigned char*>(first.pointer)[0], 19u);
        EXPECT_EQ(pages.statistics().live_bytes, before.live_bytes);
        EXPECT_EQ(pages.statistics().mapped_bytes, before.mapped_bytes);
        pages.deallocate(first.pointer, source);
        EXPECT_EQ(pages.trim().mappings, usize(1));
        EXPECT_EQ(upstream.allocations, upstream.releases);
    }
}

TEST(SharedHeap, FailedUnmapRetainsMappingUntilRetry) {
    TestAllocator        upstream {};
    bool                 fail = true;
    PageAllocatorRelease release {
        .context = &fail,
        .try_release =
            +[](void* context, void* pointer, Layout value) noexcept {
                [[unsafe]] {
                    if (*static_cast<bool*>(context)) return false;
                    rstd::as<Allocator>(::alloc::GLOBAL).deallocate(pointer, value);
                }
                return true;
            }
    };
    PageAllocator pages(PageAllocatorOptions {},
                        ::alloc::allocator_ref(upstream),
                        ::alloc::allocator_ref(::alloc::GLOBAL),
                        release);
    auto          input  = layout(usize(65));
    auto          object = pages.allocate(input).unwrap();
    [[unsafe]] { pages.deallocate(object.pointer, input); }
    auto before = pages.statistics();
    auto failed = pages.trim();
    EXPECT_EQ(failed.failed_mappings, usize(1));
    EXPECT_EQ(failed.mappings, usize());
    EXPECT_EQ(pages.statistics().mapped_bytes, before.mapped_bytes);
    fail = false;
    EXPECT_EQ(pages.trim().mappings, usize(1));
    EXPECT_EQ(pages.statistics().mapped_bytes, usize());
}

TEST(SharedHeap, LongestFreeRangePreservesLargeSpansForLaterRequests) {
    EXPECT_EQ(PageAllocatorOptions {}.mapping_selection, PageMappingSelection::FirstFit);
    for (auto policy : { PageMappingSelection::FirstFit, PageMappingSelection::LongestFreeRange }) {
        auto                 source = ::alloc::allocator_ref(::alloc::GLOBAL);
        PageAllocatorOptions options { .mapping_bytes     = usize(16 * 4096),
                                       .mapping_selection = policy };
        PageAllocator        pages(options, source, source);
        const auto           single = layout(options.page_size);
        const auto           four   = layout(options.page_size * usize(4));
        const auto           six    = layout(options.page_size * usize(6));
        void*                slots[32] {};
        for (auto& slot : slots) slot = pages.allocate(single).unwrap().pointer;
        EXPECT_EQ(pages.snapshot().largest_free_span_bytes, usize());
        [[unsafe]] {
            const auto low  = reinterpret_cast<rstd::uintptr_t>(slots[0]) <
                                      reinterpret_cast<rstd::uintptr_t>(slots[16])
                                  ? 0u
                                  : 16u;
            const auto high = 16u - low;
            for (unsigned i = 0; i < 6; ++i) pages.deallocate(slots[low + i], single);
            for (unsigned i = 0; i < 4; ++i) pages.deallocate(slots[high + i], single);
            const bool lfr   = policy == PageMappingSelection::LongestFreeRange;
            auto       small = pages.allocate(four).unwrap();
            EXPECT_EQ(small.pointer, slots[lfr ? high : low]);
            auto large = pages.allocate(six).unwrap();
            if (lfr) EXPECT_EQ(large.pointer, slots[low]);
            EXPECT_EQ(pages.statistics().mapping_allocations, usize(lfr ? 2 : 3));
            pages.deallocate(small.pointer, four);
            pages.deallocate(large.pointer, six);
            for (unsigned i = 6; i < 16; ++i) pages.deallocate(slots[low + i], single);
            for (unsigned i = 4; i < 16; ++i) pages.deallocate(slots[high + i], single);
            pages.trim();
            EXPECT_EQ(pages.statistics().mapped_bytes, usize());
        }
    }
}

TEST(SharedHeap, LongestFreeRangePrefersMoreSpansThenReusesEmptyMappings) {
    PageAllocatorOptions options { .mapping_bytes     = usize(8 * 4096),
                                   .mapping_selection = PageMappingSelection::LongestFreeRange };
    auto                 source = ::alloc::allocator_ref(::alloc::GLOBAL);
    PageAllocator        pages(options, source, source);
    const auto           one   = layout(options.page_size);
    const auto           two   = layout(options.page_size * usize(2));
    const auto           three = layout(options.page_size * usize(3));
    auto                 a     = pages.allocate(three).unwrap();
    auto                 b     = pages.allocate(three).unwrap();
    auto                 end   = pages.allocate(two).unwrap();
    void*                many[8] {};
    for (auto& slot : many) slot = pages.allocate(one).unwrap().pointer;
    [[unsafe]] {
        pages.deallocate(many[0], one);
        pages.deallocate(many[1], one);
        pages.deallocate(end.pointer, two);
    }
    auto chosen = pages.allocate(two).unwrap();
    EXPECT_EQ(chosen.pointer, many[0]);
    [[unsafe]] {
        pages.deallocate(a.pointer, three);
        pages.deallocate(b.pointer, three);
        pages.deallocate(chosen.pointer, two);
    }
    EXPECT_EQ(pages.statistics().retained_bytes, options.mapping_bytes);
    auto partial = pages.allocate(two).unwrap();
    EXPECT_EQ(partial.pointer, many[0]);
    auto recycled = pages.allocate(three).unwrap();
    EXPECT_EQ(recycled.pointer, a.pointer);
    EXPECT_EQ(pages.statistics().mapping_allocations, usize(2));
    EXPECT_EQ(pages.statistics().retained_bytes, usize());
    [[unsafe]] {
        pages.deallocate(partial.pointer, two);
        pages.deallocate(recycled.pointer, three);
        for (unsigned i = 2; i < 8; ++i) pages.deallocate(many[i], one);
    }
    EXPECT_EQ(pages.trim().mappings, usize(2));
}

TEST(SharedHeap, LongestFreeRangeChoosesExactLengthsInWideBuckets) {
    PageAllocatorOptions options { .mapping_bytes     = usize(128 * 4096 - 1),
                                   .mapping_selection = PageMappingSelection::LongestFreeRange };
    auto                 source = ::alloc::allocator_ref(::alloc::GLOBAL);
    PageAllocator        pages(options, source, source);
    const auto           large   = layout(options.page_size * usize(62));
    const auto           four    = layout(options.page_size * usize(4));
    const auto           three   = layout(options.page_size * usize(3));
    const auto           one     = layout(options.page_size);
    auto                 a       = pages.allocate(large).unwrap();
    auto                 b       = pages.allocate(large).unwrap();
    auto                 longer  = pages.allocate(four).unwrap();
    auto                 c       = pages.allocate(large).unwrap();
    auto                 d       = pages.allocate(large).unwrap();
    auto                 shorter = pages.allocate(three).unwrap();
    auto                 tail    = pages.allocate(one).unwrap();
    [[unsafe]] {
        pages.deallocate(shorter.pointer, three);
        pages.deallocate(longer.pointer, four);
    }
    auto first = pages.allocate(three).unwrap();
    EXPECT_EQ(first.pointer, shorter.pointer);
    [[unsafe]] { pages.deallocate(first.pointer, three); }
    auto second = pages.allocate(four).unwrap();
    EXPECT_EQ(second.pointer, longer.pointer);
    EXPECT_EQ(pages.statistics().mapping_allocations, usize(2));
    [[unsafe]] {
        pages.deallocate(second.pointer, four);
        pages.deallocate(tail.pointer, one);
        for (auto span : { a, b, c, d }) pages.deallocate(span.pointer, large);
    }
    EXPECT_EQ(pages.statistics().mapped_bytes, usize());
}

TEST(SharedHeap, LongestFreeRangeKeepsCandidatesAfterFailedReservations) {
    TestAllocator        upstream {};
    TestAllocator        metadata {};
    PageAllocatorOptions options { .mapping_selection = PageMappingSelection::LongestFreeRange };
    PageAllocator        pages(
        options, ::alloc::allocator_ref(upstream), ::alloc::allocator_ref(metadata));
    const auto one = layout(options.page_size);
    upstream.fail  = true;
    EXPECT_TRUE(pages.allocate(one).is_err());
    upstream.fail = false;
    void* live[64] {};
    live[0]        = pages.allocate(one).unwrap().pointer;
    metadata.fail  = true;
    unsigned count = 1;
    for (; count < 64; ++count) {
        auto added = pages.allocate(one);
        if (added.is_err()) break;
        [[unsafe]] { live[count] = added->pointer; }
    }
    EXPECT_LT(count, 64u);
    EXPECT_EQ(pages.statistics().live_bytes, options.page_size * usize(count));
    metadata.fail = false;
    auto retry    = pages.allocate(one).unwrap();
    EXPECT_EQ(pages.statistics().mapping_allocations, usize(1));
    [[unsafe]] {
        pages.deallocate(retry.pointer, one);
        for (unsigned i = 0; i < count; ++i) pages.deallocate(live[i], one);
    }
    EXPECT_EQ(pages.trim().mappings, usize(1));
    EXPECT_EQ(upstream.allocations, upstream.releases);
}

TEST(SharedHeap, CacheIsOptionalAndDrainsOnThreadExit) {
    for (auto capacity : { usize(), usize(16 * 1024) }) {
        auto heap      = SharedHeap::try_make().unwrap();
        auto pool      = heap.try_make_pool(PoolOptions { .retained_bytes         = usize(),
                                                          .target_blocks_per_slab = usize(16),
                                                          .min_slab_bytes         = heap.page_size(),
                                                          .slab_granularity       = heap.page_size() },
                                            ThreadCacheOptions { .capacity_bytes = capacity })
                             .unwrap();
        auto input     = layout(usize(64));
        auto from_main = pool.allocate(input).unwrap();
        pool.flush_thread_cache();
        auto worker      = rstd::thread::spawn([pool = pool.clone(), input, from_main]() mutable {
                          auto first = pool.allocate(input).unwrap();
                          [[unsafe]] {
                              pool.deallocate(from_main.pointer, input);
                              pool.deallocate(first.pointer, input);
                          }
                          auto reused = pool.allocate(input).unwrap();
                          [[unsafe]] { pool.deallocate(reused.pointer, input); }
                          return pool.statistics().cached_block_bytes;
                           }).unwrap();
        auto before_exit = rstd::move(worker).join().unwrap();
        EXPECT_EQ(before_exit != usize(), capacity != usize());
        EXPECT_LE(before_exit, capacity);
        EXPECT_EQ(pool.statistics().cached_block_bytes, usize());
        EXPECT_EQ(pool.statistics().cache_hits != usize(), capacity != usize());
        EXPECT_EQ(pool.statistics().live_bytes, usize());
        EXPECT_EQ(heap.trim().mappings, usize(1));
        EXPECT_EQ(heap.statistics().mapped_bytes, usize());
    }
}

TEST(SharedHeap, PreferFullerSlabsKeepsTheSparseSlabAvailableForRelease) {
    auto            heap = SharedHeap::try_make().unwrap();
    PoolOptions     options { .slab_bytes     = usize(1024),
                              .retained_bytes = usize(),
                              .size_classes   = rstd::alloc::PoolSizeClasses::Fine,
                              .slab_selection = rstd::alloc::PoolSlabSelection::PreferFuller };
    auto            pool  = heap.try_make_pool(options).unwrap();
    auto            input = layout(usize(96));
    Vec<Allocation> dense, sparse;
    dense.push(pool.allocate(input).unwrap());
    auto  first = pool.snapshot();
    usize slots;
    for (const auto& size_class : first.classes) slots += size_class.slots_per_slab;
    ASSERT_GT(slots, usize(2));
    for (usize i(1); i < slots; ++i) dense.push(pool.allocate(input).unwrap());
    for (usize i; i < slots; ++i) sparse.push(pool.allocate(input).unwrap());

    [[unsafe]] {
        pool.deallocate(dense[usize()].pointer, input);
        for (usize i; i < slots - usize(1); ++i) pool.deallocate(sparse[i].pointer, input);
    }
    auto chosen = pool.allocate(input).unwrap();
    EXPECT_EQ(chosen.pointer, dense[usize()].pointer);
    [[unsafe]] { pool.deallocate(sparse[slots - usize(1)].pointer, input); }

    const auto packed = pool.snapshot();
    EXPECT_EQ(packed.usage.slabs, usize(1));
    for (const auto& size_class : packed.classes) {
        if (size_class.slabs.slabs == usize()) continue;
        const auto& usage = size_class.slabs;
        EXPECT_EQ(size_class.capacity_bytes, input.size());
        EXPECT_EQ(usage.occupancy[usize(5)], usize(1));
        EXPECT_EQ(usage.occupied_slots, slots);
        EXPECT_EQ(usage.reusable_slot_bytes, usize());
        EXPECT_EQ(usage.slab_header_bytes + usage.padding_bytes, packed.usage.free_bytes());
    }
    [[unsafe]] {
        pool.deallocate(chosen.pointer, input);
        for (usize i(1); i < slots; ++i) pool.deallocate(dense[i].pointer, input);
    }
    EXPECT_EQ(pool.snapshot().usage.slabs, usize());
}

TEST(SharedHeap, SnapshotsAccountForCachedSlotsAndDedicatedBlocks) {
    auto heap = SharedHeap::try_make().unwrap();
    auto pool =
        heap.try_make_pool({}, ThreadCacheOptions { .capacity_bytes = usize(8192) }).unwrap();
    auto pooled    = layout(usize(96));
    auto dedicated = layout(usize(31), usize(64));
    auto first     = pool.allocate(pooled).unwrap();
    auto second    = pool.allocate(dedicated).unwrap();
    [[unsafe]] { pool.deallocate(first.pointer, pooled); }
    const auto snapshot = pool.snapshot();
    EXPECT_GT(snapshot.usage.cached_block_bytes, usize());
    EXPECT_EQ(snapshot.dedicated.slabs, usize(1));
    EXPECT_EQ(snapshot.dedicated.occupancy[usize(5)], usize(1));
    usize available = snapshot.dedicated.slab_header_bytes + snapshot.dedicated.padding_bytes;
    for (const auto& size_class : snapshot.classes) {
        const auto& usage = size_class.slabs;
        EXPECT_EQ(usage.occupied_slots * size_class.stride_bytes,
                  size_class.slabs.slabs == usize() ? usize() : snapshot.usage.cached_block_bytes);
        available += usage.reusable_slot_bytes + usage.slab_header_bytes + usage.padding_bytes;
    }
    EXPECT_EQ(snapshot.usage.free_bytes(), available + snapshot.usage.cached_block_bytes);
    [[unsafe]] { pool.deallocate(second.pointer, dedicated); }
    pool.trim();
    EXPECT_EQ(pool.snapshot().usage.slabs, usize());
}

TEST(SharedHeap, SnapshotsDistinguishMappingReasonsAndReturnedSpans) {
    using rstd::alloc::PageMappingKind;
    auto       heap          = SharedHeap::try_make().unwrap();
    auto       allocator     = heap.allocator();
    const auto page          = heap.page_size();
    const auto mapping_bytes = heap.snapshot().mapping_bytes;
    auto       ordinary      = layout(page);
    auto       large         = layout(mapping_bytes / usize(2));
    auto       aligned       = layout(page, page * usize(4));
    auto       first         = rstd::as<Allocator>(allocator).allocate(ordinary).unwrap();
    auto       second        = rstd::as<Allocator>(allocator).allocate(large).unwrap();
    auto       third         = rstd::as<Allocator>(allocator).allocate(aligned).unwrap();
    auto       snapshot      = heap.snapshot();
    EXPECT_EQ(snapshot.usage.mappings, usize(3));
    EXPECT_EQ(snapshot.groups[usize(unsigned(PageMappingKind::Ordinary))].mapped_bytes,
              mapping_bytes);
    EXPECT_EQ(snapshot.groups[usize(unsigned(PageMappingKind::SizeDedicated))].allocations,
              usize(1));
    EXPECT_EQ(snapshot.groups[usize(unsigned(PageMappingKind::AlignmentDedicated))].allocations,
              usize(1));
    EXPECT_EQ(snapshot.empty_free_bytes, usize());
    EXPECT_EQ(snapshot.partial_free_bytes, mapping_bytes - page);
    EXPECT_EQ(snapshot.largest_partial_free_span_bytes, snapshot.partial_free_bytes);
    EXPECT_EQ(snapshot.partial_mappings_with_free, usize(1));

    [[unsafe]] {
        rstd::as<Allocator>(allocator).deallocate(first.pointer, ordinary);
        rstd::as<Allocator>(allocator).deallocate(second.pointer, large);
        rstd::as<Allocator>(allocator).deallocate(third.pointer, aligned);
    }
    snapshot = heap.snapshot();
    EXPECT_EQ(snapshot.usage.mappings, usize(1));
    EXPECT_EQ(snapshot.usage.mapping_allocations, usize(3));
    EXPECT_EQ(snapshot.empty_free_bytes, mapping_bytes);
    EXPECT_EQ(snapshot.largest_free_span_bytes, mapping_bytes);
    EXPECT_EQ(snapshot.partial_free_bytes, usize());
}

namespace
{
struct DiscardProbe {
    bool  fail {};
    void* start {};
    usize bytes {}, calls {};

    auto release() -> PageAllocatorRelease {
        return { .context     = this,
                 .try_discard = +[](void* context, void* pointer, usize bytes) noexcept {
                     [[unsafe]] {
                         auto& call = *static_cast<DiscardProbe*>(context);
                         call.start = pointer;
                         call.bytes = bytes;
                         ++call.calls;
                         return ! call.fail;
                     }
                 } };
    }
};
} // namespace

TEST(SharedHeap, MaintenanceAgesReturnedPagesAndResetsAgeOnReuse) {
    DiscardProbe  probe;
    auto          source = ::alloc::allocator_ref(::alloc::GLOBAL);
    PageAllocator pages(PageAllocatorOptions {}, source, source, probe.release());
    const auto    page   = pages.snapshot().page_size;
    const auto    single = layout(page);
    const auto    pair   = layout(page * usize(2));
    auto          anchor = pages.allocate(single).unwrap();
    auto          span   = pages.allocate(pair).unwrap();
    auto          last   = pages.allocate(single).unwrap();
    [[unsafe]] { pages.deallocate(span.pointer, pair); }
    EXPECT_EQ(pages.maintain(u64()).bytes, usize());
    EXPECT_EQ(pages.maintain(u64(999)).bytes, usize());
    EXPECT_EQ(pages.snapshot().purgeable_bytes, pair.size());
    EXPECT_EQ(probe.calls, usize());

    auto reused = pages.allocate(single).unwrap();
    EXPECT_EQ(reused.pointer, span.pointer);
    [[unsafe]] { pages.deallocate(reused.pointer, single); }
    EXPECT_EQ(pages.maintain(u64(1000)).bytes, page);
    [[unsafe]] { EXPECT_EQ(probe.start, static_cast<byte*>(span.pointer) + page.to_primitive()); }
    EXPECT_EQ(pages.statistics().discarded_free_bytes, page);
    EXPECT_EQ(pages.maintain(u64(1000)).bytes, usize());
    EXPECT_EQ(pages.maintain(u64(1999)).bytes, usize());
    EXPECT_EQ(pages.snapshot().purgeable_bytes, page);
    EXPECT_EQ(pages.maintain(u64(2000)).bytes, page);
    EXPECT_EQ(probe.start, span.pointer);
    EXPECT_EQ(pages.statistics().discarded_free_bytes, pair.size());

    auto prefix = pages.allocate(single).unwrap();
    EXPECT_EQ(prefix.pointer, span.pointer);
    EXPECT_EQ(pages.statistics().discarded_free_bytes, page);
    [[unsafe]] { pages.deallocate(prefix.pointer, single); }
    EXPECT_EQ(pages.maintain(u64(60000)).bytes, usize());
    [[unsafe]] { pages.deallocate(last.pointer, single); }
    EXPECT_EQ(pages.purge().ranges, usize(2));
    EXPECT_EQ(pages.statistics().discarded_free_bytes, page * usize(3));
    [[unsafe]] { pages.deallocate(anchor.pointer, single); }
    EXPECT_EQ(pages.maintain(u64(61000)).bytes, usize());
    EXPECT_EQ(pages.statistics().discarded_free_bytes, page * usize(3));
    EXPECT_EQ(pages.snapshot().purgeable_bytes, usize());
    auto borrowed = pages.allocate(pair).unwrap();
    EXPECT_EQ(pages.statistics().discarded_free_bytes, page * usize(2));
    EXPECT_EQ(pages.snapshot().purgeable_bytes, usize());
    [[unsafe]] { pages.deallocate(borrowed.pointer, pair); }
    EXPECT_EQ(pages.trim().mappings, usize(1));
    EXPECT_EQ(pages.statistics().discarded_free_bytes, usize());
    EXPECT_EQ(pages.snapshot().purged_bytes, page * usize(4));
}

TEST(SharedHeap, MaintenanceBoundsAttemptsAndRetriesAfterFailure) {
    DiscardProbe  probe { .fail = true };
    auto          source = ::alloc::allocator_ref(::alloc::GLOBAL);
    PageAllocator pages(PageAllocatorOptions {}, source, source, probe.release());
    const auto    page   = pages.snapshot().page_size;
    const auto    single = layout(page);
    const auto    pair   = layout(page * usize(2));
    auto          anchor = pages.allocate(single).unwrap();
    auto          first  = pages.allocate(pair).unwrap();
    auto          live   = pages.allocate(single).unwrap();
    auto          second = pages.allocate(single).unwrap();
    [[unsafe]] {
        pages.deallocate(first.pointer, pair);
        pages.deallocate(second.pointer, single);
    }
    EXPECT_EQ(pages.maintain(u64(100)).bytes, usize());
    const auto failed = pages.maintain(u64(30100), { .max_ranges = usize(1) });
    EXPECT_EQ(failed.failed_ranges, usize(1));
    EXPECT_EQ(probe.calls, usize(1));
    EXPECT_EQ(pages.statistics().discarded_free_bytes, usize());
    EXPECT_EQ(pages.snapshot().purgeable_bytes, page * usize(3));

    probe.fail = false;
    EXPECT_EQ(pages.maintain(u64(30101)).bytes, usize());
    EXPECT_EQ(pages.maintain(u64(31100), { .max_bytes = page }).bytes, page);
    EXPECT_EQ(probe.start, second.pointer);
    EXPECT_EQ(pages.maintain(u64(32100)).bytes, pair.size());
    EXPECT_EQ(pages.snapshot().failed_purges, usize(1));
    EXPECT_EQ(pages.statistics().discarded_free_bytes, page * usize(3));
    EXPECT_EQ(pages.maintain(u64(33100)).ranges, usize());
    [[unsafe]] {
        pages.deallocate(live.pointer, single);
        pages.deallocate(anchor.pointer, single);
    }
}

TEST(SharedHeap, PurgeBudgetAndFailurePreserveReturnedPagesForRetry) {
    DiscardProbe  probe { .fail = true };
    auto          source = ::alloc::allocator_ref(::alloc::GLOBAL);
    PageAllocator pages(PageAllocatorOptions {}, source, source, probe.release());
    const auto    page      = pages.snapshot().page_size;
    const auto    single    = layout(page);
    const auto    pair      = layout(page * usize(2));
    auto          anchor    = pages.allocate(single).unwrap();
    auto          first     = pages.allocate(pair).unwrap();
    auto          barrier   = pages.allocate(single).unwrap();
    auto          second    = pages.allocate(single).unwrap();
    auto          dedicated = layout(pages.snapshot().mapping_bytes);
    auto          separate  = pages.allocate(dedicated).unwrap();
    EXPECT_EQ(pages.snapshot().purgeable_bytes, usize());
    EXPECT_EQ(pages.purge().ranges, usize());
    [[unsafe]] {
        pages.deallocate(first.pointer, pair);
        pages.deallocate(second.pointer, single);
        pages.deallocate(separate.pointer, dedicated);
    }

    const auto original = pages.snapshot();
    EXPECT_TRUE(original.purge_supported);
    EXPECT_EQ(original.purgeable_bytes, page * usize(3));
    const auto failed = pages.purge({ .max_bytes = page + usize(1), .max_ranges = usize(1) });
    EXPECT_TRUE(failed.supported);
    EXPECT_EQ(failed.bytes, usize());
    EXPECT_EQ(failed.failed_ranges, usize(1));
    EXPECT_EQ(probe.bytes, page);
    EXPECT_EQ(probe.start, first.pointer);
    EXPECT_EQ(pages.snapshot().purgeable_bytes, original.purgeable_bytes);
    EXPECT_EQ(pages.snapshot().failed_purges, usize(1));

    probe.fail        = false;
    const auto prefix = pages.purge({ .max_bytes = page, .max_ranges = usize(8) });
    EXPECT_EQ(prefix.bytes, page);
    EXPECT_EQ(probe.start, first.pointer);
    EXPECT_EQ(pages.snapshot().discarded_free_bytes, page);
    const auto suffix = pages.purge({ .max_bytes = page * usize(4), .max_ranges = usize(1) });
    EXPECT_EQ(suffix.bytes, page);
    [[unsafe]] { EXPECT_EQ(probe.start, static_cast<byte*>(first.pointer) + page.to_primitive()); }
    EXPECT_EQ(pages.purge().bytes, page);
    EXPECT_EQ(probe.start, second.pointer);
    EXPECT_EQ(pages.purge().bytes, usize());
    EXPECT_EQ(probe.calls, usize(4));

    const auto reclaimed = pages.snapshot();
    EXPECT_EQ(reclaimed.purged_bytes, page * usize(3));
    EXPECT_EQ(reclaimed.discarded_free_bytes, page * usize(3));
    EXPECT_EQ(reclaimed.usage.mapped_bytes, original.usage.mapped_bytes);
    EXPECT_EQ(reclaimed.usage.free_bytes, original.usage.free_bytes);
    EXPECT_EQ(reclaimed.usage.reserved_bytes, original.usage.reserved_bytes);
    EXPECT_EQ(reclaimed.usage.live_bytes, original.usage.live_bytes);
    const auto recycled = pages.allocate(pair).unwrap();
    EXPECT_EQ(recycled.pointer, first.pointer);
    EXPECT_EQ(pages.snapshot().discarded_free_bytes, page);
    [[unsafe]] { pages.deallocate(recycled.pointer, pair); }
    EXPECT_EQ(pages.snapshot().purgeable_bytes, page * usize(2));
    [[unsafe]] {
        pages.deallocate(barrier.pointer, single);
        pages.deallocate(anchor.pointer, single);
    }
    EXPECT_EQ(pages.snapshot().purgeable_bytes, usize());
    EXPECT_EQ(pages.purge().bytes, usize());
    EXPECT_EQ(pages.trim().mappings, usize(1));
    EXPECT_EQ(pages.snapshot().discarded_free_bytes, usize());
    EXPECT_EQ(pages.snapshot().purged_bytes, page * usize(3));
}

TEST(SharedHeap, PurgeReportsUnsupportedWithoutADiscardSource) {
    auto          source = ::alloc::allocator_ref(::alloc::GLOBAL);
    PageAllocator pages(PageAllocatorOptions {}, source, source);
    EXPECT_FALSE(pages.snapshot().purge_supported);
    EXPECT_FALSE(pages.purge().supported);
    EXPECT_FALSE(pages.maintain(u64()).supported);
    EXPECT_EQ(pages.purge().failed_ranges, usize());
}

TEST(SharedHeap, PurgeOfEmptyInvalidGeometryDoesNotCallTheSource) {
    auto          source = ::alloc::allocator_ref(::alloc::GLOBAL);
    PageAllocator pages(PageAllocatorOptions { .page_size = usize() },
                        source,
                        source,
                        PageAllocatorRelease { .try_discard = +[](void*, void*, usize) noexcept {
                            return false;
                        } });
    auto          report = pages.purge();
    EXPECT_TRUE(report.supported);
    EXPECT_EQ(report.bytes, usize());
    EXPECT_EQ(report.ranges, usize());
    EXPECT_EQ(report.failed_ranges, usize());
}

#if defined(__linux__)
TEST(SharedHeap, LinuxPurgeRemovesBackingAndPreservesAdjacentLivePages) {
    auto       heap      = SharedHeap::try_make().unwrap();
    auto       allocator = heap.allocator();
    const auto page      = heap.page_size();
    const auto single    = layout(page);
    const auto pair      = layout(page * usize(2));
    auto       left      = rstd::as<Allocator>(allocator).allocate(single).unwrap();
    auto       returned  = rstd::as<Allocator>(allocator).allocate(pair).unwrap();
    auto       right     = rstd::as<Allocator>(allocator).allocate(single).unwrap();
    [[unsafe]] {
        auto* data                         = static_cast<unsigned char*>(returned.pointer);
        auto* left_data                    = static_cast<unsigned char*>(left.pointer);
        auto* right_data                   = static_cast<unsigned char*>(right.pointer);
        left_data[page.to_primitive() - 1] = 0xa3;
        right_data[0]                      = 0x7c;
        data[0]                            = 0x12;
        data[page.to_primitive()]          = 0x34;
        unsigned char residency[2] {};
        EXPECT_EQ(::mincore(returned.pointer, pair.size().to_primitive(), residency), 0);
        EXPECT_EQ(residency[0] & 1, 1);
        EXPECT_EQ(residency[1] & 1, 1);

        rstd::as<Allocator>(allocator).deallocate(returned.pointer, pair);
        EXPECT_EQ(heap.maintain().bytes, usize());
        const auto report = heap.purge();
        EXPECT_TRUE(report.supported);
        EXPECT_EQ(report.bytes, pair.size());
        EXPECT_EQ(::mincore(returned.pointer, pair.size().to_primitive(), residency), 0);
        EXPECT_EQ(residency[0] & 1, 0);
        EXPECT_EQ(residency[1] & 1, 0);
        EXPECT_EQ(left_data[page.to_primitive() - 1], 0xa3);
        EXPECT_EQ(right_data[0], 0x7c);

        auto reused = rstd::as<Allocator>(allocator).allocate(pair).unwrap();
        EXPECT_EQ(reused.pointer, returned.pointer);
        EXPECT_EQ(static_cast<unsigned char*>(reused.pointer)[0], 0);
        EXPECT_EQ(static_cast<unsigned char*>(reused.pointer)[page.to_primitive()], 0);
        EXPECT_EQ(heap.snapshot().discarded_free_bytes, usize());
        EXPECT_EQ(heap.statistics().mapping_allocations, usize(1));
        rstd::as<Allocator>(allocator).deallocate(reused.pointer, pair);
        rstd::as<Allocator>(allocator).deallocate(right.pointer, single);
        rstd::as<Allocator>(allocator).deallocate(left.pointer, single);
        EXPECT_EQ(heap.trim().mappings, usize(1));
    }
}

TEST(SharedHeap, ConcurrentPurgePreservesBorrowedSpans) {
    auto       heap      = SharedHeap::try_make().unwrap();
    auto       allocator = heap.allocator();
    const auto input     = layout(heap.page_size());
    auto       anchor    = rstd::as<Allocator>(allocator).allocate(input).unwrap();
    [[unsafe]] {
        auto* sentinel = static_cast<unsigned char*>(anchor.pointer);
        sentinel[0]    = 0x57;
        auto worker =
            rstd::thread::spawn([heap = heap.clone(), input] {
                auto spans = heap.allocator();
                for (unsigned i {}; i < 100; ++i) {
                    auto allocation = rstd::as<Allocator>(spans).allocate_zeroed(input).unwrap();
                    [[unsafe]] {
                        auto*      data   = static_cast<unsigned char*>(allocation.pointer);
                        const auto zeroed = data[0] == 0;
                        data[0]           = 0x43;
                        const auto report =
                            heap.purge({ .max_bytes = input.size(), .max_ranges = usize(1) });
                        const auto preserved = data[0] == 0x43;
                        rstd::as<Allocator>(spans).deallocate(allocation.pointer, input);
                        if (! zeroed || ! preserved || ! report.supported ||
                            report.failed_ranges != usize())
                            return false;
                    }
                }
                return true;
            }).unwrap();
        for (unsigned i {}; i < 100; ++i) {
            auto other = rstd::as<Allocator>(allocator).allocate(input).unwrap();
            [[unsafe]] {
                static_cast<unsigned char*>(other.pointer)[0] = 0x68;
                rstd::as<Allocator>(allocator).deallocate(other.pointer, input);
            }
            (void)heap.purge();
        }
        EXPECT_TRUE(rstd::move(worker).join().unwrap());
        EXPECT_EQ(sentinel[0], 0x57);
        EXPECT_EQ(heap.snapshot().failed_purges, usize());
        rstd::as<Allocator>(allocator).deallocate(anchor.pointer, input);
        (void)heap.trim();
        EXPECT_EQ(heap.statistics().mapped_bytes, usize());
    }
}
#endif
