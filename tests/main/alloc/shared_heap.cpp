#include <rstd/test/gtest.hpp>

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
using rstd::alloc::PoolOptions;
using rstd::alloc::ThreadCacheOptions;

namespace
{
struct TestAllocator {
    bool  fail {};
    mutable usize allocations {};
    mutable usize releases {};
};

auto layout(usize bytes, usize align = usize(16)) -> Layout {
    return Layout::from_size_align(bytes, align).unwrap();
}
} // namespace

template<>
struct rstd::Impl<Allocator, TestAllocator> : rstd::DefaultInImpl<Allocator, TestAllocator> {
    auto allocate(Layout value) const -> Result<Allocation, AllocError> {
        if (this->self().fail) return Err(AllocError {});
        auto result = rstd::as<Allocator>(::alloc::GLOBAL).allocate(value);
        if (result.is_ok()) ++this->self().allocations;
        return result;
    }

    void deallocate(void* ptr, Layout value) const noexcept {
        ++this->self().releases;
        rstd::as<Allocator>(::alloc::GLOBAL).deallocate(ptr, value);
    }
};

TEST(SharedHeap, ReusesReturnedSpansAcrossPoolsAndReleasesIdleMappings) {
    auto heap = SharedHeap::try_make().unwrap();
    PoolOptions small_options { .retained_bytes = usize(),
                                .target_blocks_per_slab = usize(8),
                                .min_slab_bytes = heap.page_size(),
                                .slab_granularity = heap.page_size() };
    auto large_options = small_options;
    large_options.min_slab_bytes = heap.page_size() * usize(2);
    auto small = heap.try_make_pool(small_options).unwrap();
    auto large = heap.try_make_pool(large_options).unwrap();

    auto input = layout(usize(32));
    auto other = layout(usize(321));
    auto first = small.allocate(input).unwrap();
    auto spans = heap.allocator();
    auto anchor = rstd::as<Allocator>(spans).allocate(layout(heap.page_size())).unwrap();
    EXPECT_EQ(heap.statistics().mappings, usize(1));
    small.deallocate(first.pointer, input);
    EXPECT_EQ(small.statistics().reserved_bytes, usize());
    auto second = large.allocate(other).unwrap();
    EXPECT_EQ(heap.statistics().mapping_allocations, usize(1));
    EXPECT_EQ(large.statistics().live_bytes, other.size());
    EXPECT_EQ(heap.trim().mappings, usize());
    large.deallocate(second.pointer, other);
    rstd::as<Allocator>(spans).deallocate(anchor.pointer, layout(heap.page_size()));
    EXPECT_EQ(heap.statistics().reserved_bytes, usize());
    auto released = heap.trim();
    EXPECT_EQ(released.mappings, usize(1));
    EXPECT_EQ(released.failed_mappings, usize());
    EXPECT_EQ(heap.statistics().mapped_bytes, usize());
}

TEST(SharedHeap, PreservesLayoutForZeroResizeAndOveralignedAllocations) {
    auto heap = SharedHeap::try_make().unwrap();
    auto spans = heap.allocator();
    auto zero = layout(usize(), heap.page_size());
    auto empty_allocation = rstd::as<Allocator>(spans).allocate(zero).unwrap();
    EXPECT_EQ(empty_allocation.pointer, zero.dangling());
    EXPECT_EQ(heap.statistics().mappings, usize());
    auto input = layout(usize(67), heap.page_size() * usize(8));
    auto original = rstd::as<Allocator>(spans).allocate_zeroed(input).unwrap();
    auto* bytes = static_cast<unsigned char*>(original.pointer);
    EXPECT_EQ(reinterpret_cast<rstd::size_t>(bytes) % input.align().to_primitive(), 0u);
    EXPECT_EQ(bytes[0], 0u);
    EXPECT_EQ(bytes[66], 0u);
    bytes[0] = 42;
    auto target = layout(usize(96), input.align());
    auto grown = rstd::as<Allocator>(spans).grow_zeroed(original.pointer, input, target).unwrap();
    EXPECT_EQ(grown.pointer, original.pointer);
    bytes = static_cast<unsigned char*>(grown.pointer);
    EXPECT_EQ(bytes[0], 42u);
    EXPECT_EQ(bytes[67], 0u);
    EXPECT_EQ(bytes[95], 0u);
    auto shrunk = rstd::as<Allocator>(spans).shrink(grown.pointer, target, zero).unwrap();
    EXPECT_EQ(shrunk.pointer, zero.dangling());
    EXPECT_EQ(heap.statistics().mapped_bytes, usize());
}

