#include <rstd/test/gtest.hpp>

import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;

template<typename T>
concept MutableEndpoints = requires(T& value) {
    value.first_mut();
    value.last_mut();
};

static_assert(! MutableEndpoints<slice<int>>);
static_assert(MutableEndpoints<mut_ref<int[]>>);
static_assert(! MutableEndpoints<ref<int>>);
static_assert(
    rstd::mtp::same_as<decltype(rstd::mtp::declval<mut_ref<u8[]>>().last()), Option<ref<u8>>>);
static_assert(rstd::mtp::same_as<decltype(rstd::mtp::declval<mut_ref<u8[]>>().last_mut()),
                                 Option<mut_ref<u8>>>);

constexpr bool slice_endpoints() {
    slice<int>     empty;
    mut_ref<int[]> mutable_empty;
    if (empty.first().is_some() || empty.last().is_some() || mutable_empty.first_mut().is_some() ||
        mutable_empty.last_mut().is_some())
        return false;
    int data[] = { 1, 2, 3 };
    [[unsafe]] {
        auto values = mut_ref<int[]>::from_raw_parts(data, 3_usize);
        if (values.first()->as_raw_ptr() != data || values.last()->as_raw_ptr() != data + 2)
            return false;
        values.first_mut()->get_mut() = 4;
        values.last_mut()->get_mut()  = 7;
        auto readonly                 = values.as_ref();
        if (readonly.first()->get() != 4 || readonly.last()->get() != 7) return false;
        auto single = slice<int>::from_raw_parts(data, 1_usize);
        return single.first()->as_raw_ptr() == single.last()->as_raw_ptr();
    }
}

constexpr bool byte_endpoints() {
    mut_ref<u8[]> empty;
    if (empty.first().is_some() || empty.last().is_some() || empty.first_mut().is_some() ||
        empty.last_mut().is_some())
        return false;
    rstd::byte data[] = { rstd::byte { 1 }, rstd::byte { 2 } };
    [[unsafe]] {
        auto values = mut_ref<u8[]>::from_raw_parts(data, 2_usize);
        if (values.first()->as_raw_ptr() != data || values.last()->as_raw_ptr() != data + 1)
            return false;
        auto first = values.first_mut().unwrap();
        auto last  = values.last_mut().unwrap();
        first      = u8(4);
        last       = u8(9);
        return values.first()->get() == u8(4) && values.last()->get() == u8(9) &&
               data[0] == rstd::byte { 4 } && data[1] == rstd::byte { 9 };
    }
}

static_assert(slice_endpoints());
static_assert(byte_endpoints());

TEST(Slice, EndpointsBorrowObjectsAndBytes) {
    EXPECT_TRUE(slice_endpoints());
    EXPECT_TRUE(byte_endpoints());
}

TEST(Slice, EndpointOutlivesTemporaryView) {
    int  data[] = { 1, 2 };
    auto last   = [](int* data) {
        [[unsafe]] {
            auto view = slice<int>::from_raw_parts(data, 2_usize);
            return view.last().unwrap();
        }
    }(data);
    data[1] = 7;
    EXPECT_EQ(last.get(), 7);
}

TEST(Slice, SwapBoundsAndMoveOnly) {
    struct Value {
        int key;
        explicit Value(int key): key(key) {}
        Value(Value&&)                    = default;
        Value(const Value&)               = delete;
        auto operator=(Value&&) -> Value& = delete;
    };
    Value rows[] = { Value(1), Value(2) };
    [[unsafe]] {
        auto values = mut_ref<Value[]>::from_raw_parts(rows, 2_usize);
        rstd::slice_::swap(values, 0_usize, 1_usize);
        EXPECT_EQ(rows[0].key, 2);
        EXPECT_EQ(rows[1].key, 1);
        rstd::slice_::swap(values, 0_usize, 0_usize);
        EXPECT_EQ(rows[0].key, 2);
        EXPECT_DEATH(rstd::slice_::swap(values, 2_usize, 2_usize), "index out of bounds");
        EXPECT_DEATH(rstd::slice_::swap(mut_ref<u8[]> {}, 0_usize, 0_usize), "index out of bounds");
    }
}

