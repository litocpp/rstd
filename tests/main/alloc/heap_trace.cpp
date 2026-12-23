#include <rstd/test/gtest.hpp>
import rstd;

namespace
{
using namespace rstd::prelude;
using namespace rstd::alloc;

struct LiveBlock {
    unsigned char* data {};
    Layout         layout;
    unsigned       pool {};
    unsigned char  tag {};
};

TEST(SharedHeap, MixedPoolTracePreservesPayloadsAndAccounting) {
    usize expected_live;
    for (unsigned policy = 0; policy < 4; ++policy) {
        const bool adaptive = (policy & 1) != 0;
        const bool lfr      = (policy & 2) != 0;
        auto       heap =
            SharedHeap::try_make({ .mapping_selection = lfr ? PageMappingSelection::LongestFreeRange
                                                            : PageMappingSelection::FirstFit })
                .unwrap();
        PoolOptions options { .slab_bytes              = usize(96 * 1024),
                              .retained_bytes          = usize(),
                              .size_classes            = PoolSizeClasses::Fine,
                              .target_blocks_per_slab  = usize(16),
                              .min_slab_bytes          = heap.page_size(),
                              .slab_granularity        = heap.page_size(),
                              .initial_blocks_per_slab = usize(adaptive ? 2 : 0) };
        auto        make_pool = [&] {
            return heap.try_make_pool(options).unwrap();
        };
        SharedPoolAllocator pools[] { make_pool(), make_pool(), make_pool(), make_pool() };

        LiveBlock live[1024] {};
        auto      release = [&](LiveBlock& block) {
            if (! block.data) return;
            [[unsafe]] {
                EXPECT_EQ(block.data[0], block.tag);
                EXPECT_EQ(block.data[block.layout.size().to_primitive() - 1], block.tag);
                pools[block.pool].deallocate(block.data, block.layout);
            }
            block.data = nullptr;
        };
        constexpr unsigned sizes[] { 96,   128,  256,  512,  768,  1024, 1536, 1792,
                                     2304, 2816, 3584, 4096, 5120, 7168, 8192, 13312 };
        rstd::uint32_t     random = 0x78ca57;
        for (unsigned wave = 0; wave < 8; ++wave) {
            for (auto& block : live) {
                if (block.data) continue;
                random ^= random << 13;
                random ^= random >> 17;
                random ^= random << 5;
                block.pool          = random & 3;
                const unsigned size = (random & 4) ? 1792 : sizes[(random >> 3) % 16];
                block.layout        = Layout::from_size_align(usize(size), usize(16)).unwrap();
                block.tag           = static_cast<unsigned char>(random >> 8);
                [[unsafe]] {
                    block.data = static_cast<unsigned char*>(
                        pools[block.pool].allocate(block.layout).unwrap().pointer);
                    block.data[0] = block.data[size - 1] = block.tag;
                }
            }
            [[unsafe]] {
                for (unsigned i = 0; i < 1024; ++i)
                    if ((i + wave) % 4 != 0) release(live[i]);
            }
        }

        usize requested, reserved, pool_free;
        for (const auto& pool : pools) {
            const auto stats = pool.statistics();
            requested += stats.live_bytes;
            reserved += stats.reserved_bytes;
            pool_free += stats.free_bytes();
        }
        if (policy == 0) expected_live = requested;
        EXPECT_EQ(requested, expected_live);
        const auto snapshot = heap.snapshot();
        EXPECT_EQ(snapshot.usage.live_bytes, reserved);
        EXPECT_EQ(snapshot.usage.mapped_bytes, reserved + snapshot.usage.free_bytes);
        EXPECT_EQ(snapshot.usage.free_bytes,
                  snapshot.partial_free_bytes + snapshot.empty_free_bytes);
        rstd::io::println(
            "adaptive={} lfr={} live={} pool_free={} heap_free={} mapped={} peak={} maps={}",
            adaptive,
            lfr,
            requested,
            pool_free,
            snapshot.usage.free_bytes,
            snapshot.usage.mapped_bytes,
            snapshot.usage.peak_mapped_bytes,
            snapshot.usage.mapping_allocations);
        for (auto& block : live) release(block);
        heap.trim();
        EXPECT_EQ(heap.statistics().mapped_bytes, usize());
    }
}
} // namespace