TEST(SharedHeap, FailedMappingAndResizePreserveIndicesAndOriginalAllocation) {
    TestAllocator upstream {};
    TestAllocator metadata {};
    PageAllocator pages(PageAllocatorOptions {}, ::alloc::allocator_ref(upstream),
                        ::alloc::allocator_ref(metadata));
    auto source = layout(usize(100));
    auto target = layout(usize(512 * 1024));
    EXPECT_EQ(pages.statistics().mapped_bytes, usize());
    metadata.fail = true;
    EXPECT_TRUE(pages.allocate(source).is_err());
    EXPECT_EQ(upstream.allocations, upstream.releases);
    metadata.fail = false;
    upstream.fail = true;
    EXPECT_TRUE(pages.allocate(source).is_err());
    EXPECT_EQ(pages.statistics().mapped_bytes, usize());
    upstream.fail = false;
    auto first = pages.allocate(source).unwrap();
    static_cast<unsigned char*>(first.pointer)[0] = 19;
    auto before = pages.statistics();
    upstream.fail = true;
    auto grown = rstd::as<Allocator>(pages).grow(first.pointer, source, target);
    EXPECT_TRUE(grown.is_err());
    EXPECT_EQ(static_cast<unsigned char*>(first.pointer)[0], 19u);
    EXPECT_EQ(pages.statistics().live_bytes, before.live_bytes);
    EXPECT_EQ(pages.statistics().mapped_bytes, before.mapped_bytes);
    pages.deallocate(first.pointer, source);
    EXPECT_EQ(pages.trim().mappings, usize(1));
    EXPECT_EQ(upstream.allocations, upstream.releases);
}

TEST(SharedHeap, FailedUnmapRetainsMappingUntilRetry) {
    TestAllocator upstream {};
    bool fail = true;
    PageAllocatorRelease release {
        .context = &fail,
        .try_release = +[](void* context, void* pointer, Layout value) noexcept {
            if (*static_cast<bool*>(context)) return false;
            rstd::as<Allocator>(::alloc::GLOBAL).deallocate(pointer, value);
            return true;
        }
    };
    PageAllocator pages(PageAllocatorOptions {}, ::alloc::allocator_ref(upstream),
                        ::alloc::allocator_ref(::alloc::GLOBAL), release);
    auto input = layout(usize(65));
    auto object = pages.allocate(input).unwrap();
    pages.deallocate(object.pointer, input);
    auto before = pages.statistics();
    auto failed = pages.trim();
    EXPECT_EQ(failed.failed_mappings, usize(1));
    EXPECT_EQ(failed.mappings, usize());
    EXPECT_EQ(pages.statistics().mapped_bytes, before.mapped_bytes);
    fail = false;
    EXPECT_EQ(pages.trim().mappings, usize(1));
    EXPECT_EQ(pages.statistics().mapped_bytes, usize());
}

