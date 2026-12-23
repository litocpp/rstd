#include <rstd/test/gtest.hpp>
import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;
namespace iter   = rstd::iter;
namespace slices = rstd::slice_;

template<typename T>
concept SliceIteration = requires(const T& view) {
    view.iter();
    view.windows(1_usize);
    view.chunks(1_usize);
    view.chunks_exact(1_usize);
    view.chunk_by([](int a, int b) {
        return a == b;
    });
};

template<typename T>
concept MutableSliceIteration = requires(T& view) {
    view.iter_mut();
    view.chunks_mut(1_usize);
    view.chunks_exact_mut(1_usize);
    view.chunk_by_mut([](int a, int b) {
        return a == b;
    });
};

static_assert(SliceIteration<slice<int>> && SliceIteration<mut_ref<int[]>>);
static_assert(! SliceIteration<ref<int>> && ! SliceIteration<mut_ref<int>>);
static_assert(MutableSliceIteration<mut_ref<int[]>>);
static_assert(! MutableSliceIteration<slice<int>> && ! MutableSliceIteration<const mut_ref<int[]>>);
static_assert(rstd::mtp::same_as<decltype(slice<u8>().iter()), iter::SliceIter<u8>>);
static_assert(rstd::mtp::same_as<decltype(mut_ref<u8[]>().iter()), iter::SliceIter<u8>>);
static_assert(rstd::mtp::same_as<decltype(mut_ref<u8[]>().iter_mut()), iter::SliceIterMut<u8>>);
static_assert(rstd::mtp::same_as<slices::ChunksMut<int>::Item, mut_ref<int[]>>);
static_assert(rstd::mtp::copy<slices::Chunks<int>> && ! rstd::mtp::copy<slices::ChunksMut<int>>);
static_assert(! rstd::mtp::copy<slices::ChunksExactMut<int>>);

constexpr auto slice_elements() -> bool {
    int  data[] = { 1, 2, 3, 4 };
    auto source = slice<int>::from_array(data).subslice(1_usize, 2_usize).iter();
    if (source.len() != 2_usize || source.next_back()->as_raw_ptr() != &data[2] ||
        source.next()->as_raw_ptr() != &data[1] || source.next().is_some())
        return false;
    auto values = mut_ref<int[]>::from_array(data);
    values.iter_mut().for_each([](auto value) {
        *value *= 2;
    });
    return values.iter().all([](auto value) {
        return *value % 2 == 0;
    }) && data[0] == 2 &&
           data[3] == 8 && slice<int>().iter().next().is_none() &&
           mut_ref<int[]>().iter_mut().next_back().is_none();
}

constexpr auto mutable_chunks() -> bool {
    int  data[] = { 1, 2, 3, 4, 5 };
    auto values = mut_ref<int[]>::from_array(data);
    auto chunks = values.chunks_mut(2_usize);
    auto last   = chunks.next_back().unwrap();
    auto first  = chunks.next().unwrap();
    auto middle = chunks.next_back().unwrap();
    if (last.len() != 1_usize || chunks.next().is_some()) return false;
    first[0_usize]  = 10;
    middle[0_usize] = 30;
    last[0_usize]   = 50;
    if (data[0] != 10 || data[2] != 30 || data[4] != 50) return false;
    auto exact = values.chunks_exact_mut(2_usize);
    if (exact.len() != 2_usize) return false;
    auto moved = rstd::move(exact);
    if (exact.next().is_some() || ! rstd::move(exact).into_remainder().is_empty()) return false;
    auto second = moved.next_back().unwrap();
    auto tail   = rstd::move(moved).into_remainder();
    if (moved.next().is_some() || tail.len() != 1_usize) return false;
    second[1_usize] = 40;
    tail[0_usize]   = 51;
    return data[3] == 40 && data[4] == 51;
}