namespace
{

struct CloneOnly : rstd::clone::Clone::Members<CloneOnly> {
    int  value;
    int* clone_froms;

    CloneOnly(int value, int& clone_froms): value(value), clone_froms(&clone_froms) {}
    CloneOnly(const CloneOnly&)                    = delete;
    auto operator=(const CloneOnly&) -> CloneOnly& = delete;
    CloneOnly(CloneOnly&&)                         = default;
    auto operator=(CloneOnly&&) -> CloneOnly&      = default;

    auto clone() const -> CloneOnly {
        [[unsafe]] { return CloneOnly { value, *clone_froms }; }
    }
    void clone_from(const CloneOnly& source) {
        value = source.value;
        [[unsafe]] { ++*clone_froms; }
    }
};

struct NonTrivialDrop {
    int value;
    ~NonTrivialDrop() {}
};

template<typename T>
concept SliceCopyable = requires(rstd::mut_ref<T[]> destination, rstd::slice<T> source) {
    rstd::slice_::copy_from_slice(destination, source);
};

template<typename Pointer>
concept U8SliceRawParts =
    requires(Pointer pointer) { rstd::slice<rstd::u8>::from_raw_parts(pointer, usize()); };

template<typename Pointer>
concept U8MutSliceRawParts =
    requires(Pointer pointer) { rstd::mut_ref<rstd::u8[]>::from_raw_parts(pointer, usize()); };

static_assert(! rstd::mtp::triv_copyable<NonTrivialDrop>);
static_assert(! rstd::Impled<NonTrivialDrop, rstd::Copy>);
static_assert(SliceCopyable<int>);
static_assert(! SliceCopyable<CloneOnly>);
static_assert(rstd::mtp::same_as<decltype(rstd::mtp::declval<rstd::slice<rstd::u8>>().as_raw_ptr()),
                                 rstd::byte const*>);
static_assert(
    rstd::mtp::same_as<decltype(rstd::mtp::declval<rstd::mut_ref<rstd::u8[]>>().as_raw_ptr()),
                       rstd::byte*>);
static_assert(U8SliceRawParts<rstd::byte const*>);
static_assert(U8MutSliceRawParts<rstd::byte*>);
static_assert(! U8SliceRawParts<rstd::u8*>);
static_assert(! U8SliceRawParts<rstd::uint8_t*>);
static_assert(! U8MutSliceRawParts<rstd::u8*>);
static_assert(! U8MutSliceRawParts<rstd::uint8_t*>);
static_assert(
    rstd::mtp::same_as<decltype(*rstd::mtp::declval<rstd::slice<rstd::u8>>().begin()), rstd::u8>);
static_assert(
    rstd::mtp::same_as<decltype(*rstd::mtp::declval<rstd::mut_ref<rstd::u8[]>&>().begin()),
                       rstd::mut_ref<rstd::u8>>);

} // namespace

TEST(Slice, SplitAtMutProducesDisjointViews) {
    int values[] { 1, 2, 3, 4 };
    [[unsafe]] {
        auto whole = rstd::mut_ref<int[]>::from_raw_parts(values, usize(4));

        auto [left, right] = rstd::slice_::split_at_mut(whole, usize(2));
        ASSERT_EQ(left.len(), usize(2));
        ASSERT_EQ(right.len(), usize(2));

        left[usize(1)] = 7;
        right[usize()] = 9;
        EXPECT_EQ(values[1], 7);
        EXPECT_EQ(values[2], 9);

        auto [empty_left, all_right] = rstd::slice_::split_at_mut(whole, usize());
        EXPECT_TRUE(empty_left.is_empty());
        EXPECT_EQ(all_right.len(), usize(4));

        auto [all_left, empty_right] = rstd::slice_::split_at_mut(whole, usize(4));
        EXPECT_EQ(all_left.len(), usize(4));
        EXPECT_TRUE(empty_right.is_empty());
    }
}

