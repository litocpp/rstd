#include <rstd/test/gtest.hpp>

import rstd.alloc;

using namespace rstd::prelude;
using namespace rstd::literals;
using alloc::collections::Hive;
using alloc::collections::TryReserveError;
using rstd::alloc::Allocator;
using rstd::alloc::Layout;

namespace
{
struct AllocationLog {
    struct Record {
        void*  pointer {};
        Layout layout;
    };

    Record live[32];
    int    allocations {};
    int    releases {};
    int    remaining { 32 };
};

struct HiveAllocator {
    AllocationLog* log;

    explicit HiveAllocator(AllocationLog& log): log(&log) {}
    HiveAllocator(const HiveAllocator&)                    = delete;
    auto operator=(const HiveAllocator&) -> HiveAllocator& = delete;
    HiveAllocator(HiveAllocator&&)                         = default;
    auto operator=(HiveAllocator&&) -> HiveAllocator&      = default;
};

struct alignas(128) PinnedValue {
    int  value;
    int& drops;

    PinnedValue(int value, int& drops) noexcept: value(value), drops(drops) {}
    PinnedValue(const PinnedValue&) = delete;
    PinnedValue(PinnedValue&&)      = delete;
    ~PinnedValue() { ++drops; }
};
} // namespace

template<>
struct rstd::Impl<Allocator, HiveAllocator> : rstd::ImplBase<HiveAllocator> {
    auto allocate(Layout layout) const -> Result<alloc::Allocation, alloc::AllocError> {
        [[unsafe]] {
            auto& log = *this->self().log;
            if (log.remaining == 0) return Err(alloc::AllocError {});
            --log.remaining;
            auto result = rstd::as<Allocator>(::alloc::GLOBAL).allocate(layout);
            if (result.is_ok()) {
                for (auto& record : log.live) {
                    if (record.pointer) continue;
                    record = { result->pointer, layout };
                    ++log.allocations;
                    return result;
                }
                rstd::panic { "Hive test allocation log full" };
            }
            return result;
        }
    }

    void deallocate(void* pointer, Layout layout) const noexcept {
        [[unsafe]] {
            auto& log = *this->self().log;
            for (auto& record : log.live) {
                if (record.pointer != pointer) continue;
                EXPECT_EQ(record.layout.size(), layout.size());
                EXPECT_EQ(record.layout.align(), layout.align());
                record.pointer = nullptr;
                ++log.releases;
                [[unsafe]] { rstd::as<Allocator>(::alloc::GLOBAL).deallocate(pointer, layout); }
                return;
            }
            ADD_FAILURE() << "Hive released storage outside its allocator";
        }
    }
};

TEST(Hive, PreservesPinnedAddressesAndDropsLiveValuesOnce) {
    int drops = 0;
    {
        Hive<PinnedValue> hive;
        auto              key     = hive.emplace(7, drops);
        auto*             address = rstd::addressof(hive.get(key)->get());
        [[unsafe]] {
            EXPECT_EQ(reinterpret_cast<rstd::uintptr_t>(address) % alignof(PinnedValue), 0u);
        }

        for (int index = 0; index < 220; ++index) hive.emplace(index, drops);
        auto other = hive.emplace(23, drops);
        EXPECT_TRUE(hive.erase(other));
        EXPECT_FALSE(hive.erase(other));
        EXPECT_EQ(drops, 1);

        hive.reserve(400_usize);
        const auto reserved = hive.capacity();
        hive.trim_capacity();
        EXPECT_LT(hive.capacity(), reserved);
        EXPECT_EQ(rstd::addressof(hive.get(key)->get()), address);

        auto* original_hive = &hive;
        auto  moved         = rstd::move(hive);
        [[unsafe]] { EXPECT_FALSE(original_hive->contains(key)); }
        EXPECT_EQ(rstd::addressof(moved.get(key)->get()), address);
        EXPECT_EQ(moved.get(key)->get().value, 7);
        moved.clear();
        EXPECT_EQ(drops, 222);
        EXPECT_FALSE(moved.contains(key));
    }
    EXPECT_EQ(drops, 222);
}