constexpr auto mutable_groups() -> bool {
    rstd::byte data[] = { rstd::byte { 1 }, rstd::byte { 2 }, rstd::byte { 0 }, rstd::byte { 1 } };
    auto       values = mut_ref<u8[]>::from_array(data);
    auto       groups = values.chunk_by_mut([](u8 a, u8 b) {
        return a < b;
    });
    auto       right  = groups.next_back().unwrap();
    auto       left   = groups.next().unwrap();
    if (right.len() != 2_usize || left.len() != 2_usize || groups.next_back().is_some())
        return false;
    right[0_usize]                    = u8(9);
    left.iter_mut().next()->get_mut() = u8(7);
    return data[0] == rstd::byte { 7 } && data[2] == rstd::byte { 9 };
}

static_assert(slice_elements());
static_assert(mutable_chunks());
static_assert(mutable_groups());

TEST(IterSlice, SliceMembersBorrowStorage) {
    EXPECT_TRUE(slice_elements());
    EXPECT_TRUE(mutable_chunks());
    EXPECT_TRUE(mutable_groups());
}

TEST(IterSlice, ReadOnlyIterationFromMutableView) {
    int        data[] = { 1, 2, 3, 4 };
    const auto view   = mut_ref<int[]>::from_array(data);
    auto       pairs  = view.windows(2_usize);
    static_assert(rstd::mtp::same_as<decltype(pairs)::Item, slice<int>>);
    [[unsafe]] { EXPECT_EQ(pairs.next_back()->as_raw_ptr(), data + 2); }
    auto chunks = view.chunks(2_usize);
    auto copy   = chunks;
    EXPECT_EQ(chunks.next()->as_raw_ptr(), data);
    EXPECT_EQ(copy.next()->as_raw_ptr(), data);
    [[unsafe]] { EXPECT_EQ(view.chunks_exact(2_usize).remainder().as_raw_ptr(), data + 4); }
    auto increasing = [](const int& a, const int& b) {
        return a < b;
    };
    auto groups = view.chunk_by(increasing);
    EXPECT_EQ(groups.next()->len(), 4_usize);
    auto direct = slices::ChunkBy(view.as_ref(), increasing);
    EXPECT_EQ(direct.next_back()->len(), 4_usize);
}

constexpr auto slice_chunks() -> bool {
    const int data[] = { 1, 2, 3, 4, 5 };
    [[unsafe]] {
        auto source = slice<int>::from_raw_parts(data, 5_usize);
        auto chunks = source.chunks(2_usize);
        if (chunks.len() != 3_usize) return false;
        auto tail = chunks.next_back().unwrap();
        if (tail.len() != 1_usize || tail.as_raw_ptr() != &data[4]) return false;
        if (chunks.next()->as_raw_ptr() != data) return false;
        if (chunks.next_back()->as_raw_ptr() != &data[2]) return false;
        if (chunks.next().is_some() || chunks.len() != 0_usize) return false;
        auto exact = source.chunks_exact(2_usize);
        if (exact.remainder().as_raw_ptr() != &data[4] || exact.remainder().len() != 1_usize)
            return false;
        if (exact.next_back()->len() != 2_usize || exact.next()->len() != 2_usize) return false;
        return exact.next().is_none() && exact.remainder()[0_usize] == 5;
    }
}

constexpr auto slice_windows() -> bool {
    const int data[]  = { 1, 2, 3, 4 };
    auto      windows = slice<int>::from_array(data).windows(2_usize);
    if (windows.len() != 3_usize || windows.next()->as_raw_ptr() != data) return false;
    if (windows.next_back()->as_raw_ptr() != &data[2]) return false;
    if (windows.next()->as_raw_ptr() != &data[1]) return false;
    return windows.next_back().is_none();
}

constexpr auto contiguous_groups() -> bool {
    const int data[] = { 1, 1, 2, 1 };
    auto      groups = slice<int>::from_array(data).chunk_by([](int a, int b) {
        return a == b;
    });
    if (groups.next()->len() != 2_usize) return false;
    if (groups.next_back()->as_raw_ptr() != &data[3]) return false;
    if (groups.next()->as_raw_ptr() != &data[2]) return false;
    return groups.next_back().is_none();
}

static_assert(slice_chunks());
static_assert(slice_windows());
static_assert(contiguous_groups());

TEST(IterSlice, BorrowedChunks) {
    EXPECT_TRUE(slice_chunks());
}
TEST(IterSlice, OverlappingWindows) {
    EXPECT_TRUE(slice_windows());
}
TEST(IterSlice, AdjacentGroups) {
    EXPECT_TRUE(contiguous_groups());
}