TEST(Slice, SplitAtMutRejectsOutOfBoundsIndex) {
    int values[] { 1, 2 };
    [[unsafe]] {
        auto whole = rstd::mut_ref<int[]>::from_raw_parts(values, usize(2));
        EXPECT_DEATH((void)rstd::slice_::split_at_mut(whole, usize(3)),
                     "slice split index out of bounds");
    }
}

TEST(Slice, CopyFromSliceCopiesTypedElements) {
    rstd::u64 source[] { rstd::u64(11), rstd::u64(22), rstd::u64(33) };
    rstd::u64 destination[] { rstd::u64(), rstd::u64(), rstd::u64() };

    [[unsafe]] {
        rstd::slice_::copy_from_slice(
            rstd::mut_ref<rstd::u64[]>::from_raw_parts(destination, usize(3)),
            rstd::slice<rstd::u64>::from_raw_parts(source, usize(3)));
    }

    EXPECT_EQ(destination[0], rstd::u64(11));
    EXPECT_EQ(destination[1], rstd::u64(22));
    EXPECT_EQ(destination[2], rstd::u64(33));
}

TEST(Slice, CopyFromSliceAcceptsEmptySlices) {
    rstd::slice_::copy_from_slice(rstd::mut_ref<int[]>(), rstd::slice<int>());
}

TEST(Slice, CopiesOverlappingRangesUsingCheckedSubslice) {
    int  storage[] { 1, 2, 3, 4 };
    auto values = rstd::mut_ref<int[]>::from_array(storage);

    auto source      = values.as_ref().subslice(usize(), usize(3));
    auto destination = values.subslice(usize(1), usize(3));
    rstd::slice_::copy_from_slice(destination, source);

    EXPECT_EQ(storage[1], 1);
    EXPECT_EQ(storage[2], 2);
    EXPECT_EQ(storage[3], 3);
    EXPECT_TRUE(values.get(values.len()).is_none());
    EXPECT_TRUE(values.get_mut(values.len()).is_none());
    EXPECT_TRUE(values.subslice(values.len(), usize()).is_empty());
}

TEST(Slice, CheckedElementAndRangeAccess) {
    int  storage[] { 1, 2, 3, 4 };
    auto values = mut_ref<int[]>::from_array(storage);
    static_assert(rstd::mtp::same_as<decltype(values.get(0_usize, 0_usize)), Option<slice<int>>>);

    EXPECT_EQ(values.get(1_usize)->get(), 2);
    values.get_mut(1_usize)->get_mut() = 7;
    auto middle                        = values.get_mut(1_usize, 2_usize).unwrap();
    middle[1_usize]                    = 8;
    auto read                          = values.as_ref().get(1_usize, 2_usize).unwrap();
    ASSERT_EQ(read.len(), 2_usize);
    EXPECT_EQ(read[0_usize], 7);
    EXPECT_EQ(read[1_usize], 8);

    EXPECT_TRUE(values.get(values.len()).is_none());
    EXPECT_TRUE(values.get_mut(values.len()).is_none());
    EXPECT_TRUE(values.get(values.len(), 0_usize).unwrap().is_empty());
    EXPECT_TRUE(values.get_mut(values.len(), 0_usize).unwrap().is_empty());
    EXPECT_TRUE(slice<int> {}.get(0_usize, 0_usize).unwrap().is_empty());
    EXPECT_TRUE(values.get(5_usize, 0_usize).is_none());
    EXPECT_TRUE(values.get_mut(3_usize, 2_usize).is_none());
    EXPECT_TRUE(values.get(1_usize, usize::MAX).is_none());
    EXPECT_TRUE(values.get_mut(usize::MAX, 1_usize).is_none());
}

