#include <rstd/test/gtest.hpp>
import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::collections::LruMap;

namespace
{

struct ConstantHasher {
    void write(slice<u8>) noexcept {}
    auto finish() const noexcept -> u64 { return 1_u64; }
};

struct MoveKey {
    i32 key;
    i32 origin;

    MoveKey(i32 key, i32 origin): key(key), origin(origin) {}
    MoveKey(const MoveKey&) = delete;
    MoveKey(MoveKey&&)      = default;

    friend auto operator==(const MoveKey& left, const MoveKey& right) noexcept -> bool {
        return left.key == right.key;
    }
};

} // namespace

namespace rstd
{

template<>
struct Impl<hash::Hash, MoveKey> : ImplBase<MoveKey> {
    template<typename H>
        requires Impled<H, hash::Hasher>
    void hash(H& state) const noexcept {
        hash::write_value(state, this->self().key);
    }
};

} // namespace rstd

TEST(LruMap, PeekLeavesOrderAndGetRefreshesIt) {
    LruMap<i32, i32> map;
    EXPECT_TRUE(map.is_empty());
    EXPECT_TRUE(map.pop_lru().is_none());
    EXPECT_TRUE(map.get(1_i32).is_none());
    EXPECT_FALSE(map.touch(1_i32));
    EXPECT_TRUE(map.remove(1_i32).is_none());

    (void)map.insert(1_i32, 11_i32);
    (void)map.insert(2_i32, 22_i32);
    (void)map.insert(3_i32, 33_i32);
    EXPECT_EQ(**map.peek(2_i32), 22_i32);
    EXPECT_EQ(**map.get(1_i32), 11_i32);

    auto removed = map.pop_lru().unwrap();
    EXPECT_EQ(removed.template get<0>(), 2_i32);
    EXPECT_EQ(removed.template get<1>(), 22_i32);
    EXPECT_TRUE(map.touch(3_i32));
    EXPECT_EQ(map.pop_lru().unwrap().template get<0>(), 1_i32);
    EXPECT_EQ(map.remove(3_i32), Some(33_i32));
    EXPECT_TRUE(map.is_empty());
}

TEST(LruMap, ReplacementAndSlotReuseKeepMoveOnlyKeys) {
    LruMap<MoveKey, Box<i32>> map;
    (void)map.insert(MoveKey(1_i32, 11_i32), Box<i32>::make(10_i32));
    (void)map.insert(MoveKey(2_i32, 22_i32), Box<i32>::make(20_i32));
    auto old = map.insert(MoveKey(1_i32, 99_i32), Box<i32>::make(100_i32));
    EXPECT_EQ(**old, 10_i32);
    EXPECT_EQ(map.len(), 2_usize);
    EXPECT_EQ(map.pop_lru().unwrap().template get<0>().key, 2_i32);
    (void)map.insert(MoveKey(3_i32, 33_i32), Box<i32>::make(30_i32));
    auto oldest = map.pop_lru().unwrap();
    EXPECT_EQ(oldest.template get<0>().origin, 11_i32);
    EXPECT_EQ(*oldest.template get<1>(), 100_i32);

    auto*      original_map = &map;
    const auto moved        = rstd::move(map);
    [[unsafe]] { EXPECT_TRUE(original_map->is_empty()); }
    EXPECT_EQ(***moved.peek(MoveKey(3_i32, 0_i32)), 30_i32);
}