TEST(Hive, RejectsStaleAndForeignKeysAfterReuseAndTrim) {
    auto hive    = Hive<int>::make();
    auto key     = hive.insert(1);
    auto another = Hive<int>::make();
    auto foreign = another.insert(1);
    EXPECT_FALSE(hive.contains(foreign));
    EXPECT_FALSE(hive.contains({}));

    auto capacity = hive.capacity();
    EXPECT_TRUE(hive.erase(key));
    auto reused = hive.emplace(2);
    EXPECT_EQ(hive.capacity(), capacity);
    EXPECT_NE(reused, key);
    EXPECT_FALSE(hive.contains(key));
    EXPECT_EQ(hive.get(reused)->get(), 2);

    hive.clear();
    hive.trim_capacity();
    EXPECT_EQ(hive.capacity(), 0_usize);
    auto rebuilt = hive.emplace(3);
    EXPECT_FALSE(hive.contains(key));
    EXPECT_FALSE(hive.contains(reused));
    EXPECT_EQ(hive.get(rebuilt)->get(), 3);
}

TEST(Hive, IterationIsExactAcrossHolesAndCanAdvanceFromEitherEnd) {
    Hive<u8> hive;
    for (int value = 0; value < 201; ++value) {
        auto key = hive.emplace(u8(value));
        if (value % 3 == 0) EXPECT_TRUE(hive.erase(key));
    }

    {
        auto remaining = hive.iter_mut();
        static_assert(! rstd::mtp::init<decltype(remaining), const decltype(remaining)&>);
        auto iter = rstd::move(remaining);
        EXPECT_TRUE(remaining.next().is_none());
        EXPECT_EQ(iter.len(), 134_usize);
        while (auto item = iter.next()) item->get<1>() = item->get<1>().get() + 1_u8;
    }

    bool       seen[202] {};
    const auto size = hive.len();
    auto       iter = hive.iter();
    static_assert(rstd::Impled<decltype(iter), rstd::iter::DoubleEndedIterator>);
    static_assert(rstd::Impled<decltype(iter), rstd::iter::ExactSizeIterator>);
    static_assert(rstd::Impled<decltype(iter), rstd::iter::FusedIterator>);
    for (usize index; index < size; ++index) {
        EXPECT_EQ(iter.len(), size - index);
        auto item = index % 2_usize == 0_usize ? iter.next() : iter.next_back();
        ASSERT_TRUE(item.is_some());
        auto key   = item->get<0>();
        auto value = item->get<1>().get().to_primitive();
        ASSERT_LE(value, 201u);
        [[unsafe]] { EXPECT_FALSE(seen[value]); }
        EXPECT_EQ(hive.get(key)->get(), u8(value));
        [[unsafe]] { seen[value] = true; }
    }
    [[unsafe]] {
        for (int value = 0; value < 201; ++value) EXPECT_EQ(seen[value + 1], value % 3 != 0);
    }
    EXPECT_EQ(iter.len(), 0_usize);
    EXPECT_TRUE(iter.next().is_none());
    EXPECT_TRUE(iter.next_back().is_none());
}

TEST(Hive, AllocatorOwnsDirectoryAndBlocksAcrossMoveAssignment) {
    AllocationLog first;
    AllocationLog second;
    int           drops = 0;
    using PinnedHive    = Hive<PinnedValue, HiveAllocator>;
    {
        auto source   = PinnedHive::with_capacity_in(96_usize, HiveAllocator(first));
        auto key      = source.emplace(11, drops);
        auto target   = PinnedHive::make_in(HiveAllocator(second));
        auto replaced = target.emplace(17, drops);
        EXPECT_GT(first.allocations, 2);
        EXPECT_GT(second.allocations, 1);
        EXPECT_EQ(source.allocator().log, &first);
        target = rstd::move(source);

        EXPECT_EQ(target.allocator().log, &first);
        EXPECT_EQ(second.releases, second.allocations);
        EXPECT_EQ(drops, 1);
        EXPECT_FALSE(target.contains(replaced));
        EXPECT_EQ(target.get(key)->get().value, 11);
        auto releases = first.releases;
        target.trim_capacity();
        EXPECT_GT(first.releases, releases);
        EXPECT_TRUE(target.contains(key));
    }
    EXPECT_EQ(drops, 2);
    EXPECT_EQ(first.releases, first.allocations);
    EXPECT_EQ(second.releases, second.allocations);
}

