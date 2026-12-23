#include <rstd/test/gtest.hpp>
import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;

struct QueueOwned {
    i32  key;
    int* alive;
    QueueOwned(i32 value, int& count): key(value), alive(&count) {
        [[unsafe]] { ++*alive; }
    }
    QueueOwned(QueueOwned&& other): key(other.key), alive(rstd::exchange(other.alive, nullptr)) {}
    QueueOwned(const QueueOwned&)               = delete;
    auto operator=(QueueOwned&&) -> QueueOwned& = delete;
    ~QueueOwned() {
        [[unsafe]] {
            if (alive) --*alive;
        }
    }
};

TEST(VecDeque, AlternatingAndMoveOnly) {
    int alive = 0;
    {
        ::alloc::collections::VecDeque<QueueOwned> queue;
        for (int i = 0; i < 20; ++i) queue.push_back(QueueOwned(i32(i), alive));
        for (int i = 0; i < 10; ++i) EXPECT_EQ(queue.pop_front()->key, i32(i));
        for (int i = 20; i < 30; ++i) queue.push_back(QueueOwned(i32(i), alive));
        for (int i = 10; i < 30; ++i) EXPECT_EQ(queue.pop_front()->key, i32(i));
        EXPECT_TRUE(queue.is_empty());
    }
    EXPECT_EQ(alive, 0);
}

TEST(VecDeque, EarlyDropReleasesBothStacks) {
    int alive = 0;
    {
        ::alloc::collections::VecDeque<QueueOwned> queue;
        for (int i = 0; i < 4; ++i) queue.push_back(QueueOwned(i32(i), alive));
        EXPECT_EQ(queue.pop_front()->key, 0_i32);
        queue.push_back(QueueOwned(4_i32, alive));
        EXPECT_EQ(alive, 4);
    }
    EXPECT_EQ(alive, 0);
}

TEST(VecDeque, RangeTraversesBothStacksFromEitherEnd) {
    ::alloc::collections::VecDeque<i32> queue;
    for (int i = 0; i < 4; ++i) queue.push_back(i32(i));
    ASSERT_EQ(queue.pop_front(), Some(0_i32));
    for (int i = 4; i < 7; ++i) queue.push_back(i32(i));
    const auto& readonly = queue;

    auto middle = readonly.range(range(1_usize, 5_usize));
    static_assert(rstd::Impled<decltype(middle), rstd::iter::ExactSizeIterator>);
    static_assert(rstd::Impled<decltype(middle), rstd::iter::DoubleEndedIterator>);
    EXPECT_EQ(middle.len(), 4_usize);
    EXPECT_EQ(**middle.next(), 2_i32);
    EXPECT_EQ(**middle.next_back(), 5_i32);
    EXPECT_EQ(middle.len(), 2_usize);
    EXPECT_EQ(**middle.next_back(), 4_i32);
    EXPECT_EQ(**middle.next(), 3_i32);
    EXPECT_TRUE(middle.next_back().is_none());
    EXPECT_TRUE(middle.next().is_none());

    auto front = readonly.range(RangeToInclusive { 1_usize });
    EXPECT_EQ(**front.next_back(), 2_i32);
    EXPECT_EQ(**front.next(), 1_i32);
    auto back = readonly.range(RangeFrom { 4_usize });
    EXPECT_EQ(**back.next(), 5_i32);
    EXPECT_EQ(**back.next(), 6_i32);
    EXPECT_EQ(readonly.range(RangeFull {}).len(), 6_usize);
    EXPECT_EQ(readonly.range(RangeInclusive { 6_usize, 5_usize }).len(), 0_usize);
}

TEST(VecDeque, RangeMutWritesThroughBothStacks) {
    ::alloc::collections::VecDeque<u8> queue;
    queue.push_back(u8(0));
    queue.push_back(u8(1));
    queue.push_back(u8(2));
    ASSERT_EQ(queue.pop_front(), Some(u8(0)));
    queue.push_back(u8(3));
    queue.push_back(u8(4));

    {
        auto values = queue.range_mut(range(1_usize, 3_usize));
        EXPECT_EQ(values.len(), 2_usize);
        values.next().unwrap()      = u8(7);
        values.next_back().unwrap() = u8(8);
        EXPECT_TRUE(values.next().is_none());
    }

    EXPECT_EQ(queue.pop_front(), Some(u8(1)));
    EXPECT_EQ(queue.pop_front(), Some(u8(7)));
    EXPECT_EQ(queue.pop_front(), Some(u8(8)));
    EXPECT_EQ(queue.pop_front(), Some(u8(4)));
    EXPECT_TRUE(queue.range(RangeTo { 0_usize }).next().is_none());
    EXPECT_TRUE(queue.range_mut(RangeFull {}).next_back().is_none());
}

TEST(VecDequeDeathTest, RangeRejectsInvalidBounds) {
    ::alloc::collections::VecDeque<i32> queue;
    queue.push_back(1_i32);
    EXPECT_DEATH((void)queue.range(range(1_usize, 0_usize)), "VecDeque range out of bounds");
    EXPECT_DEATH((void)queue.range_mut(RangeToInclusive { usize::MAX }),
                 "VecDeque range out of bounds");
}