TEST(LruMap, CollisionsAndGrowthPreserveRecency) {
    LruMap<i32, i32, rstd::hash::BuildHasherDefault<ConstantHasher>> map;
    for (i32 key {}; key < 96_i32; key += 1_i32) {
        EXPECT_TRUE(map.insert(key, key * 3_i32).is_none());
    }
    for (i32 key { 1 }; key < 96_i32; key += 2_i32) {
        EXPECT_EQ(map.remove(key), Some(key * 3_i32));
    }
    for (i32 key { 96 }; key < 160_i32; key += 1_i32) {
        (void)map.insert(key, key * 3_i32);
    }
    EXPECT_TRUE(map.touch(0_i32));
    for (i32 key { 2 }; key < 96_i32; key += 2_i32) {
        EXPECT_EQ(map.pop_lru().unwrap().template get<0>(), key);
    }
    for (i32 key { 96 }; key < 160_i32; key += 1_i32) {
        auto popped = map.pop_lru().unwrap();
        EXPECT_EQ(popped.template get<0>(), key);
        EXPECT_EQ(popped.template get<1>(), key * 3_i32);
    }
    EXPECT_EQ(map.pop_lru().unwrap().template get<0>(), 0_i32);
    EXPECT_TRUE(map.is_empty());
}

TEST(LruMap, PeekMutChangesTheValueWithoutTouchingTheEntry) {
    LruMap<i32, i32> map;
    EXPECT_TRUE(map.peek_mut(1_i32).is_none());
    (void)map.insert(1_i32, 10_i32);
    (void)map.insert(2_i32, 20_i32);
    {
        auto oldest = map.peek_mut(1_i32).unwrap();
        *oldest     = 11_i32;
    }

    auto oldest = map.pop_lru().unwrap();
    EXPECT_EQ(oldest.template get<0>(), 1_i32);
    EXPECT_EQ(oldest.template get<1>(), 11_i32);
    EXPECT_EQ(**map.peek(2_i32), 20_i32);
}

TEST(LruMap, RetainVisitsOldestFirstAndPreservesSurvivorOrder) {
    LruMap<i32, i32> map;
    for (i32 key { 1 }; key <= 5_i32; key += 1_i32) {
        (void)map.insert(key, key * 10_i32);
    }
    EXPECT_TRUE(map.touch(2_i32));
    EXPECT_TRUE(map.touch(4_i32));

    Vec<i32> visited;
    map.retain([&](const i32& key, const i32& value) {
        visited.push(i32(key));
        EXPECT_EQ(value, key * 10_i32);
        return key == 3_i32 || key == 2_i32;
    });
    const i32 order[] { 1_i32, 3_i32, 5_i32, 2_i32, 4_i32 };
    EXPECT_TRUE(visited.as_slice() == slice<i32>::from_array(order));
    EXPECT_EQ(map.len(), 2_usize);
    EXPECT_TRUE(map.peek(1_i32).is_none());
    EXPECT_TRUE(map.peek(4_i32).is_none());
    EXPECT_TRUE(map.peek(5_i32).is_none());
    EXPECT_EQ(map.pop_lru().unwrap().template get<0>(), 3_i32);
    EXPECT_EQ(map.pop_lru().unwrap().template get<0>(), 2_i32);
    EXPECT_TRUE(map.is_empty());
}

TEST(LruMap, ClearResetsTheIndexAndAllAccessLinks) {
    LruMap<i32, Box<i32>> map;
    (void)map.insert(1_i32, Box<i32>::make(10_i32));
    (void)map.insert(2_i32, Box<i32>::make(20_i32));
    (void)map.insert(3_i32, Box<i32>::make(30_i32));
    (void)map.remove(2_i32);
    map.clear();
    map.clear();

    EXPECT_TRUE(map.is_empty());
    EXPECT_TRUE(map.peek(1_i32).is_none());
    EXPECT_TRUE(map.peek(3_i32).is_none());
    EXPECT_TRUE(map.pop_lru().is_none());
    EXPECT_TRUE(map.insert(3_i32, Box<i32>::make(35_i32)).is_none());
    EXPECT_TRUE(map.insert(4_i32, Box<i32>::make(40_i32)).is_none());
    EXPECT_EQ(*map.pop_lru().unwrap().template get<1>(), 35_i32);
    EXPECT_EQ(*map.pop_lru().unwrap().template get<1>(), 40_i32);
    EXPECT_TRUE(map.is_empty());
}
