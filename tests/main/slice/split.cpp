#include <rstd/test/gtest.hpp>

import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;
namespace slices = rstd::slice_;

template<typename View, typename Index>
concept CanSplitOff = requires(View& view, Index index) { slices::split_off(view, index); };
template<typename View, typename Index>
concept CanSplitOffMut = requires(View& view, Index index) { slices::split_off_mut(view, index); };

static_assert(! CanSplitOff<slice<int>, Range<usize>>);
static_assert(! CanSplitOff<slice<int>, RangeFull>);
static_assert(! CanSplitOff<const slice<int>, RangeTo<usize>>);
static_assert(! CanSplitOffMut<mut_ref<int[]>, RangeInclusive<usize>>);
static_assert(! CanSplitOffMut<mut_ref<int[]>, RangeFull>);
static_assert(! CanSplitOffMut<slice<int>, RangeFrom<usize>>);

constexpr bool checked_split_positions() {
    int  values[]    = { 1, 2, 3, 4 };
    auto read        = slice<int>::from_array(values);
    auto end         = read.get(read.len(), 0_usize).unwrap().as_raw_ptr();
    auto [head, all] = slices::split_at_checked(read, 0_usize).unwrap();
    if (! head.is_empty() || head.as_raw_ptr() != values || all.len() != read.len()) return false;
    auto [whole, tail] = slices::split_at_checked(read, read.len()).unwrap();
    if (whole.len() != read.len() || ! tail.is_empty() || tail.as_raw_ptr() != end) return false;
    if (slices::split_at_checked(read, usize::MAX)) return false;

    auto edit = mut_ref<int[]>::from_array(values);
    if (slices::split_at_mut_checked(edit, 5_usize)) return false;
    auto [left, right] = slices::split_at_mut_checked(edit, 2_usize).unwrap();
    left[1_usize]      = 5;
    right[0_usize]     = 6;
    if (left.len() != 2_usize || right.len() != 2_usize) return false;
    auto updated = slice<int>::from_array(values);
    return updated[1_usize] == 5 && updated[2_usize] == 6;
}

static_assert(checked_split_positions());

TEST(Slice, SplitAtCheckedPreservesPositions) {
    EXPECT_TRUE(checked_split_positions());
    slice<int>     empty;
    mut_ref<int[]> writable;
    auto [left, right] = slices::split_at_mut_checked(writable, 0_usize).unwrap();
    EXPECT_TRUE(left.as_raw_ptr() == nullptr && right.as_raw_ptr() == nullptr);
    EXPECT_TRUE(slices::split_at_checked(empty, 0_usize).is_some());
    EXPECT_TRUE(slices::split_off(empty, RangeToInclusive { 0_usize }).is_none());
    EXPECT_TRUE(slices::split_off_mut(writable, RangeFrom { 0_usize }).unwrap().is_empty());
}

TEST(Slice, SplitOffPreservesEmptyEndsAndRejectsOverflow) {
    int  values[] = { 1, 2, 3 };
    auto read     = slice<int>::from_array(values);
    auto end      = read.get(read.len(), 0_usize).unwrap().as_raw_ptr();
    EXPECT_TRUE(slices::split_off(read, RangeFrom { 4_usize }).is_none());
    EXPECT_TRUE(slices::split_off(read, RangeToInclusive { usize::MAX }).is_none());
    EXPECT_TRUE(read.as_raw_ptr() == values && read.len() == 3_usize);
    EXPECT_TRUE(slices::split_off(read, RangeFrom { 3_usize }).unwrap().as_raw_ptr() == end);
    auto front = slices::split_off(read, RangeToInclusive { 1_usize }).unwrap();
    EXPECT_TRUE(front.len() == 2_usize && front[1_usize] == 2);
    EXPECT_TRUE(slices::split_off(read, RangeTo { 1_usize }).unwrap()[0_usize] == 3);
    EXPECT_TRUE(read.is_empty() && read.as_raw_ptr() == end);
    auto back = slices::split_off(front, RangeFrom { 0_usize }).unwrap();
    EXPECT_TRUE(back.len() == 2_usize && front.is_empty() && front.as_raw_ptr() == values);
}

TEST(Slice, SplitOffMutWritesDisjointByteRanges) {
    rstd::byte values[4] {};
    auto       rest = mut_ref<u8[]>::from_array(values);
    EXPECT_TRUE(slices::split_off_mut(rest, RangeTo { 5_usize }).is_none());
    EXPECT_TRUE(slices::split_off_mut(rest, RangeToInclusive { 4_usize }).is_none());
    EXPECT_TRUE(rest.len() == 4_usize && rest.as_raw_ptr() == values);
    auto first     = slices::split_off_mut(rest, RangeToInclusive { 0_usize }).unwrap();
    auto last      = slices::split_off_mut(rest, RangeFrom { 2_usize }).unwrap();
    first[0_usize] = u8(1);
    rest[1_usize]  = u8(2);
    last[0_usize]  = u8(3);
    auto read      = slice<u8>::from_array(values);
    EXPECT_TRUE(read[0_usize] == u8(1) && read[2_usize] == u8(2) && read[3_usize] == u8(3));
}

TEST(Slice, SplitExactChunksKeepEndPointer) {
    int  values[] = { 1, 2, 3, 4 };
    auto read     = slice<int>::from_array(values);
    auto end      = read.get(read.len(), 0_usize).unwrap().as_raw_ptr();
    auto chunks   = read.chunks_exact(2_usize);
    EXPECT_TRUE(chunks.next_back().unwrap()[0_usize] == 3);
    EXPECT_TRUE(chunks.next().unwrap()[1_usize] == 2);
    EXPECT_TRUE(chunks.remainder().as_raw_ptr() == end);
    auto edit = mut_ref<int[]>::from_array(values).chunks_exact_mut(2_usize);
    auto tail = rstd::move(edit).into_remainder();
    EXPECT_TRUE(tail.is_empty() && tail.as_raw_ptr() == end);
}
