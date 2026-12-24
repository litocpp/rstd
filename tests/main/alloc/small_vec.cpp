#include <rstd/test/gtest.hpp>

import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::vec::SmallVec;

namespace
{
struct AllocationCounts {
    int  attempts {};
    int  allocated {};
    int  released {};
    bool fail {};
};

struct SmallVecAllocator {
    AllocationCounts* counts;

    explicit SmallVecAllocator(AllocationCounts& counts): counts(&counts) {}
    SmallVecAllocator(const SmallVecAllocator&)            = delete;
    SmallVecAllocator& operator=(const SmallVecAllocator&) = delete;
    SmallVecAllocator(SmallVecAllocator&&)                 = default;
    SmallVecAllocator& operator=(SmallVecAllocator&&)      = default;
};
} // namespace

template<>
struct rstd::Impl<rstd::alloc::Allocator, SmallVecAllocator> : rstd::ImplBase<SmallVecAllocator> {
    auto allocate(alloc::Layout layout) const -> Result<alloc::Allocation, alloc::AllocError> {
        [[unsafe]] {
            auto& counts = *this->self().counts;
            ++counts.attempts;
            if (counts.fail) return Err(alloc::AllocError {});
            auto result = rstd::as<rstd::alloc::Allocator>(::alloc::GLOBAL).allocate(layout);
            if (result.is_ok()) ++counts.allocated;
            return result;
        }
    }

    void deallocate(void* pointer, alloc::Layout layout) const noexcept {
        [[unsafe]] {
            ++this->self().counts->released;
            rstd::as<rstd::alloc::Allocator>(::alloc::GLOBAL).deallocate(pointer, layout);
        }
    }
};

namespace
{
template<typename T>
using TestVec = SmallVec<T, 2, SmallVecAllocator>;

struct ThrowingMove {
    ThrowingMove(ThrowingMove&&) noexcept(false) {}
    auto operator=(ThrowingMove&&) noexcept(false) -> ThrowingMove& { return *this; }
};

using ScopedText = rstd::string::SmallString<16, rstd::alloc::ArcAllocator>;
static_assert(noexcept(ScopedText::make_in(rstd::alloc::ArcAllocator {})));
static_assert(rstd::mtp::noex_move_v<ScopedText>);
static_assert(rstd::mtp::noex_assign_move_v<ScopedText>);
static_assert(! rstd::mtp::noex_move_v<TestVec<ThrowingMove>>);
static_assert(! rstd::mtp::noex_assign_move_v<TestVec<ThrowingMove>>);
static_assert(! rstd::mtp::noex_move_v<SmallVec<u8, 2, ThrowingMove>>);
static_assert(! rstd::mtp::noex_assign_move_v<SmallVec<u8, 2, ThrowingMove>>);

struct MoveOnlyValue {
    int        value;
    const int* address;
    int*       live;
    int*       drops;

    MoveOnlyValue(int value, int& live, int& drops)
        : value(value), address(&this->value), live(&live), drops(&drops) {
        ++live;
    }
    MoveOnlyValue(const MoveOnlyValue&)            = delete;
    MoveOnlyValue& operator=(const MoveOnlyValue&) = delete;
    MoveOnlyValue& operator=(MoveOnlyValue&&)      = delete;
    MoveOnlyValue(MoveOnlyValue&& other) noexcept
        : value(other.value), address(&value), live(other.live), drops(other.drops) {
        [[unsafe]] { ++*live; }
        other.drops = nullptr;
    }
    ~MoveOnlyValue() {
        [[unsafe]] {
            --*live;
            if (drops) ++*drops;
        }
    }
};

struct CloneValue : rstd::clone::Clone::Members<CloneValue> {
    int  value;
    int* clones;

    CloneValue(int value, int& clones): value(value), clones(&clones) {}
    CloneValue(const CloneValue&)            = delete;
    CloneValue& operator=(const CloneValue&) = delete;
    CloneValue(CloneValue&&)                 = default;
    CloneValue& operator=(CloneValue&&)      = default;

    auto clone() const -> CloneValue {
        [[unsafe]] {
            ++*clones;
            return CloneValue { value, *clones };
        }
    }
};

template<typename T>
concept FromSlice = requires(rstd::slice<T> values) { SmallVec<T, 2>::from_slice(values); };
static_assert(FromSlice<CloneValue>);
static_assert(! FromSlice<MoveOnlyValue>);
static_assert(rstd::mtp::same_as<decltype(rstd::mtp::declval<TestVec<int>&>().as_mut_slice()),
                                 mut_ptr<int[]>>);
} // namespace