TEST(IterSlice, EmptyAndOversizedWidths) {
    slice<int> empty;
    EXPECT_TRUE(slices::chunks(empty, usize::MAX).next().is_none());
    EXPECT_TRUE(slices::windows(empty, usize::MAX).next().is_none());
    const int data[] = { 1 };
    [[unsafe]] {
        auto source = slice<int>::from_raw_parts(data, 1_usize);
        EXPECT_EQ(slices::chunks(source, usize::MAX).next()->len(), 1_usize);
        auto exact = slices::chunks_exact(source, usize::MAX);
        EXPECT_TRUE(exact.next().is_none());
        EXPECT_EQ(exact.remainder().len(), 1_usize);
        EXPECT_TRUE(slices::windows(source, usize::MAX).next().is_none());
        int  value[] = { 1 };
        auto values  = mut_ref<int[]>::from_array(value);
        EXPECT_EQ(values.chunks_mut(usize::MAX).next_back()->len(), 1_usize);
        auto edits = values.chunks_exact_mut(usize::MAX);
        EXPECT_TRUE(edits.next_back().is_none());
        EXPECT_EQ(rstd::move(edits).into_remainder().as_raw_ptr(), value);
        EXPECT_TRUE(mut_ref<int[]>().chunks_mut(1_usize).next().is_none());
    }
}

TEST(IterSlice, ZeroWidthRejected) {
    EXPECT_DEATH((void)slices::chunks(slice<int>(), 0_usize), "width 0");
    EXPECT_DEATH((void)slices::chunks_exact(slice<int>(), 0_usize), "width 0");
    EXPECT_DEATH((void)slices::windows(slice<int>(), 0_usize), "width 0");
    EXPECT_DEATH((void)mut_ref<int[]>().chunks_mut(0_usize), "width 0");
    EXPECT_DEATH((void)mut_ref<int[]>().chunks_exact_mut(0_usize), "width 0");
}

TEST(IterSlice, ReversePredicateKeepsArgumentOrder) {
    const int data[] = { 1, 2, 3, 0, 1 };
    [[unsafe]] {
        auto groups = slices::chunk_by(slice<int>::from_raw_parts(data, 5_usize), [](int a, int b) {
            return a < b;
        });
        EXPECT_EQ(groups.next_back()->len(), 2_usize);
        EXPECT_EQ(groups.next()->len(), 3_usize);
    }
}

TEST(IterFactory, SeparatorsAreLazy) {
    int  calls  = 0;
    auto source = iter::range(1_i32, 4_i32).intersperse_with([&] {
        ++calls;
        return 0_i32;
    });
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(source.next().unwrap(), 1_i32);
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(source.next().unwrap(), 0_i32);
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(source.next().unwrap(), 2_i32);
    EXPECT_EQ(calls, 1);
    auto rest = rstd::move(source).collect<Vec<i32>>();
    EXPECT_EQ(calls, 2);
    EXPECT_EQ(rest.len(), 2_usize);
    EXPECT_EQ(rest[1_usize], 3_i32);
    EXPECT_TRUE(iter::empty<i32>()
                    .intersperse_with([&] {
                        ++calls;
                        return 0_i32;
                    })
                    .next()
                    .is_none());
    EXPECT_EQ(calls, 2);
}

struct FactoryItem {
    int value;
    explicit constexpr FactoryItem(int n): value(n) {}
    constexpr FactoryItem(FactoryItem&&)          = default;
    FactoryItem(const FactoryItem&)               = delete;
    auto operator=(FactoryItem&&) -> FactoryItem& = delete;
};

constexpr auto move_only_separators() -> bool {
    auto source = iter::range(1_i32, 3_i32)
                      .map([](i32 x) {
                          return FactoryItem(x.to_primitive());
                      })
                      .intersperse_with([] {
                          return FactoryItem(0);
                      });
    return source.next()->value == 1 && source.next()->value == 0 && source.next()->value == 2 &&
           source.next().is_none();
}
static_assert(move_only_separators());
TEST(IterFactory, NonAssignableItems) {
    EXPECT_TRUE(move_only_separators());
}