TEST(Slice, IndexesWithHalfOpenRanges) {
    int  storage[] = { 1, 2, 3, 4 };
    auto values    = mut_ref<int[]>::from_array(storage);
    auto indices   = range(1_usize, 3_usize);
    auto writable  = values[indices];
    auto readable  = values.as_ref()[indices];
    static_assert(rstd::mtp::same_as<decltype(writable), mut_ref<int[]>>);
    static_assert(rstd::mtp::same_as<decltype(readable), slice<int>>);

    writable[0_usize]                         = 7;
    values.get_mut(indices).unwrap()[1_usize] = 8;
    ASSERT_EQ(readable.len(), 2_usize);
    EXPECT_EQ(readable[0_usize], 7);
    EXPECT_EQ(values.get(indices).unwrap()[1_usize], 8);
    auto braced = values[{ 1_usize, 3_usize }];
    EXPECT_EQ(braced[0_usize], 7);
    EXPECT_EQ(values.get({})->get(), 1);
    EXPECT_TRUE(values[range(4_usize, 4_usize)].is_empty());
    EXPECT_TRUE(slice<int> {}.get(range(0_usize, 0_usize)).unwrap().is_empty());

    auto reversed      = range(3_usize, 1_usize);
    auto out_of_bounds = range(3_usize, usize::MAX);
    EXPECT_TRUE(values.get(reversed).is_none());
    EXPECT_TRUE(values.get_mut(out_of_bounds).is_none());
    EXPECT_DEATH((void)values[reversed], "slice index out of bounds");
    EXPECT_DEATH((void)values[out_of_bounds], "slice index out of bounds");
}

TEST(Slice, IndexesWithOpenInclusiveAndFullRanges) {
    int  storage[] = { 1, 2, 3, 4 };
    auto values    = mut_ref<int[]>::from_array(storage);
    auto read      = values.as_ref();

    auto tail = values[RangeFrom { 2_usize }];
    EXPECT_EQ(tail.len(), 2_usize);
    tail[0_usize] = 7;
    EXPECT_EQ(read.get(RangeFrom { 2_usize }).unwrap()[0_usize], 7);

    auto head = read[RangeTo { 2_usize }];
    EXPECT_EQ(head.len(), 2_usize);
    values.get_mut(RangeTo { 2_usize }).unwrap()[1_usize] = 8;
    EXPECT_EQ(head[1_usize], 8);

    auto inclusive_head = RangeToInclusive { 1_usize };
    ASSERT_EQ(read[inclusive_head].len(), 2_usize);
    values.get_mut(inclusive_head).unwrap()[1_usize] = 5;
    EXPECT_EQ(read.get(inclusive_head).unwrap()[1_usize], 5);
    EXPECT_EQ(read[RangeToInclusive { 0_usize }].len(), 1_usize);
    EXPECT_EQ(read[RangeToInclusive { 3_usize }].len(), read.len());

    auto inclusive = RangeInclusive { 1_usize, 3_usize };
    ASSERT_EQ(read[inclusive].len(), 3_usize);
    values.get_mut(inclusive).unwrap()[2_usize] = 9;
    EXPECT_EQ(read.get(inclusive).unwrap()[2_usize], 9);

    values[RangeFull {}][0_usize] = 6;
    EXPECT_EQ(read.get(RangeFull {}).unwrap().as_raw_ptr(), storage);
    EXPECT_EQ(values.get_mut(RangeFull {}).unwrap().len(), values.len());
    EXPECT_EQ(storage[0], 6);
}