TEST(SmallVec, InlineSpillAndGrowUseTheSelectedAllocator) {
    AllocationCounts counts;
    {
        auto values = TestVec<int>::make_in(SmallVecAllocator { counts });
        EXPECT_TRUE(values.is_empty());
        EXPECT_EQ(values.capacity(), 2_usize);
        values.reserve(2_usize);
        values.push(3);
        values.push(5);
        EXPECT_FALSE(values.spilled());
        EXPECT_EQ(counts.attempts, 0);

        values.push(8);
        EXPECT_TRUE(values.spilled());
        EXPECT_EQ(counts.allocated, 1);
        const auto additional = values.capacity();
        values.reserve(additional);
        EXPECT_GE(values.capacity(), 3_usize + additional);
        EXPECT_EQ(counts.allocated, 2);
        EXPECT_EQ(counts.released, 1);

        [[unsafe]] { values.as_mut_slice()[1_usize] = 13; }
        const auto& readonly = values;
        const int   expected[] { 3, 13, 8 };
        usize       i {};
        for (auto item : readonly) {
            ASSERT_LT(i, 3_usize);
            [[unsafe]] { EXPECT_EQ(item, expected[i.to_primitive()]); }
            ++i;
        }
        EXPECT_EQ(i, 3_usize);
    }
    EXPECT_EQ(counts.released, 2);
}

TEST(SmallVec, FailedCapacityAndReserveLeaveStorageUnchanged) {
    using Error = ::alloc::collections::TryReserveError;
    AllocationCounts counts;
    {
        counts.fail = true;
        auto values =
            TestVec<int>::try_with_capacity_in(2_usize, SmallVecAllocator { counts }).unwrap();
        EXPECT_EQ(counts.attempts, 0);
        auto failed = TestVec<int>::try_with_capacity_in(3_usize, SmallVecAllocator { counts });
        ASSERT_TRUE(failed.is_err());
        EXPECT_EQ(failed.unwrap_err(), Error::AllocError);

        values.push(3);
        values.push(5);
        for (auto attempt = 0; attempt < 2; ++attempt) {
            const bool spilled = attempt != 0;
            ASSERT_EQ(values.spilled(), spilled);
            const auto capacity = values.capacity();
            const auto pointer  = values.as_slice().as_raw_ptr();
            const auto attempts = counts.attempts;
            const auto released = counts.released;

            auto overflow = values.try_reserve(usize::MAX);
            ASSERT_TRUE(overflow.is_err());
            EXPECT_EQ(overflow.unwrap_err(), Error::CapacityOverflow);
            EXPECT_EQ(counts.attempts, attempts);
            counts.fail  = true;
            auto blocked = values.try_reserve(capacity);
            ASSERT_TRUE(blocked.is_err());
            EXPECT_EQ(blocked.unwrap_err(), Error::AllocError);
            EXPECT_EQ(counts.attempts, attempts + 1);
            EXPECT_EQ(counts.released, released);
            EXPECT_EQ(values.capacity(), capacity);
            EXPECT_EQ(values.as_slice().as_raw_ptr(), pointer);
            EXPECT_EQ(values.len(), 2_usize);
            EXPECT_EQ(values[0_usize], 3);
            EXPECT_EQ(values[1_usize], 5);
            EXPECT_EQ(values.spilled(), spilled);

            counts.fail = false;
            EXPECT_TRUE(values.try_reserve(capacity).is_ok());
        }
    }
    EXPECT_EQ(counts.allocated, counts.released);
}

TEST(SmallVec, HeapMoveAssignmentTransfersStorageAndAllocator) {
    AllocationCounts first;
    AllocationCounts second;
    {
        auto source = TestVec<int>::with_capacity_in(3_usize, SmallVecAllocator { first });
        source.push(7);
        source.push(9);
        auto target = TestVec<int>::with_capacity_in(3_usize, SmallVecAllocator { second });
        target.push(13);
        const auto pointer  = source.as_slice().as_raw_ptr();
        const auto capacity = source.capacity();

        auto moved = rstd::move(source);
        EXPECT_EQ(moved.as_slice().as_raw_ptr(), pointer);
        target = rstd::move(moved);
        EXPECT_EQ(first.attempts, 1);
        EXPECT_EQ(first.released, 0);
        EXPECT_EQ(second.attempts, 1);
        EXPECT_EQ(second.released, 1);
        EXPECT_EQ(target.allocator().counts, &first);
        EXPECT_EQ(target.as_slice().as_raw_ptr(), pointer);
        EXPECT_EQ(target.capacity(), capacity);
        ASSERT_EQ(target.len(), 2_usize);
        EXPECT_EQ(target[0_usize], 7);
        EXPECT_EQ(target[1_usize], 9);
    }
    EXPECT_EQ(first.released, 1);
    EXPECT_EQ(second.released, 1);
}