TEST(Hive, AllocationFailureAndOverflowPreserveKeys) {
    AllocationLog log;
    using TestHive = Hive<int, HiveAllocator>;
    {
        log.remaining = 1;
        auto failed   = TestHive::try_with_capacity_in(1_usize, HiveAllocator(log));
        ASSERT_TRUE(failed.is_err());
        EXPECT_EQ(failed.unwrap_err(), TryReserveError::AllocError);
        EXPECT_EQ(log.releases, log.allocations);

        log.remaining = 32;
        auto hive     = TestHive::with_capacity_in(192_usize, HiveAllocator(log));
        auto key      = hive.emplace(5);
        hive.trim_capacity();
        auto  capacity = hive.capacity();
        auto* address  = rstd::addressof(hive.get(key)->get());
        log.remaining  = 0;

        auto overflow = hive.try_reserve(usize::MAX);
        ASSERT_TRUE(overflow.is_err());
        EXPECT_EQ(overflow.unwrap_err(), TryReserveError::CapacityOverflow);
        auto denied = hive.try_reserve(capacity);
        ASSERT_TRUE(denied.is_err());
        EXPECT_EQ(denied.unwrap_err(), TryReserveError::AllocError);
        EXPECT_EQ(hive.capacity(), capacity);

        log.remaining = 1;
        auto partial  = hive.try_reserve(capacity * 3_usize);
        ASSERT_TRUE(partial.is_err());
        EXPECT_EQ(partial.unwrap_err(), TryReserveError::AllocError);
        EXPECT_GT(hive.capacity(), capacity);
        EXPECT_EQ(hive.len(), 1_usize);
        EXPECT_EQ(rstd::addressof(hive.get(key)->get()), address);

        auto another = hive.try_emplace(21);
        ASSERT_TRUE(another.is_ok());
        auto value = hive.get_mut(another.unwrap());
        ASSERT_TRUE(value.is_some());
        value->get_mut() = 42;
        EXPECT_EQ(value->get(), 42);
    }
    EXPECT_EQ(log.releases, log.allocations);
}

TEST(Hive, SupportsBorrowedPoolAllocator) {
    rstd::alloc::PoolAllocator pool;
    auto                       allocator = ::alloc::allocator_ref(pool);
    auto                       hive      = Hive<int, decltype(allocator)>::make_in(allocator);
    auto                       key       = hive.emplace(9);
    EXPECT_EQ(hive.get(key)->get(), 9);
}

#ifdef __cpp_exceptions
namespace
{
struct ThrowingValue {
    explicit ThrowingValue(bool fail) {
        if (fail) throw 9;
    }
};
} // namespace

TEST(Hive, ConstructorFailureRollsBackAnUnpublishedBlockOrSlot) {
    AllocationLog log;
    using TestHive = Hive<ThrowingValue, HiveAllocator>;
    {
        auto hive = TestHive::make_in(HiveAllocator(log));
        try {
            hive.emplace(true);
            ADD_FAILURE() << "Expected the element constructor to throw";
        } catch (int value) {
            EXPECT_EQ(value, 9);
        }
        EXPECT_TRUE(hive.is_empty());
        EXPECT_EQ(hive.capacity(), 0_usize);
        EXPECT_EQ(log.releases, 1);
        auto key              = hive.emplace(false);
        auto live_allocations = log.allocations;
        try {
            hive.emplace(true);
            ADD_FAILURE() << "Expected the element constructor to throw";
        } catch (int value) {
            EXPECT_EQ(value, 9);
        }
        EXPECT_EQ(hive.len(), 1_usize);
        EXPECT_EQ(log.allocations, live_allocations);
        EXPECT_TRUE(hive.contains(key));
    }
    EXPECT_EQ(log.releases, log.allocations);
}
#endif