TEST(Slice, ChecksOpenAndInclusiveRangeBounds) {
    int  storage[] = { 1, 2, 3, 4 };
    auto values    = mut_ref<int[]>::from_array(storage);
    auto read      = values.as_ref();

    auto tail = read.get(RangeFrom { 4_usize }).unwrap();
    EXPECT_TRUE(tail.is_empty());
    [[unsafe]] { EXPECT_EQ(tail[RangeFull {}].as_raw_ptr(), storage + 4); }
    EXPECT_TRUE(read[RangeTo { 0_usize }].is_empty());
    auto empty_inclusive = RangeInclusive { 4_usize, 3_usize };
    EXPECT_TRUE(read[empty_inclusive].is_empty());
    EXPECT_TRUE(values.get_mut(RangeInclusive { 4_usize, 3_usize }).unwrap().is_empty());
    EXPECT_TRUE(slice<int> {}.get(RangeFull {}).unwrap().is_empty());

    EXPECT_TRUE(read.get(RangeFrom { 5_usize }).is_none());
    EXPECT_TRUE(values.get_mut(RangeTo { 5_usize }).is_none());
    EXPECT_TRUE(read.get(RangeInclusive { 3_usize, 1_usize }).is_none());
    EXPECT_TRUE(read.get(RangeInclusive { 4_usize, 4_usize }).is_none());
    EXPECT_TRUE(values.get_mut(RangeInclusive { 0_usize, usize::MAX }).is_none());
    auto invalid = RangeInclusive { 0_usize, usize::MAX };
    EXPECT_DEATH((void)read[invalid], "slice index out of bounds");

    auto invalid_head = RangeToInclusive { read.len() };
    EXPECT_TRUE(read.get(invalid_head).is_none());
    EXPECT_TRUE(values.get_mut(RangeToInclusive { usize::MAX }).is_none());
    EXPECT_TRUE(slice<int> {}.get(RangeToInclusive { 0_usize }).is_none());
    EXPECT_DEATH((void)read[invalid_head], "slice index out of bounds");
}

TEST(Slice, UncheckedAccessPreservesByteStorage) {
    rstd::byte storage[] { rstd::byte { 1 }, rstd::byte { 2 }, rstd::byte { 3 } };
    [[unsafe]] {
        auto bytes    = mut_ref<u8[]>::from_raw_parts(storage, 3_usize);
        auto first    = bytes.get_unchecked_mut(0_usize);
        first         = u8(4);
        auto tail     = bytes.get_unchecked_mut(1_usize, 2_usize);
        tail[0_usize] = u8(5);
        EXPECT_EQ(bytes.get_unchecked(0_usize).get(), u8(4));
        auto readonly = bytes.as_ref().get_unchecked(1_usize, 2_usize);
        ASSERT_EQ(readonly.len(), 2_usize);
        EXPECT_EQ(readonly[0_usize], u8(5));
        EXPECT_EQ(readonly[1_usize], u8(3));
        EXPECT_TRUE(bytes.get_unchecked(3_usize, 0_usize).is_empty());
    }
    EXPECT_EQ(storage[0], rstd::byte { 4 });
    EXPECT_EQ(storage[1], rstd::byte { 5 });
}

TEST(Slice, UncheckedRangeAccess) {
    int  storage[] = { 1, 2, 3, 4 };
    auto values    = mut_ref<int[]>::from_array(storage);
    auto read      = values.as_ref();

    [[unsafe]] {
        auto middle = values.get_unchecked_mut(range(1_usize, 3_usize));
        ASSERT_EQ(middle.len(), 2_usize);
        middle[0_usize] = 7;
        EXPECT_EQ(read.get_unchecked(range(1_usize, 3_usize))[0_usize], 7);
        EXPECT_EQ(read.get_unchecked(RangeFrom { 2_usize }).as_raw_ptr(), storage + 2);
        EXPECT_EQ(read.get_unchecked(RangeTo { 2_usize }).len(), 2_usize);
        EXPECT_EQ(read.get_unchecked(RangeInclusive { 1_usize, 3_usize }).len(), 3_usize);

        auto head = values.get_unchecked_mut(RangeToInclusive { 1_usize });
        ASSERT_EQ(head.len(), 2_usize);
        head[0_usize] = 9;
        EXPECT_EQ(read.get_unchecked(RangeFull {})[0_usize], 9);

        auto tail = read.get_unchecked(RangeFrom { 4_usize });
        EXPECT_TRUE(tail.is_empty());
        EXPECT_EQ(tail.as_raw_ptr(), storage + 4);
        auto empty = values.get_unchecked_mut(RangeInclusive { 4_usize, 3_usize });
        EXPECT_TRUE(empty.is_empty());
        EXPECT_EQ(empty.as_raw_ptr(), storage + 4);
        EXPECT_TRUE(slice<int> {}.get_unchecked(RangeFull {}).is_empty());
    }
}