TEST(SharedHeap, CacheIsOptionalAndDrainsOnThreadExit) {
    for (auto capacity : {usize(), usize(16 * 1024)}) {
        auto heap = SharedHeap::try_make().unwrap();
        auto pool = heap.try_make_pool(PoolOptions { .retained_bytes = usize(),
                                                     .target_blocks_per_slab = usize(16),
                                                     .min_slab_bytes = heap.page_size(),
                                                     .slab_granularity = heap.page_size() },
                                       ThreadCacheOptions { .capacity_bytes = capacity }).unwrap();
        auto input = layout(usize(64));
        auto from_main = pool.allocate(input).unwrap();
        pool.flush_thread_cache();
        auto worker = rstd::thread::spawn([pool = pool.clone(), input, from_main]() mutable {
            auto first = pool.allocate(input).unwrap();
            pool.deallocate(from_main.pointer, input);
            pool.deallocate(first.pointer, input);
            auto reused = pool.allocate(input).unwrap();
            pool.deallocate(reused.pointer, input);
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
    auto heap = SharedHeap::try_make().unwrap();
    PoolOptions options { .slab_bytes = usize(1024), .retained_bytes = usize(),
                          .size_classes = rstd::alloc::PoolSizeClasses::Fine,
                          .slab_selection = rstd::alloc::PoolSlabSelection::PreferFuller };
    auto pool = heap.try_make_pool(options).unwrap();
    auto input = layout(usize(96));
    Vec<Allocation> dense, sparse;
    dense.push(pool.allocate(input).unwrap());
    auto first = pool.snapshot();
    usize slots;
    for (const auto& size_class : first.classes) slots += size_class.slots_per_slab;
    ASSERT_GT(slots, usize(2));
    for (usize i(1); i < slots; ++i) dense.push(pool.allocate(input).unwrap());
    for (usize i; i < slots; ++i) sparse.push(pool.allocate(input).unwrap());

    pool.deallocate(dense[usize()].pointer, input);
    for (usize i; i < slots - usize(1); ++i) pool.deallocate(sparse[i].pointer, input);
    auto chosen = pool.allocate(input).unwrap();
    EXPECT_EQ(chosen.pointer, dense[usize()].pointer);
    pool.deallocate(sparse[slots - usize(1)].pointer, input);

    const auto packed = pool.snapshot();
    EXPECT_EQ(packed.usage.slabs, usize(1));
    for (const auto& size_class : packed.classes) {
        if (size_class.slabs.slabs == usize()) continue;
        const auto& usage = size_class.slabs;
        EXPECT_EQ(size_class.capacity_bytes, input.size());
        EXPECT_EQ(usage.occupancy[5], usize(1));
        EXPECT_EQ(usage.occupied_slots, slots);
        EXPECT_EQ(usage.reusable_slot_bytes, usize());
        EXPECT_EQ(usage.slab_header_bytes + usage.padding_bytes, packed.usage.free_bytes());
    }
    pool.deallocate(chosen.pointer, input);
    for (usize i(1); i < slots; ++i) pool.deallocate(dense[i].pointer, input);
    EXPECT_EQ(pool.snapshot().usage.slabs, usize());
}

TEST(SharedHeap, SnapshotsAccountForCachedSlotsAndDedicatedBlocks) {
    auto heap = SharedHeap::try_make().unwrap();
    auto pool = heap.try_make_pool({}, ThreadCacheOptions { .capacity_bytes = usize(8192) }).unwrap();
    auto pooled = layout(usize(96));
    auto dedicated = layout(usize(31), usize(64));
    auto first = pool.allocate(pooled).unwrap();
    auto second = pool.allocate(dedicated).unwrap();
    pool.deallocate(first.pointer, pooled);
    const auto snapshot = pool.snapshot();
    EXPECT_GT(snapshot.usage.cached_block_bytes, usize());
    EXPECT_EQ(snapshot.dedicated.slabs, usize(1));
    EXPECT_EQ(snapshot.dedicated.occupancy[5], usize(1));
    usize available = snapshot.dedicated.slab_header_bytes + snapshot.dedicated.padding_bytes;
    for (const auto& size_class : snapshot.classes) {
        const auto& usage = size_class.slabs;
        EXPECT_EQ(usage.occupied_slots * size_class.stride_bytes,
                  size_class.slabs.slabs == usize() ? usize() : snapshot.usage.cached_block_bytes);
        available += usage.reusable_slot_bytes + usage.slab_header_bytes + usage.padding_bytes;
    }
    EXPECT_EQ(snapshot.usage.free_bytes(), available + snapshot.usage.cached_block_bytes);
    pool.deallocate(second.pointer, dedicated);
    pool.trim();
    EXPECT_EQ(pool.snapshot().usage.slabs, usize());
}

TEST(SharedHeap, SnapshotsDistinguishMappingReasonsAndReturnedSpans) {
    using rstd::alloc::PageMappingKind;
    auto heap = SharedHeap::try_make().unwrap();
    auto allocator = heap.allocator();
    const auto page = heap.page_size();
    const auto mapping_bytes = heap.snapshot().mapping_bytes;
    auto ordinary = layout(page);
    auto large = layout(mapping_bytes / usize(2));
    auto aligned = layout(page, page * usize(4));
    auto first = rstd::as<Allocator>(allocator).allocate(ordinary).unwrap();
    auto second = rstd::as<Allocator>(allocator).allocate(large).unwrap();
    auto third = rstd::as<Allocator>(allocator).allocate(aligned).unwrap();
    auto snapshot = heap.snapshot();
    EXPECT_EQ(snapshot.usage.mappings, usize(3));
    EXPECT_EQ(snapshot.groups[unsigned(PageMappingKind::Ordinary)].mapped_bytes, mapping_bytes);
    EXPECT_EQ(snapshot.groups[unsigned(PageMappingKind::SizeDedicated)].allocations, usize(1));
    EXPECT_EQ(snapshot.groups[unsigned(PageMappingKind::AlignmentDedicated)].allocations, usize(1));
    EXPECT_EQ(snapshot.empty_free_bytes, usize());
    EXPECT_EQ(snapshot.partial_free_bytes, mapping_bytes - page);
    EXPECT_EQ(snapshot.largest_partial_free_span_bytes, snapshot.partial_free_bytes);
    EXPECT_EQ(snapshot.partial_mappings_with_free, usize(1));

    rstd::as<Allocator>(allocator).deallocate(first.pointer, ordinary);
    rstd::as<Allocator>(allocator).deallocate(second.pointer, large);
    rstd::as<Allocator>(allocator).deallocate(third.pointer, aligned);
    snapshot = heap.snapshot();
    EXPECT_EQ(snapshot.usage.mappings, usize(1));
    EXPECT_EQ(snapshot.usage.mapping_allocations, usize(3));
    EXPECT_EQ(snapshot.empty_free_bytes, mapping_bytes);
    EXPECT_EQ(snapshot.largest_free_span_bytes, mapping_bytes);
    EXPECT_EQ(snapshot.partial_free_bytes, usize());
}