TEST(SmallVec, MoveOnlyElementsKeepTheirLifetimeAcrossInlineMoveAndSpill) {
    AllocationCounts counts;
    int              live  = 0;
    int              drops = 0;
    {
        auto source = TestVec<MoveOnlyValue>::make_in(SmallVecAllocator { counts });
        source.push(MoveOnlyValue { 3, live, drops });
        auto values = rstd::move(source);
        EXPECT_FALSE(values.spilled());
        EXPECT_EQ(counts.attempts, 0);
        ASSERT_EQ(values.len(), 1_usize);
        EXPECT_EQ(values[0_usize].address, &values[0_usize].value);
        EXPECT_EQ(live, 1);
        EXPECT_EQ(drops, 0);

        values.push(MoveOnlyValue { 5, live, drops });
        values.push(MoveOnlyValue { 8, live, drops });
        EXPECT_TRUE(values.spilled());
        EXPECT_EQ(live, 3);
        EXPECT_EQ(drops, 0);
        const auto capacity = values.capacity();
        values.reserve(capacity);
        EXPECT_EQ(live, 3);
        EXPECT_EQ(drops, 0);
        const int expected[] { 3, 5, 8 };
        ASSERT_EQ(values.len(), 3_usize);
        for (usize i {}; i < values.len(); ++i) {
            const auto& value = values[i];
            [[unsafe]] { EXPECT_EQ(value.value, expected[i.to_primitive()]); }
            EXPECT_EQ(value.address, &value.value);
        }

        const auto retained = values.capacity();
        values.truncate(1_usize);
        ASSERT_EQ(values.len(), 1_usize);
        EXPECT_EQ(values[0_usize].value, 3);
        EXPECT_EQ(values[0_usize].address, &values[0_usize].value);
        EXPECT_EQ(live, 1);
        EXPECT_EQ(drops, 2);
        EXPECT_EQ(values.capacity(), retained);
        values.clear();
        EXPECT_TRUE(values.is_empty());
        EXPECT_EQ(values.capacity(), retained);
        EXPECT_EQ(live, 0);
        EXPECT_EQ(drops, 3);
        values.push(MoveOnlyValue { 13, live, drops });
        EXPECT_EQ(live, 1);
    }
    EXPECT_EQ(live, 0);
    EXPECT_EQ(drops, 4);
    EXPECT_EQ(counts.allocated, counts.released);
}

TEST(SmallVec, PopMovesInlineAndSpilledElementsOnce) {
    AllocationCounts counts;
    int              live {}, drops {};
    {
        auto values = TestVec<MoveOnlyValue>::make_in(SmallVecAllocator(counts));
        EXPECT_TRUE(values.pop().is_none());
        values.push(MoveOnlyValue { 1, live, drops });
        {
            auto first = values.pop().unwrap();
            EXPECT_EQ(first.value, 1);
            EXPECT_EQ(first.address, &first.value);
            EXPECT_EQ(live, 1);
        }
        EXPECT_EQ(drops, 1);
        EXPECT_EQ(counts.attempts, 0);

        for (int i = 2; i <= 4; ++i) values.push(MoveOnlyValue { i, live, drops });
        const auto capacity = values.capacity();
        ASSERT_TRUE(values.spilled());
        for (int i = 4; i >= 2; --i) {
            auto last = values.pop().unwrap();
            EXPECT_EQ(last.value, i);
            EXPECT_EQ(last.address, &last.value);
            EXPECT_EQ(live, i - 1);
        }
        EXPECT_TRUE(values.pop().is_none());
        EXPECT_EQ(values.capacity(), capacity);
        EXPECT_EQ(live, 0);
        EXPECT_EQ(drops, 4);
        values.push(MoveOnlyValue { 5, live, drops });
        EXPECT_EQ(counts.allocated, 1);
    }
    EXPECT_EQ(live, 0);
    EXPECT_EQ(drops, 5);
    EXPECT_EQ(counts.allocated, counts.released);
}

TEST(SmallVec, PopReturnsByteValues) {
    SmallVec<u8, 1> values;
    values.push(u8(3));
    values.push(u8(5));
    EXPECT_EQ(values.pop().unwrap(), u8(5));
    EXPECT_EQ(values.pop().unwrap(), u8(3));
    EXPECT_TRUE(values.pop().is_none());
}

TEST(SmallVec, FromSliceClonesInlineAndHeapValues) {
    AllocationCounts counts;
    int              clones = 0;
    CloneValue       source[] { { 3, clones }, { 5, clones }, { 8, clones } };
    [[unsafe]] {
        auto prefix = rstd::slice<CloneValue>::from_raw_parts(source, 2_usize);
        auto values = SmallVec<CloneValue, 2>::from_slice(prefix);
        EXPECT_FALSE(values.spilled());
        EXPECT_EQ(clones, 2);
        ASSERT_EQ(values.len(), 2_usize);
        EXPECT_EQ(values[1_usize].value, 5);

        {
            [[unsafe]] {
                auto all    = rstd::slice<CloneValue>::from_raw_parts(source, 3_usize);
                auto copied = TestVec<CloneValue>::from_slice_in(all, SmallVecAllocator { counts });
                EXPECT_TRUE(copied.spilled());
                EXPECT_EQ(counts.allocated, 1);
                EXPECT_EQ(clones, 5);
                source[1].value = 13;
                ASSERT_EQ(copied.len(), 3_usize);
                EXPECT_EQ(copied.as_slice()[1_usize].value, 5);
                EXPECT_EQ(copied[2_usize].value, 8);
                EXPECT_EQ(values[1_usize].value, 5);
            }
        }
        EXPECT_EQ(counts.released, 1);
    }
}