TEST(Slice, U8ViewReadsAndWritesByteStorageByValue) {
    rstd::byte storage[] { rstd::byte { 1 }, rstd::byte { 2 }, rstd::byte { 255 } };
    [[unsafe]] {
        auto values = rstd::mut_ref<rstd::u8[]>::from_raw_parts(storage, usize(3));

        EXPECT_EQ(values[usize()], rstd::u8(1));
        values[usize(1)] = rstd::u8(128);
        EXPECT_EQ(storage[1], rstd::byte { 128 });

        auto immutable = values.as_ref();
        static_assert(rstd::mtp::same_as<decltype(immutable[usize()]), rstd::u8>);
        EXPECT_EQ(immutable[usize(2)], rstd::u8(255));
    }
}

TEST(Slice, RangeForUsesLogicalU8ValuesAndProxies) {
    rstd::byte storage[] { rstd::byte { 1 }, rstd::byte { 2 }, rstd::byte { 3 } };
    [[unsafe]] {
        auto values = rstd::mut_ref<rstd::u8[]>::from_raw_parts(storage, usize(3));

        for (auto value : values) value = rstd::u8(value.get().to_primitive() + 2);
        EXPECT_EQ(storage[0], rstd::byte { 3 });
        EXPECT_EQ(storage[2], rstd::byte { 5 });

        auto immutable = values.as_ref();
        auto total     = rstd::u8();
        for (auto value : immutable) total += value;
        EXPECT_EQ(total, rstd::u8(12));
    }
}

TEST(Slice, CloneFromSliceReusesInitializedElements) {
    int       clone_froms = 0;
    CloneOnly source[] { CloneOnly { 4, clone_froms }, CloneOnly { 9, clone_froms } };
    CloneOnly destination[] { CloneOnly { 1, clone_froms }, CloneOnly { 2, clone_froms } };

    [[unsafe]] {
        rstd::slice_::clone_from_slice(
            rstd::mut_ref<CloneOnly[]>::from_raw_parts(destination, usize(2)),
            rstd::slice<CloneOnly>::from_raw_parts(source, usize(2)));
    }

    EXPECT_EQ(destination[0].value, 4);
    EXPECT_EQ(destination[1].value, 9);
    EXPECT_EQ(clone_froms, 2);
}

TEST(Slice, FromSliceRejectsLengthMismatch) {
    int source[] { 1, 2 };
    int destination[] { 0 };

    [[unsafe]] {
        auto source_slice      = rstd::slice<int>::from_raw_parts(source, usize(2));
        auto destination_slice = rstd::mut_ref<int[]>::from_raw_parts(destination, usize(1));

        EXPECT_DEATH(rstd::slice_::copy_from_slice(destination_slice, source_slice),
                     "source and destination slices have different lengths");
    }
}

TEST(Slice, CloneFromSliceRejectsLengthMismatch) {
    int       clone_froms = 0;
    CloneOnly source[] { CloneOnly { 1, clone_froms }, CloneOnly { 2, clone_froms } };
    CloneOnly destination[] { CloneOnly { 0, clone_froms } };

    [[unsafe]] {
        auto source_slice      = rstd::slice<CloneOnly>::from_raw_parts(source, usize(2));
        auto destination_slice = rstd::mut_ref<CloneOnly[]>::from_raw_parts(destination, usize(1));

        EXPECT_DEATH(rstd::slice_::clone_from_slice(destination_slice, source_slice),
                     "source and destination slices have different lengths");
    }
}
