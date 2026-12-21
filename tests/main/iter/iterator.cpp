#include <rstd/test/gtest.hpp>
#include <memory>
import rstd;

using namespace rstd::prelude;
using rstd::Option;
using rstd::Some;
using rstd::None;
using rstd::ref;
using rstd::vec::Vec;
using rstd::string::String;
namespace iter = rstd::iter;
using namespace rstd::literals;

namespace
{

struct ExternalDoubleEnded : DefaultInClass<ExternalDoubleEnded, iter::Iterator> {
    using Item = i32;

    i32 front;
    i32 back;

    ExternalDoubleEnded(i32 first, i32 last): front(first), back(last) {}

    auto next() -> Option<Item> {
        if (front == back) return None();
        auto value = front;
        front += 1_i32;
        return Some(value);
    }

    auto pop_back() -> Option<Item> {
        if (front == back) return None();
        back -= 1_i32;
        return Some(back);
    }

    auto remaining() const -> usize { return rstd::try_from<usize>(back - front).unwrap(); }
};

struct MoveOnlyItem {
    i32 value;

    explicit MoveOnlyItem(i32 value): value(value) {}
    MoveOnlyItem(const MoveOnlyItem&)                    = delete;
    auto operator=(const MoveOnlyItem&) -> MoveOnlyItem& = delete;
    MoveOnlyItem(MoveOnlyItem&&)                         = default;
    auto operator=(MoveOnlyItem&&) -> MoveOnlyItem&      = default;
};

struct CollectDrop {
    int* drops;
    explicit CollectDrop(int& count): drops(&count) {}
    CollectDrop(const CollectDrop&) = delete;
    CollectDrop(CollectDrop&& other): drops(rstd::exchange(other.drops, nullptr)) {}
    auto operator=(CollectDrop&& other) -> CollectDrop& {
        if (drops) ++*drops;
        drops = rstd::exchange(other.drops, nullptr);
        return *this;
    }
    ~CollectDrop() {
        if (drops) ++*drops;
    }
};

struct Total {
    i64 value;
};

struct RvalueCallable {
    auto operator()() & -> MoveOnlyItem = delete;
    auto operator()() && -> MoveOnlyItem { return MoveOnlyItem(11_i32); }
};

struct WrongNext {
    using Item = i32;
    auto next() -> i32 { return i32(); }
};

struct MemberOnlyIntoIterable {
    auto into_iter() && { return iter::once(1_i32); }
};

struct NonFused : DefaultInClass<NonFused, iter::Iterator> {
    using Item = i32;
    int call {};

    auto next() -> Option<Item> {
        ++call;
        if (call == 1 || call > 2) return None();
        return Some(7_i32);
    }
};

struct NonFusedDoubleEnded : DefaultInClass<NonFusedDoubleEnded, iter::Iterator> {
    using Item                                = i32;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    int                   front_calls {};
    int                   back_calls {};

    auto next() -> Option<Item> {
        ++front_calls;
        return front_calls == 2 ? Some(7_i32) : None();
    }

    auto next_back() -> Option<Item> {
        ++back_calls;
        return back_calls == 2 ? Some(8_i32) : None();
    }

    auto size_hint() const -> iter::SizeHint {
        auto length = front_calls == 1 || back_calls == 1 ? 1_usize : usize();
        return { length, Some(length) };
    }
};

template<class T>
concept CanIntoIter = requires(T&& value) { iter::into_iter(rstd::forward<T>(value)); };

template<class T>
concept CanCallMemberIntoIter = requires(T&& value) { rstd::forward<T>(value).into_iter(); };

template<class T>
concept CanFlatten = requires(T&& value) { rstd::forward<T>(value).flatten(); };

template<class T>
concept CanRev = requires(T&& value) { rstd::forward<T>(value).rev(); };

template<class T>
concept CanCopyItems = requires(T&& value) { rstd::forward<T>(value).copied(); };

template<class T>
concept CanCloneItems = requires(T&& value) { rstd::forward<T>(value).cloned(); };

template<class T>
concept CanMap = requires(T&& value) {
    rstd::forward<T>(value).map([](auto item) {
        return item;
    });
};

template<class T>
concept CanCollectVec = requires(T&& value) {
    rstd::forward<T>(value).template collect<Vec<typename rstd::mtp::rm_ref<T>::Item>>();
};

template<class T>
concept CanByRef = requires(T&& value) { rstd::forward<T>(value).by_ref(); };

template<class T>
concept CanAdvanceBack = requires(T& value) { value.advance_back_by(1_usize); };

struct MemberOnlyIterator {
    using Item = i32;

    i32 value;

    auto next() -> Option<Item> {
        if (value == 3_i32) return None();
        auto current = value;
        value += 1_i32;
        return Some(current);
    }
};

struct NextOnly {
    i32 remaining;

    constexpr auto next() -> Option<i32> {
        if (remaining == i32()) return None();
        remaining -= 1_i32;
        return Some(remaining);
    }
};

struct NextOnlySource {};

struct ConstMemberIterator {
    using Item = i32;
    mutable bool done {};
    auto         next() const -> Option<Item> {
        if (done) return None();
        done = true;
        return Some(7_i32);
    }
};

struct InferredExact : NextOnly {
    static constexpr bool PROVEN_EXACT_SIZE = true;
    auto                  len() const -> usize { return rstd::try_from<usize>(remaining).unwrap(); }
};

struct MismatchedItem {
    using Item = i64;
    auto next() -> Option<i32> { return None(); }
    auto size_hint() const -> iter::SizeHint { return { usize(), None() }; }
};

struct BorrowedNext {
    Option<i32> item;
    auto        next() -> Option<i32>& { return item; }
};

struct ExternalNext {
    using Item = i64;
    bool done {};
    auto next() -> Option<i64> { return None(); }
};

template<class I>
concept HasItem = requires { typename iter::item_of<I>; };

struct CountingIntoIterable {
    int* calls;
    i32  start;
    i32  end;
};

struct ExtendOnly {
    Vec<i32> values;
};

template<typename T>
concept ConstRangeFor = requires(const T& value) {
    value.begin();
    value.end();
};

} // namespace

namespace rstd
{

template<>
struct Impl<iter::Iterator, ExternalNext> : ImplBase<ExternalNext> {
    auto next() -> Option<i32> {
        if (this->self().done) return None();
        this->self().done = true;
        return Some(42_i32);
    }
};

template<>
struct Impl<iter::IntoIterator, NextOnlySource> : ImplBase<NextOnlySource> {
    using IntoIter = NextOnly;
    auto into_iter() -> IntoIter { return { 3_i32 }; }
};

template<>
struct Impl<iter::DoubleEndedIterator, ExternalDoubleEnded> : ImplBase<ExternalDoubleEnded> {
    auto next_back() -> Option<i32> { return this->self().pop_back(); }
};

template<>
struct Impl<iter::ExactSizeIterator, ExternalDoubleEnded> : ImplBase<ExternalDoubleEnded> {
    auto len() const -> usize { return this->self().remaining(); }
};

template<>
struct Impl<iter::IntoIterator, CountingIntoIterable> : ImplBase<CountingIntoIterable> {
    using IntoIter = iter::Range<i32>;

    auto into_iter() -> IntoIter {
        ++*this->self().calls;
        return iter::range(this->self().start, this->self().end);
    }
};

template<>
struct Impl<iter::Extend<i32>, ExtendOnly> : ImplBase<ExtendOnly> {
    template<iter::has_next I>
    static void extend(ExtendOnly& collection, I iterator) {
        for (auto item = iterator.next(); item.is_some(); item = iterator.next())
            collection.values.push(rstd::move(*item));
    }

    static void extend_one(ExtendOnly& collection, i32&& item) {
        collection.values.push(rstd::move(item));
    }
};

} // namespace rstd

template<>
struct rstd::Impl<iter::Sum<i32>, Total> : rstd::ImplBase<Total> {
    template<iter::has_next I>
    static auto sum(I input) -> Total {
        return { rstd::move(input).fold(0_i64, [](i64 total, i32 value) {
            return total + rstd::into<i64>(value);
        }) };
    }
};

TEST(Iter, BorrowMapPreservesIdentity) {
    i32  value = 7_i32;
    auto make  = [&value] {
        return iter::from_fn([&value] {
                   return Some(mut_ref<i32>::from_raw_parts(&value));
               })
            .take(2_usize)
            .map([](mut_ref<i32> item) {
                return item;
            });
    };
    auto mapped = make();
    auto item   = mapped.next();
    EXPECT_EQ(item->as_raw_ptr(), rstd::addressof(value));
    **item = 9_i32;
    EXPECT_EQ(make().fold(0_i32,
                          [](i32 sum, mut_ref<i32> item) {
                              return sum + *item;
                          }),
              18_i32);
}

TEST(Iter, RangeCollect) {
    auto v = iter::range(0_i32, 5_i32).collect<Vec<i32>>();
    ASSERT_EQ(v.len(), 5_usize);
    for (auto i = i32(); i < 5_i32; i += 1_i32) {
        EXPECT_EQ(v[rstd::try_from<usize>(i).unwrap()], i);
    }
}

TEST(Iter, FallibleCollectStopsAtFirstFailureAndPreservesRemainder) {
    for (auto stop : iter::range(0_i32, 4_i32)) {
        int  calls = 0;
        auto values =
            iter::range(0_i32, 4_i32).map([&](i32 value) -> rstd::Result<MoveOnlyItem, i32> {
                ++calls;
                if (value == stop) return rstd::Err(value);
                return rstd::Ok(MoveOnlyItem(value));
            });
        auto result = values.by_ref().collect<rstd::Result<Vec<MoveOnlyItem>, i32>>();
        ASSERT_TRUE(result.is_err());
        EXPECT_EQ(result.unwrap_err(), stop);
        EXPECT_EQ(calls, stop.to_primitive() + 1);
        auto remaining = values.next();
        if (stop == 3_i32)
            EXPECT_TRUE(remaining.is_none());
        else
            EXPECT_EQ(remaining->unwrap().value, stop + 1_i32);
    }
    auto empty = iter::empty<rstd::Result<i32, i32>>().collect<rstd::Result<Vec<i32>, i32>>();
    ASSERT_TRUE(empty.is_ok());
    EXPECT_TRUE(empty->is_empty());
    auto success = iter::range(0_i32, 3_i32)
                       .map([](i32 value) -> Option<i32> {
                           return Some(value);
                       })
                       .collect<Option<Vec<i32>>>();
    ASSERT_TRUE(success.is_some());
    EXPECT_EQ(success->len(), 3_usize);
    auto missing = iter::range(0_i32, 4_i32).map([](i32 value) -> Option<i32> {
        return value == 1_i32 ? None() : Some(value);
    });
    EXPECT_TRUE(missing.by_ref().collect<Option<Vec<i32>>>().is_none());
    EXPECT_EQ(missing.next()->unwrap(), 2_i32);

    i32  error     = 17_i32;
    auto reference = iter::once(0_i32)
                         .map([&](i32) -> rstd::Result<i32, i32&> {
                             return rstd::Err<i32&>(error);
                         })
                         .collect<rstd::Result<Vec<i32>, i32&>>();
    EXPECT_EQ(rstd::addressof(reference.unwrap_err()), rstd::addressof(error));
}

TEST(Iter, BorrowsSurviveAdapters) {
    const i32 constant  = 13_i32;
    auto      immutable = iter::from_fn([&] {
                         return Some(ref<i32>::from_raw_parts(&constant));
                          })
                              .take(1_usize)
                              .map([](ref<i32> item) {
                             return item;
                              });
    EXPECT_EQ(immutable.next()->as_raw_ptr(), rstd::addressof(constant));
    i32  value  = 3_i32;
    auto source = [&] {
        return iter::from_fn([&] {
                   return Some(mut_ref<i32>::from_raw_parts(&value));
               })
            .take(3_usize);
    };
    auto filtered = source().filter_map([](mut_ref<i32> value) {
        return Some(value);
    });
    EXPECT_EQ(filtered.next()->as_raw_ptr(), rstd::addressof(value));
    auto mapped = source().map_while([](mut_ref<i32> value) {
        return Some(value);
    });
    EXPECT_EQ(mapped.next()->as_raw_ptr(), rstd::addressof(value));
    auto indexed = source().enumerate().next();
    EXPECT_EQ(indexed->template get<1>().as_raw_ptr(), rstd::addressof(value));
    auto zipped = source().zip(source()).next();
    EXPECT_EQ(zipped->template get<0>().as_raw_ptr(), rstd::addressof(value));
    auto reduced = source().reduce([](mut_ref<i32>, mut_ref<i32> right) {
        return right;
    });
    EXPECT_EQ(reduced->as_raw_ptr(), rstd::addressof(value));
    auto scanned = source().scan(0_i32, [](i32& state, mut_ref<i32> item) {
        state += *item;
        return Some(item);
    });
    EXPECT_EQ(scanned.next()->as_raw_ptr(), rstd::addressof(value));
}

TEST(Iter, AggregationAndPartialComparison) {
    EXPECT_EQ(iter::once(Some(3_i32)).sum(), Some(3_i32));
    EXPECT_EQ(iter::empty<i32>().sum(), 0_i32);
    EXPECT_EQ(iter::empty<i32>().product(), 1_i32);
    EXPECT_TRUE(iter::once(1_i32).ne_by(iter::once(2_i32), [](i32 a, i32 b) {
        return a == b;
    }));
    EXPECT_EQ(iter::once(1_i32).partial_cmp_by(iter::once(2_i32),
                                               [](i32, i32) {
                                                   return rstd::partial_ordering::unordered;
                                               }),
              rstd::partial_ordering::unordered);
    EXPECT_EQ(iter::range(1_i32, 4_i32).sum<Total>().value, 6_i64);
    EXPECT_EQ(iter::range(1_i32, 4_i32).sum<i32>(), 6_i32);
    EXPECT_EQ(iter::range(1_i32, 4_i32).product<i32>(), 6_i32);
    i32 value = 3_i32;
    EXPECT_EQ(iter::from_fn([&] {
                  return Some(ref<i32>::from_raw_parts(&value));
              })
                  .take(2_usize)
                  .sum(),
              6_i32);
    auto optional = iter::range(1_i32, 4_i32)
                        .map([](i32 v) {
                            return Some(v);
                        })
                        .product<Option<i32>>();
    EXPECT_EQ(optional, Some(6_i32));
    auto fallible = iter::range(0_i32, 4_i32).map([](i32 v) -> rstd::Result<i32, i32> {
        if (v == 2_i32) return rstd::Err(19_i32);
        return rstd::Ok(v);
    });
    auto sum      = fallible.by_ref().sum<rstd::Result<i32, i32>>();
    EXPECT_EQ(sum.unwrap_err(), 19_i32);
    EXPECT_EQ(fallible.next()->unwrap(), 3_i32);
    EXPECT_TRUE(iter::range(0_i32, 3_i32).eq_by(iter::range(1_i32, 4_i32), [](i32 a, i32 b) {
        return a + 1_i32 == b;
    }));
    EXPECT_TRUE(iter::range(0_i32, 3_i32).is_sorted_by([](i32 a, i32 b) {
        return a < b;
    }));
    EXPECT_EQ(iter::once(1_i32).cmp_by(iter::once(2_i32),
                                       [](i32 a, i32 b) {
                                           return a <=> b;
                                       }),
              rstd::strong_ordering::less);
    auto nan = f64(__builtin_nan(""));
    EXPECT_EQ(iter::once(nan).partial_cmp(iter::once(f64(1))), rstd::partial_ordering::unordered);
    EXPECT_FALSE(iter::once(nan).le(iter::once(f64(1))));
    EXPECT_FALSE(iter::once(nan).ge(iter::once(f64(1))));
    EXPECT_FALSE(iter::once(nan).chain(iter::once(f64(1))).is_sorted());
}

TEST(Iter, FailedCollectionDestroysPartialOutputOnce) {
    int  drops  = 0;
    int  calls  = 0;
    auto values = iter::range(0_i32, 4_i32).map([&](i32 value) -> rstd::Result<CollectDrop, i32> {
        ++calls;
        if (value == 2_i32) return rstd::Err(11_i32);
        return rstd::Ok(CollectDrop(drops));
    });
    auto result = values.by_ref().collect<rstd::Result<Vec<CollectDrop>, i32>>();
    EXPECT_TRUE(result.is_err());
    EXPECT_EQ(drops, 2);
    EXPECT_EQ(calls, 3);
    auto remainder = values.next();
    EXPECT_EQ(calls, 4);
    EXPECT_EQ(drops, 2);
    remainder = None();
    EXPECT_EQ(drops, 3);
}

TEST(Iter, ReverseDriverMatchesPullAndKeepsReferenceIdentity) {
    Vec<i32> values;
    values.push(1_i32);
    values.push(2_i32);
    values.push(3_i32);
    int  calls   = 0;
    auto mapped  = values.iter_mut().map([&](mut_ref<i32> value) {
        ++calls;
        return value;
    });
    auto stopped = mapped.try_rfold(0_i32, [](i32 total, mut_ref<i32> value) -> Option<i32> {
        if (*value == 2_i32) return None();
        return Some(total + *value);
    });
    EXPECT_TRUE(stopped.is_none());
    EXPECT_EQ(calls, 2);
    EXPECT_EQ(mapped.next()->as_raw_ptr(), rstd::addressof(values[0_usize]));
    EXPECT_EQ(calls, 3);
    auto total = values.iter()
                     .map([](auto v) {
                         return *v;
                     })
                     .rev()
                     .fold(0_i32, [](i32 total, i32 v) {
                         return total * 10_i32 + v;
                     });
    EXPECT_EQ(total, 321_i32);
}

TEST(Iter, PeekableConditionalConsumption) {
    auto values        = iter::range(0_i32, 3_i32).peekable();
    *values.peek_mut() = 7_i32;
    EXPECT_TRUE(values.next_if_eq(0_i32).is_none());
    EXPECT_EQ(values.next_if_eq(7_i32), Some(7_i32));
    EXPECT_TRUE(values
                    .next_if([](i32 v) {
                        return v > 1_i32;
                    })
                    .is_none());
    EXPECT_EQ(values.next_back(), Some(2_i32));
    EXPECT_EQ(values.next(), Some(1_i32));
    EXPECT_EQ(values.peek_mut(), nullptr);
    EXPECT_TRUE(values.next_if_eq(0_i32).is_none());
}

TEST(Iter, SourceFastPathsPreserveStateAndEffects) {
    auto range = iter::range(i32::MIN, i32::MAX);
    EXPECT_EQ(range.nth(usize(2147483648ULL)), Some(0_i32));
    EXPECT_EQ(range.next(), Some(1_i32));
    auto small   = iter::range(0_i32, 3_i32);
    auto missing = small.advance_by(5_usize);
    EXPECT_TRUE(missing.is_err());
    EXPECT_TRUE(small.next().is_none());
    EXPECT_EQ(iter::range(3_i32, 0_i32).count(), 0_usize);
    Vec<i32> values;
    values.push(1_i32);
    values.push(2_i32);
    values.push(3_i32);
    auto slice = values.iter();
    EXPECT_EQ(*slice.nth(1_usize).unwrap(), 2_i32);
    EXPECT_EQ(rstd::as<iter::Iterator>(slice).count(), 1_usize);
    auto last = values.iter().last();
    EXPECT_EQ(**last, 3_i32);
    int effects = 0;
    EXPECT_EQ(values.iter()
                  .inspect([&](auto) {
                      ++effects;
                  })
                  .count(),
              3_usize);
    EXPECT_EQ(effects, 3);
    auto nonfused = iter::from_fn([state = 0]() mutable -> Option<i32> {
        if (state++ == 0) return None();
        return Some(1_i32);
    });
    EXPECT_TRUE(nonfused.by_ref().min().is_none());
    EXPECT_EQ(nonfused.next(), Some(1_i32));
}

TEST(Iter, LanguageRangeForConsumesIterator) {
    auto sum = i32();
    for (auto value : iter::range(0_i32, 5_i32)) sum += value;
    EXPECT_EQ(sum, 10_i32);

    auto iterator = iter::range(0_i32, 5_i32);
    for (auto value : iterator) {
        if (value == 1_i32) break;
    }
    EXPECT_EQ(iterator.next(), Some(2_i32));

    auto moved = i32();
    for (auto value : iter::once(MoveOnlyItem(7_i32))) moved = value.value;
    EXPECT_EQ(moved, 7_i32);

    static_assert(rstd::Impled<iter::Range<i32>, iter::IntoIterator>);
    static_assert(! ConstRangeFor<iter::Range<i32>>);
}

TEST(Iter, ForRangeSupportsExternalMemberIterator) {
    auto external = MemberOnlyIterator { 0_i32 };
    auto sum      = i32();
    for (auto value : iter::for_range(external)) sum += value;
    EXPECT_EQ(sum, 3_i32);

    const ConstMemberIterator borrowed;
    auto                      total = i32();
    for (auto value : iter::for_range(borrowed)) total += value;
    EXPECT_EQ(total, 7_i32);

    auto collected = MemberOnlyIterator { 0_i32 };
    auto values    = rstd::as<iter::Iterator>(collected).collect<Vec<i32>>();
    ASSERT_EQ(values.len(), 3_usize);
    EXPECT_EQ(values[usize()], 0_i32);
    EXPECT_EQ(values[usize(1)], 1_i32);
    EXPECT_EQ(values[usize(2)], 2_i32);
}

TEST(Iter, InferredItemUsesSelectedNextSignature) {
    static_assert(iter::has_next<NextOnly>);
    static_assert(! iter::has_next<NextOnly&>);
    static_assert(rstd::Impled<NextOnly, iter::Iterator, iter::IntoIterator>);
    static_assert(rstd::mtp::same_as<iter::item_of<NextOnly>, i32>);
    static_assert(rstd::mtp::same_as<rstd::trait_api_t<iter::IntoIterator, NextOnly>::Item, i32>);
    static_assert(! iter::has_next<MismatchedItem> && ! HasItem<MismatchedItem>);
    static_assert(! iter::has_next<BorrowedNext> && ! HasItem<BorrowedNext>);
    static_assert(! HasItem<WrongNext> && ! HasItem<int>);
    static_assert(! iter::into_iterable<MismatchedItem>);
    static_assert(rstd::mtp::same_as<iter::item_of<ExternalNext>, i32>);
    static_assert(rstd::mtp::same_as<iter::into_iter_t<MemberOnlyIterator>, MemberOnlyIterator>);
    static_assert(! rstd::Impled<iter::into_iter_t<NextOnly>, iter::FusedIterator>);
    static_assert(rstd::Impled<iter::into_iter_t<InferredExact>, iter::ExactSizeIterator>);

    ExternalNext external;
    EXPECT_EQ(rstd::as<iter::Iterator>(external).size_hint(), iter::SizeHint(usize(), None()));
    EXPECT_EQ(rstd::as<iter::Iterator>(external).sum(), 42_i32);
    EXPECT_EQ(iter::into_iter(ExternalNext {}).next(), Some(42_i32));
    auto exact = iter::into_iter(InferredExact { { 2_i32 } });
    EXPECT_EQ(exact.next(), Some(1_i32));
    EXPECT_EQ(exact.len(), 1_usize);
}

TEST(Iter, NextOnlySupportsAdaptersAndCollection) {
    auto        source   = NextOnly { 4_i32 };
    const auto& borrowed = source;
    auto        view     = rstd::trait_view<iter::Iterator>(borrowed);
    static_assert(! iter::has_next<decltype(view)>);
    EXPECT_EQ(view.size_hint(), iter::SizeHint(usize(), None()));
    auto sum = i32();
    for (auto item : iter::for_range(source)) sum += item;
    EXPECT_EQ(sum, 6_i32);

    auto direct = NextOnly { 4_i32 };
    auto mapped = rstd::as<iter::Iterator>(direct).filter([](i32 n) {
        return n > 1_i32;
    });
    EXPECT_EQ(mapped.size_hint(), iter::SizeHint(usize(), None()));
    EXPECT_EQ(rstd::move(mapped).sum(), 5_i32);
    EXPECT_EQ(iter::into_iter(NextOnlySource {}).sum(), 3_i32);

    auto values = iter::into_iter(NextOnly { 3_i32 })
                      .map([](i32 n) {
                          return n + 1_i32;
                      })
                      .chain(NextOnly { 1_i32 })
                      .collect<Vec<i32>>();
    ASSERT_EQ(values.len(), 4_usize);
    EXPECT_EQ(values[0_usize], 3_i32);
    EXPECT_EQ(values[3_usize], 0_i32);
}

TEST(Iter, LanguageRangeForPreservesBorrowedItems) {
    Vec<i32> values;
    values.push(1_i32);
    values.push(2_i32);
    values.push(3_i32);

    auto sum = i32();
    for (auto value : values.iter()) sum += *value;
    EXPECT_EQ(sum, 6_i32);

    for (auto value : values.iter_mut()) *value += 10_i32;
    EXPECT_EQ(values[0_usize], 11_i32);
    EXPECT_EQ(values[2_usize], 13_i32);

    auto indexed = i32();
    for (auto [index, value] : values.iter().enumerate()) {
        indexed += rstd::try_from<i32>(index).unwrap() * *value;
    }
    EXPECT_EQ(indexed, 38_i32);
}

TEST(Iter, RangeSumCountFold) {
    EXPECT_EQ(iter::range(1_i32, 5_i32).sum(), 10_i32);
    EXPECT_EQ(iter::range(0_i32, 7_i32).count(), 7_usize);
    auto s = iter::range(1_i32, 5_i32).fold(0_i32, [](i32 a, i32 b) {
        return a + b;
    });
    EXPECT_EQ(s, 10_i32);
}

TEST(Iter, MapFilterChain) {
    auto v = iter::range(0_i32, 10_i32)
                 .map([](i32 x) {
                     return x * 2_i32;
                 })
                 .filter([](const i32& x) {
                     return x > 4_i32;
                 })
                 .collect<Vec<i32>>();
    // 0..10 -> *2 -> 0,2,4,6,8,10,12,14,16,18 -> >4 -> 6,8,10,12,14,16,18
    ASSERT_EQ(v.len(), 7_usize);
    EXPECT_EQ(v[0_usize], 6_i32);
    EXPECT_EQ(v[6_usize], 18_i32);
}

TEST(Iter, MapPreservesIteratorCapabilities) {
    auto calls  = i32();
    auto mapped = iter::range(0_i32, 5_i32).map([&](i32 x) {
        calls += 1_i32;
        return rstd::tuple<i32, i32>(x, calls);
    });

    EXPECT_EQ(calls, i32());
    EXPECT_EQ(mapped.size_hint().template get<0>(), 5_usize);
    EXPECT_EQ(mapped.size_hint().template get<1>(), Some(5_usize));
    EXPECT_EQ(mapped.len(), 5_usize);

    auto back = mapped.next_back();
    ASSERT_TRUE(back.is_some());
    EXPECT_EQ(back->get<0>(), 4_i32);
    EXPECT_EQ(back->get<1>(), 1_i32);

    auto front = mapped.next();
    ASSERT_TRUE(front.is_some());
    EXPECT_EQ(front->get<0>(), 0_i32);
    EXPECT_EQ(front->get<1>(), 2_i32);
    EXPECT_EQ(mapped.len(), 3_usize);
    EXPECT_EQ(mapped.size_hint().template get<0>(), 3_usize);

    auto next_back = rstd::as<iter::DoubleEndedIterator>(mapped).next_back();
    ASSERT_TRUE(next_back.is_some());
    EXPECT_EQ(next_back->get<0>(), 3_i32);
    EXPECT_EQ(next_back->get<1>(), 3_i32);
    EXPECT_EQ(rstd::as<iter::ExactSizeIterator>(mapped).len(), 2_usize);
}

TEST(Iter, MapUsesInnerTraitInterfaces) {
    auto mapped = ExternalDoubleEnded { 0_i32, 4_i32 }.map([](i32 x) {
        return x * 10_i32;
    });
    static_assert(rstd::Impled<decltype(mapped), iter::DoubleEndedIterator>);
    static_assert(rstd::Impled<decltype(mapped), iter::ExactSizeIterator>);

    EXPECT_EQ(mapped.next(), Some(0_i32));
    EXPECT_EQ(mapped.next_back(), Some(30_i32));
    EXPECT_EQ(mapped.len(), 2_usize);

    auto source       = iter::from_fn([]() -> Option<i32> {
        return None();
    });
    auto forward_only = rstd::move(source).map([](i32 x) {
        return x;
    });
    static_assert(! rstd::Impled<decltype(forward_only), iter::DoubleEndedIterator>);
    static_assert(! rstd::Impled<decltype(forward_only), iter::ExactSizeIterator>);
}

TEST(Iter, CapabilitiesAreExplicitAndPropagateByContract) {
    using Range        = decltype(iter::range(0_i32, 4_i32));
    using Map          = decltype(iter::range(0_i32, 4_i32).map([](i32 value) {
        return value;
    }));
    using Filter       = decltype(iter::range(0_i32, 4_i32).filter([](const i32&) {
        return true;
    }));
    using Take         = decltype(iter::range(0_i32, 4_i32).take(2_usize));
    using FromFn       = decltype(iter::from_fn([]() -> Option<i32> {
        return None();
    }));
    using Enumerate    = decltype(iter::range(0_i32, 4_i32).enumerate());
    using Zip          = decltype(iter::range(0_i32, 4_i32).zip(iter::range(0_i32, 3_i32)));
    using Skip         = decltype(iter::range(0_i32, 4_i32).skip(1_usize));
    using StepBy       = decltype(iter::range(0_i32, 4_i32).step_by(2_usize));
    using Chain        = decltype(iter::range(0_i32, 2_i32).chain(iter::range(2_i32, 4_i32)));
    using Copied       = decltype(rstd::mtp::declval<Vec<i32>&>().iter().copied());
    using Inspect      = decltype(iter::range(0_i32, 4_i32).inspect([](const i32&) {
    }));
    using Fuse         = decltype(iter::from_fn([]() -> Option<i32> {
                              return None();
                                  }).fuse());
    using Peekable     = decltype(iter::range(0_i32, 4_i32).peekable());
    using Rev          = decltype(iter::range(0_i32, 4_i32).rev());
    using Flatten      = decltype(iter::once(iter::range(0_i32, 2_i32)).flatten());
    using PointerItems = decltype(iter::once(static_cast<i32*>(nullptr)));

    static_assert(iter::has_next<Range>);
    static_assert(! iter::has_next<WrongNext>);
    static_assert(! ConstRangeFor<Range>);
    static_assert(! CanCallMemberIntoIter<Range&>);
    static_assert(CanCallMemberIntoIter<Range>);
    static_assert(! CanCallMemberIntoIter<Vec<i32>&>);
    static_assert(CanCallMemberIntoIter<Vec<i32>>);
    static_assert(! CanMap<Range&>);
    static_assert(CanMap<Range>);
    static_assert(! CanCollectVec<Range&>);
    static_assert(CanCollectVec<Range>);
    static_assert(CanByRef<Range&>);
    static_assert(! CanByRef<Range>);
    static_assert(! rstd::mtp::copy<iter::IteratorLoop<Range>>);
    static_assert(rstd::Impled<Range, iter::DoubleEndedIterator>);
    static_assert(rstd::Impled<Range, iter::ExactSizeIterator>);
    static_assert(rstd::Impled<Range, iter::FusedIterator>);
    static_assert(rstd::Impled<Range, iter::TrustedLen>);
    static_assert(rstd::Impled<Map, iter::DoubleEndedIterator>);
    static_assert(rstd::Impled<Map, iter::ExactSizeIterator>);
    static_assert(rstd::Impled<Map, iter::FusedIterator>);
    static_assert(rstd::Impled<Map, iter::TrustedLen>);
    static_assert(rstd::Impled<Filter, iter::DoubleEndedIterator>);
    static_assert(! rstd::Impled<Filter, iter::ExactSizeIterator>);
    static_assert(rstd::Impled<Filter, iter::FusedIterator>);
    static_assert(! rstd::Impled<Filter, iter::TrustedLen>);
    static_assert(rstd::Impled<Take, iter::ExactSizeIterator>);
    static_assert(rstd::Impled<Take, iter::TrustedLen>);
    static_assert(rstd::Impled<Enumerate, iter::DoubleEndedIterator>);
    static_assert(rstd::Impled<Enumerate, iter::ExactSizeIterator>);
    static_assert(rstd::Impled<Enumerate, iter::TrustedLen>);
    static_assert(rstd::Impled<Zip, iter::DoubleEndedIterator>);
    static_assert(rstd::Impled<Zip, iter::ExactSizeIterator>);
    static_assert(rstd::Impled<Zip, iter::TrustedLen>);
    static_assert(rstd::Impled<Skip, iter::DoubleEndedIterator>);
    static_assert(rstd::Impled<Skip, iter::ExactSizeIterator>);
    static_assert(! rstd::Impled<Skip, iter::TrustedLen>);
    static_assert(rstd::Impled<StepBy, iter::DoubleEndedIterator>);
    static_assert(rstd::Impled<StepBy, iter::ExactSizeIterator>);
    static_assert(! rstd::Impled<StepBy, iter::TrustedLen>);
    static_assert(rstd::Impled<Chain, iter::DoubleEndedIterator>);
    static_assert(! rstd::Impled<Chain, iter::ExactSizeIterator>);
    static_assert(rstd::Impled<Chain, iter::TrustedLen>);
    static_assert(rstd::Impled<Copied, iter::DoubleEndedIterator>);
    static_assert(! CanCopyItems<PointerItems>);
    static_assert(! CanCloneItems<PointerItems>);
    static_assert(rstd::Impled<Copied, iter::ExactSizeIterator>);
    static_assert(rstd::Impled<Copied, iter::TrustedLen>);
    static_assert(rstd::Impled<Inspect, iter::DoubleEndedIterator>);
    static_assert(rstd::Impled<Fuse, iter::FusedIterator>);
    static_assert(rstd::Impled<Peekable, iter::TrustedLen>);
    static_assert(rstd::Impled<Rev, iter::DoubleEndedIterator>);
    static_assert(rstd::Impled<Rev, iter::TrustedLen>);
    static_assert(rstd::Impled<Flatten, iter::DoubleEndedIterator>);
    static_assert(rstd::Impled<Flatten, iter::FusedIterator>);
    static_assert(! rstd::Impled<Flatten, iter::ExactSizeIterator>);
    static_assert(! rstd::Impled<Flatten, iter::TrustedLen>);
    static_assert(! rstd::Impled<FromFn, iter::FusedIterator>);

    static_assert(CanIntoIter<Range>);
    static_assert(! CanIntoIter<Range&>);
    static_assert(! CanFlatten<decltype(iter::once(MemberOnlyIntoIterable()))>);
    static_assert(! CanRev<FromFn>);
    static_assert(! CanAdvanceBack<FromFn>);
}

TEST(Iter, SizeHintsTrackPartialConsumption) {
    auto expect_exact = [](const iter::SizeHint& hint, usize expected) {
        EXPECT_EQ(hint.template get<0>(), expected);
        EXPECT_EQ(hint.template get<1>(), Some(expected));
    };

    auto take = iter::range(0_i32, 5_i32).take(3_usize);
    expect_exact(take.size_hint(), 3_usize);
    (void)take.next();
    expect_exact(take.size_hint(), 2_usize);

    auto skip = iter::range(0_i32, 5_i32).skip(2_usize);
    expect_exact(skip.size_hint(), 3_usize);
    (void)skip.next();
    expect_exact(skip.size_hint(), 2_usize);

    auto zip = iter::range(0_i32, 3_i32).zip(iter::range(0_i32, 5_i32));
    expect_exact(zip.size_hint(), 3_usize);
    (void)zip.next();
    expect_exact(zip.size_hint(), 2_usize);

    auto step = iter::range(0_i32, 10_i32).step_by(3_usize);
    expect_exact(step.size_hint(), 4_usize);
    (void)step.next();
    expect_exact(step.size_hint(), 3_usize);

    auto filter = iter::range(0_i32, 5_i32).filter([](const i32& value) {
        return value % 2_i32 == i32();
    });
    EXPECT_EQ(filter.size_hint().template get<0>(), usize());
    EXPECT_EQ(filter.size_hint().template get<1>(), Some(5_usize));
    (void)filter.next();
    EXPECT_EQ(filter.size_hint().template get<1>(), Some(4_usize));

    auto interspersed = iter::range(0_i32, 3_i32).intersperse(9_i32);
    expect_exact(interspersed.size_hint(), 5_usize);
    (void)interspersed.next();
    expect_exact(interspersed.size_hint(), 4_usize);
}

TEST(Iter, NonFusedAdaptersRetainRustResumeSemantics) {
    auto take_while = NonFused {}.take_while([](const i32&) {
        return true;
    });
    static_assert(! rstd::Impled<decltype(take_while), iter::FusedIterator>);
    EXPECT_TRUE(take_while.next().is_none());
    EXPECT_EQ(take_while.next(), Some(7_i32));

    auto peekable = NonFused {}.peekable();
    EXPECT_EQ(peekable.peek(), nullptr);
    EXPECT_TRUE(peekable.next().is_none());
    EXPECT_EQ(peekable.next(), Some(7_i32));

    auto interspersed = NonFused {}.intersperse(9_i32);
    static_assert(! rstd::Impled<decltype(interspersed), iter::FusedIterator>);
    EXPECT_TRUE(interspersed.next().is_none());
    EXPECT_TRUE(interspersed.next().is_none());

    auto flattened = NonFused {}
                         .map([](i32 value) {
                             return iter::once(value);
                         })
                         .flatten();
    EXPECT_TRUE(flattened.next().is_none());
    EXPECT_TRUE(flattened.next().is_none());

    auto cycle = NonFused {}.cycle();
    static_assert(rstd::Impled<decltype(cycle), iter::FusedIterator>);
    EXPECT_TRUE(cycle.next().is_none());
    EXPECT_EQ(cycle.next(), Some(7_i32));

    auto cleared_front = NonFusedDoubleEnded {}.chain(iter::once(1_i32));
    EXPECT_EQ(cleared_front.next(), Some(1_i32));
    EXPECT_TRUE(cleared_front.next_back().is_none());
    EXPECT_EQ(cleared_front.size_hint(), iter::SizeHint(usize(), Some(usize())));

    auto cleared_back = iter::once(1_i32).chain(NonFusedDoubleEnded {});
    EXPECT_EQ(cleared_back.next_back(), Some(1_i32));
    EXPECT_TRUE(cleared_back.next().is_none());
    EXPECT_EQ(cleared_back.size_hint(), iter::SizeHint(usize(), Some(usize())));
}

static_assert([] {
    auto sum = i32();
    for (auto value : iter::range(0_i32, 4_i32)) sum += value;
    return sum == 6_i32;
}());

TEST(Iter, DoubleEndedAdaptersPreserveMixedFrontBackState) {
    auto filtered = iter::range(0_i32, 8_i32).filter([](const i32& value) {
        return value % 2_i32 == i32();
    });
    EXPECT_EQ(filtered.next(), Some(0_i32));
    EXPECT_EQ(filtered.next_back(), Some(6_i32));
    EXPECT_EQ(filtered.next_back(), Some(4_i32));
    EXPECT_EQ(filtered.next(), Some(2_i32));
    EXPECT_TRUE(filtered.next().is_none());

    auto zipped = iter::range(0_i32, 5_i32).zip(iter::range(10_i32, 13_i32));
    EXPECT_EQ(zipped.next_back(), Some(rstd::tuple<i32, i32>(2_i32, 12_i32)));
    EXPECT_EQ(zipped.next(), Some(rstd::tuple<i32, i32>(0_i32, 10_i32)));
    EXPECT_EQ(zipped.len(), 1_usize);

    auto taken = iter::range(0_i32, 8_i32).take(5_usize);
    EXPECT_EQ(taken.next(), Some(0_i32));
    EXPECT_EQ(taken.next_back(), Some(4_i32));
    EXPECT_EQ(taken.len(), 3_usize);

    auto skipped = iter::range(0_i32, 8_i32).skip(3_usize);
    EXPECT_EQ(skipped.next_back(), Some(7_i32));
    EXPECT_EQ(skipped.next(), Some(3_i32));
    EXPECT_EQ(skipped.len(), 3_usize);

    auto stepped = iter::range(0_i32, 10_i32).step_by(3_usize);
    EXPECT_EQ(stepped.next(), Some(0_i32));
    EXPECT_EQ(stepped.next_back(), Some(9_i32));
    EXPECT_EQ(stepped.next_back(), Some(6_i32));
    EXPECT_EQ(stepped.next(), Some(3_i32));
    EXPECT_TRUE(stepped.next().is_none());

    auto chained = iter::range(0_i32, 2_i32).chain(iter::range(10_i32, 12_i32));
    EXPECT_EQ(chained.next(), Some(0_i32));
    EXPECT_EQ(chained.next_back(), Some(11_i32));
    EXPECT_EQ(chained.next_back(), Some(10_i32));
    EXPECT_EQ(chained.next(), Some(1_i32));
}

TEST(Iter, PeekableAndFuseKeepTheirStateContracts) {
    auto peekable = iter::range(0_i32, 3_i32).peekable();
    EXPECT_EQ(peekable.len(), 3_usize);
    ASSERT_NE(peekable.peek(), nullptr);
    EXPECT_EQ(peekable.len(), 3_usize);
    EXPECT_EQ(peekable.next_back(), Some(2_i32));
    EXPECT_EQ(peekable.next(), Some(0_i32));
    EXPECT_EQ(peekable.next_back(), Some(1_i32));
    EXPECT_TRUE(peekable.next().is_none());

    auto non_fused = NonFused {};
    EXPECT_TRUE(non_fused.next().is_none());
    EXPECT_EQ(non_fused.next(), Some(7_i32));

    auto fused = NonFused {}.fuse();
    static_assert(rstd::Impled<decltype(fused), iter::FusedIterator>);
    EXPECT_TRUE(fused.next().is_none());
    EXPECT_TRUE(fused.next().is_none());
}

TEST(Iter, StepByRejectsZero) {
    EXPECT_DEATH((void)iter::range(0_i32, 4_i32).step_by(usize()), "step_by called with step 0");
}

TEST(Iter, TakeSkipStepBy) {
    auto a = iter::range(0_i32, 100_i32).take(3_usize).collect<Vec<i32>>();
    ASSERT_EQ(a.len(), 3_usize);
    EXPECT_EQ(a[2_usize], 2_i32);

    auto b = iter::range(0_i32, 5_i32).skip(2_usize).collect<Vec<i32>>();
    ASSERT_EQ(b.len(), 3_usize);
    EXPECT_EQ(b[0_usize], 2_i32);

    auto c = iter::range(0_i32, 10_i32).step_by(3_usize).collect<Vec<i32>>();
    ASSERT_EQ(c.len(), 4_usize); // 0,3,6,9
    EXPECT_EQ(c[1_usize], 3_i32);
}

TEST(Iter, EnumerateZipChain) {
    auto e = iter::range(10_i32, 13_i32).enumerate().collect<Vec<rstd::tuple<usize, i32>>>();
    ASSERT_EQ(e.len(), 3_usize);
    EXPECT_EQ(e[1_usize].get<0>(), 1_usize);
    EXPECT_EQ(e[1_usize].get<1>(), 11_i32);

    auto z = iter::range(0_i32, 3_i32)
                 .zip(iter::range(100_i32, 105_i32))
                 .collect<Vec<rstd::tuple<i32, i32>>>();
    ASSERT_EQ(z.len(), 3_usize);
    EXPECT_EQ(z[2_usize].get<1>(), 102_i32);

    auto c = iter::range(0_i32, 2_i32).chain(iter::range(10_i32, 12_i32)).collect<Vec<i32>>();
    ASSERT_EQ(c.len(), 4_usize);
    EXPECT_EQ(c[2_usize], 10_i32);
}

TEST(Iter, FindAnyAllPosition) {
    EXPECT_TRUE(iter::range(0_i32, 5_i32).any([](const i32& x) {
        return x == 3_i32;
    }));
    EXPECT_FALSE(iter::range(0_i32, 5_i32).all([](const i32& x) {
        return x < 3_i32;
    }));
    auto p = iter::range(0_i32, 5_i32).position([](const i32& x) {
        return x == 2_i32;
    });
    EXPECT_EQ(p, Some(2_usize));
    auto f = iter::range(0_i32, 5_i32).find([](const i32& x) {
        return x > 2_i32;
    });
    EXPECT_EQ(f, Some(3_i32));
}

TEST(Iter, Sources) {
    auto o = iter::once(7_i32).collect<Vec<i32>>();
    ASSERT_EQ(o.len(), 1_usize);
    EXPECT_EQ(o[0_usize], 7_i32);

    auto r = iter::repeat(9_i32).take(3_usize).collect<Vec<i32>>();
    ASSERT_EQ(r.len(), 3_usize);
    EXPECT_EQ(r[2_usize], 9_i32);

    auto em = iter::empty<i32>().collect<Vec<i32>>();
    EXPECT_EQ(em.len(), 0_usize);
}

TEST(Iter, OnceWithIsLazyAndSupportsMoveOnlyClosureState) {
    auto calls = 0;
    auto state = std::make_unique<int>(7);
    auto once  = iter::once_with([state = std::move(state), &calls]() mutable {
        ++calls;
        return MoveOnlyItem(i32(*state));
    });

    EXPECT_EQ(calls, 0);
    EXPECT_EQ(once.len(), 1_usize);
    auto value = once.next();
    ASSERT_TRUE(value.is_some());
    EXPECT_EQ(value->value, 7_i32);
    EXPECT_EQ(calls, 1);
    EXPECT_TRUE(once.next().is_none());
    EXPECT_EQ(calls, 1);

    auto once_callable = iter::once_with(RvalueCallable {});
    auto item          = once_callable.next();
    ASSERT_TRUE(item.is_some());
    EXPECT_EQ(item->value, 11_i32);
}

TEST(Iter, RepeatWithMaintainsMoveOnlyClosureState) {
    auto state  = std::make_unique<int>(2);
    auto values = iter::repeat_with([state = std::move(state)]() mutable {
                      return i32((*state)++);
                  })
                      .take(3_usize)
                      .collect<Vec<i32>>();
    ASSERT_EQ(values.len(), 3_usize);
    EXPECT_EQ(values[0_usize], 2_i32);
    EXPECT_EQ(values[1_usize], 3_i32);
    EXPECT_EQ(values[2_usize], 4_i32);
}

TEST(Iter, SuccessorsStopsPermanentlyAndSupportsMoveOnlyValues) {
    auto calls = 0;
    auto values =
        iter::successors(rstd::Some(MoveOnlyItem(1_i32)), [&calls](const MoveOnlyItem& item) {
            ++calls;
            if (item.value == 3_i32) return rstd::Option<MoveOnlyItem>(rstd::None());
            return rstd::Some(MoveOnlyItem(item.value + 1_i32));
        });

    EXPECT_EQ(values.next()->value, 1_i32);
    EXPECT_EQ(values.next()->value, 2_i32);
    EXPECT_EQ(values.next()->value, 3_i32);
    EXPECT_TRUE(values.next().is_none());
    EXPECT_TRUE(values.next().is_none());
    EXPECT_EQ(calls, 3);
}

TEST(Iter, VecIterCopied) {
    Vec<i32> v;
    v.push(1_i32);
    v.push(2_i32);
    v.push(3_i32);
    auto doubled = v.iter()
                       .copied()
                       .map([](i32 x) {
                           return x * 10_i32;
                       })
                       .collect<Vec<i32>>();
    ASSERT_EQ(doubled.len(), 3_usize);
    EXPECT_EQ(doubled[0_usize], 10_i32);
    EXPECT_EQ(doubled[2_usize], 30_i32);

    // borrow sum
    auto total = i32();
    v.iter().for_each([&](ref<i32> x) {
        total += *x;
    });
    EXPECT_EQ(total, 6_i32);
}

TEST(Iter, VecIntoIter) {
    Vec<i32> v;
    v.push(5_i32);
    v.push(6_i32);
    v.push(7_i32);
    auto out = rstd::move(v)
                   .into_iter()
                   .filter([](const i32& x) {
                       return x != 6_i32;
                   })
                   .collect<Vec<i32>>();
    ASSERT_EQ(out.len(), 2_usize);
    EXPECT_EQ(out[0_usize], 5_i32);
    EXPECT_EQ(out[1_usize], 7_i32);
}

TEST(Iter, RevCycle) {
    auto r = iter::range(0_i32, 5_i32).rev().collect<Vec<i32>>();
    ASSERT_EQ(r.len(), 5_usize);
    EXPECT_EQ(r[0_usize], 4_i32);
    EXPECT_EQ(r[4_usize], 0_i32);

    auto c = iter::range(0_i32, 3_i32).cycle().take(7_usize).collect<Vec<i32>>();
    ASSERT_EQ(c.len(), 7_usize);
    EXPECT_EQ(c[3_usize], 0_i32);
    EXPECT_EQ(c[6_usize], 0_i32);
}

TEST(Iter, CycleSizeHintUsesTheOriginalIterator) {
    auto cycle = iter::range(0_i32, 2_i32).cycle();
    EXPECT_EQ(cycle.size_hint(), iter::SizeHint(usize::MAX, None()));
    EXPECT_EQ(cycle.next(), Some(0_i32));
    EXPECT_EQ(cycle.next(), Some(1_i32));
    EXPECT_EQ(cycle.size_hint(), iter::SizeHint(usize::MAX, None()));

    auto empty = iter::empty<i32>().cycle();
    EXPECT_EQ(empty.size_hint(), iter::SizeHint(usize(), Some(usize())));
}

TEST(Iter, TakeWhileSkipWhile) {
    auto a = iter::range(0_i32, 10_i32)
                 .take_while([](const i32& x) {
                     return x < 5_i32;
                 })
                 .collect<Vec<i32>>();
    ASSERT_EQ(a.len(), 5_usize);
    EXPECT_EQ(a[4_usize], 4_i32);

    auto b = iter::range(0_i32, 10_i32)
                 .skip_while([](const i32& x) {
                     return x < 5_i32;
                 })
                 .collect<Vec<i32>>();
    ASSERT_EQ(b.len(), 5_usize);
    EXPECT_EQ(b[0_usize], 5_i32);
}

TEST(Iter, FilterMapMapWhile) {
    auto a = iter::range(0_i32, 6_i32)
                 .filter_map([](i32 x) -> Option<i32> {
                     if (x % 2_i32 == i32()) return Some(x * 10_i32);
                     return None();
                 })
                 .collect<Vec<i32>>();
    ASSERT_EQ(a.len(), 3_usize); // 0,20,40
    EXPECT_EQ(a[1_usize], 20_i32);

    auto b = iter::range(0_i32, 10_i32)
                 .map_while([](i32 x) -> Option<i32> {
                     if (x < 3_i32) return Some(x);
                     return None();
                 })
                 .collect<Vec<i32>>();
    ASSERT_EQ(b.len(), 3_usize);
    EXPECT_EQ(b[2_usize], 2_i32);
}

TEST(Iter, ScanIntersperse) {
    auto a = iter::range(1_i32, 5_i32)
                 .scan(0_i32,
                       [](i32& st, i32 x) -> Option<i32> {
                           st += x;
                           return Some(st);
                       })
                 .collect<Vec<i32>>();
    ASSERT_EQ(a.len(), 4_usize); // 1,3,6,10
    EXPECT_EQ(a[3_usize], 10_i32);

    auto b = iter::range(1_i32, 4_i32).intersperse(0_i32).collect<Vec<i32>>();
    ASSERT_EQ(b.len(), 5_usize); // 1,0,2,0,3
    EXPECT_EQ(b[1_usize], 0_i32);
    EXPECT_EQ(b[2_usize], 2_i32);
}

TEST(Iter, FlatMapFlatten) {
    auto a = iter::range(0_i32, 4_i32)
                 .flat_map([](i32 x) {
                     return iter::range(i32(), x);
                 })
                 .collect<Vec<i32>>();
    // 0:[],1:[0],2:[0,1],3:[0,1,2] -> 0,0,1,0,1,2
    ASSERT_EQ(a.len(), 6_usize);
    EXPECT_EQ(a[0_usize], 0_i32);
    EXPECT_EQ(a[5_usize], 2_i32);

    Vec<rstd::iter::Range<i32>> vr;
    vr.push(iter::range(0_i32, 2_i32));
    vr.push(iter::range(10_i32, 12_i32));
    auto b = rstd::move(vr).into_iter().flatten().collect<Vec<i32>>();
    ASSERT_EQ(b.len(), 4_usize);
    EXPECT_EQ(b[0_usize], 0_i32);
    EXPECT_EQ(b[2_usize], 10_i32);
}

TEST(Iter, FlattenNestedOwnedBorrowedAndMutableCollections) {
    Vec<Vec<i32>> rows;
    for (auto start : { 0_i32, 10_i32, 20_i32 }) {
        Vec<i32> row;
        row.push(start + i32());
        row.push(start + 1_i32);
        rows.push(rstd::move(row));
    }

    auto borrowed = rows.iter().flatten();
    static_assert(rstd::mtp::same_as<typename decltype(borrowed)::Item, ref<i32>>);
    EXPECT_EQ(borrowed.next().unwrap_unchecked().get(), 0_i32);
    EXPECT_EQ(borrowed.next_back().unwrap_unchecked().get(), 21_i32);

    auto mutable_items = rows.iter_mut().flatten();
    static_assert(rstd::mtp::same_as<typename decltype(mutable_items)::Item, rstd::mut_ref<i32>>);
    for (auto value : mutable_items) *value += 1_i32;
    EXPECT_EQ(rows[0_usize][0_usize], 1_i32);
    EXPECT_EQ(rows[2_usize][0_usize], 21_i32);

    auto owned = rstd::move(rows).into_iter().flatten().collect<Vec<i32>>();
    ASSERT_EQ(owned.len(), 6_usize);
    EXPECT_EQ(owned[0_usize], 1_i32);
    EXPECT_EQ(owned[5_usize], 22_i32);
}

TEST(Iter, FlattenSupportsRepeatedNestingAndEmptyInnerIterators) {
    Vec<Vec<Vec<i32>>> groups;
    groups.push(Vec<Vec<i32>>::make());

    Vec<Vec<i32>> rows;
    rows.push(Vec<i32>::make());
    Vec<i32> values;
    values.push(3_i32);
    values.push(5_i32);
    rows.push(rstd::move(values));
    rows.push(Vec<i32>::make());
    groups.push(rstd::move(rows));

    auto flattened = rstd::move(groups).into_iter().flatten().flatten().collect<Vec<i32>>();
    ASSERT_EQ(flattened.len(), 2_usize);
    EXPECT_EQ(flattened[0_usize], 3_i32);
    EXPECT_EQ(flattened[1_usize], 5_i32);
}

TEST(Iter, FlattenPreservesMoveOnlyItemsAndStateAcrossAdapterMoves) {
    Vec<Vec<MoveOnlyItem>> rows;
    Vec<MoveOnlyItem>      first;
    first.push(MoveOnlyItem(1_i32));
    first.push(MoveOnlyItem(2_i32));
    rows.push(rstd::move(first));
    Vec<MoveOnlyItem> second;
    second.push(MoveOnlyItem(3_i32));
    rows.push(rstd::move(second));

    auto flattened = rstd::move(rows).into_iter().flatten();
    EXPECT_EQ(flattened.next()->value, 1_i32);
    auto moved = rstd::move(flattened);
    EXPECT_EQ(moved.next()->value, 2_i32);
    EXPECT_EQ(moved.next()->value, 3_i32);
    EXPECT_TRUE(moved.next().is_none());
}

TEST(Iter, FlattenSupportsArrayAndBoxedSliceOwners) {
    auto arrays = rstd::array<rstd::array<i32, 2>, 2> { rstd::array<i32, 2> { 1_i32, 2_i32 },
                                                        rstd::array<i32, 2> { 3_i32, 4_i32 } };
    auto array_values = rstd::move(arrays).into_iter().flatten().collect<Vec<i32>>();
    ASSERT_EQ(array_values.len(), 4_usize);
    EXPECT_EQ(array_values[3_usize], 4_i32);

    Vec<Vec<i32>> rows;
    Vec<i32>      first;
    first.push(5_i32);
    rows.push(rstd::move(first));
    Vec<i32> second;
    second.push(7_i32);
    second.push(9_i32);
    rows.push(rstd::move(second));
    auto boxed_values =
        rstd::iter::into_iter(rows.into_boxed_slice()).flatten().collect<Vec<i32>>();
    ASSERT_EQ(boxed_values.len(), 3_usize);
    EXPECT_EQ(boxed_values[0_usize], 5_i32);
    EXPECT_EQ(boxed_values[2_usize], 9_i32);
}

TEST(Iter, FlatMapMatchesMapFlattenAndContinuesAfterBreak) {
    auto flat_map_values = iter::range(1_i32, 4_i32)
                               .flat_map([](i32 value) {
                                   return iter::range(i32(), value);
                               })
                               .collect<Vec<i32>>();
    auto flatten_values  = iter::range(1_i32, 4_i32)
                               .map([](i32 value) {
                                  return iter::range(i32(), value);
                               })
                               .flatten()
                               .collect<Vec<i32>>();
    EXPECT_EQ(flat_map_values, flatten_values);

    auto flat_map = iter::range(1_i32, 4_i32).flat_map([](i32 value) {
        return iter::range(i32(), value);
    });
    auto seen     = usize();
    for (auto value : flat_map) {
        (void)value;
        if (++seen == 2_usize) break;
    }
    EXPECT_EQ(flat_map.next(), Some(1_i32));
}

TEST(Iter, OptionAndResultAreZeroOrOneItemIterators) {
    Vec<Option<i32>> options;
    options.push(Some(2_i32));
    options.push(None());
    options.push(Some(7_i32));
    auto option_values = rstd::move(options).into_iter().flatten().collect<Vec<i32>>();
    ASSERT_EQ(option_values.len(), 2_usize);
    EXPECT_EQ(option_values[0_usize], 2_i32);
    EXPECT_EQ(option_values[1_usize], 7_i32);

    Vec<rstd::Result<i32, i32>> results;
    results.push(rstd::Ok(3_i32));
    results.push(rstd::Err(11_i32));
    results.push(rstd::Ok(5_i32));
    auto result_values = rstd::move(results).into_iter().flatten().collect<Vec<i32>>();
    ASSERT_EQ(result_values.len(), 2_usize);
    EXPECT_EQ(result_values[0_usize], 3_i32);
    EXPECT_EQ(result_values[1_usize], 5_i32);

    auto optional = Some(9_i32);
    auto borrowed = ref<Option<i32>>::from_raw_parts(rstd::addressof(optional));
    auto item     = iter::once(borrowed).flatten().next();
    ASSERT_TRUE(item.is_some());
    EXPECT_EQ(**item, 9_i32);

    auto mutable_borrow = rstd::mut_ref<Option<i32>>::from_raw_parts(rstd::addressof(optional));
    auto mutable_item   = iter::once(mutable_borrow).flatten().next();
    ASSERT_TRUE(mutable_item.is_some());
    **mutable_item = 13_i32;
    EXPECT_EQ(*optional, 13_i32);

    auto byte_optional = Some(rstd::u8(3));
    static_assert(! iter::into_iterable<ref<Option<u8>>>);
    static_assert(! iter::into_iterable<mut_ref<Option<u8>>>);
    auto byte_owned = iter::into_iter(rstd::move(byte_optional));
    static_assert(rstd::mtp::same_as<typename decltype(byte_owned)::Item, u8>);
    EXPECT_EQ(*byte_owned.next(), u8(3));

    auto result = rstd::Result<i32, i32>(rstd::Ok(17_i32));
    auto borrowed_result =
        iter::once(ref<rstd::Result<i32, i32>>::from_raw_parts(rstd::addressof(result))).flatten();
    EXPECT_EQ(**borrowed_result.next(), 17_i32);

    auto byte_result = rstd::Result<rstd::u8, i32>(rstd::Ok(rstd::u8(7)));
    static_assert(! iter::into_iterable<ref<rstd::Result<u8, i32>>>);
    static_assert(! iter::into_iterable<mut_ref<rstd::Result<u8, i32>>>);
    EXPECT_EQ(*iter::into_iter(rstd::move(byte_result)).next(), u8(7));

    auto mutable_result =
        iter::once(rstd::mut_ref<rstd::Result<i32, i32>>::from_raw_parts(rstd::addressof(result)))
            .flatten();
    **mutable_result.next() = 19_i32;
    EXPECT_EQ(*result, 19_i32);

    auto error = rstd::Result<i32, i32>(rstd::Err(23_i32));
    auto borrowed_error =
        iter::once(ref<rstd::Result<i32, i32>>::from_raw_parts(rstd::addressof(error))).flatten();
    EXPECT_TRUE(borrowed_error.next().is_none());
    EXPECT_EQ(error.unwrap_err_unchecked(), 23_i32);
}

TEST(Iter, PeekableInspectFuse) {
    auto p = iter::range(0_i32, 3_i32).peekable();
    ASSERT_NE(p.peek(), nullptr);
    EXPECT_EQ(*p.peek(), 0_i32);
    EXPECT_EQ(p.next(), Some(0_i32));
    EXPECT_EQ(p.next(), Some(1_i32));

    auto seen = i32();
    auto v    = iter::range(0_i32, 3_i32)
                    .inspect([&](const i32& x) {
                     seen += x;
                    })
                    .collect<Vec<i32>>();
    EXPECT_EQ(seen, 3_i32);
    EXPECT_EQ(v.len(), 3_usize);
}

TEST(Iter, ReduceMinByKeyTryFoldEq) {
    EXPECT_EQ(iter::range(1_i32, 5_i32).reduce([](i32 a, i32 b) {
        return a + b;
    }),
              Some(10_i32));

    auto m = iter::range(0_i32, 5_i32).min_by_key([](i32 x) {
        return (x - 2_i32) * (x - 2_i32);
    });
    EXPECT_EQ(m, Some(2_i32));

    auto tf = iter::range(1_i32, 5_i32).try_fold(0_i32, [](i32 a, i32 b) -> Option<i32> {
        return Some(a + b);
    });
    EXPECT_EQ(tf, Some(10_i32));

    EXPECT_TRUE(iter::range(0_i32, 3_i32).eq(iter::range(0_i32, 3_i32)));
    EXPECT_FALSE(iter::range(0_i32, 3_i32).eq(iter::range(0_i32, 4_i32)));
    EXPECT_TRUE(iter::range(0_i32, 3_i32).lt(iter::range(0_i32, 4_i32)));
    EXPECT_TRUE(iter::range(0_i32, 4_i32).gt(iter::range(0_i32, 3_i32)));
    EXPECT_TRUE(iter::range(0_i32, 3_i32).ne(iter::range(1_i32, 4_i32)));
}

TEST(Iter, IntoIteratorBoundariesNormalizeOnce) {
    int  calls {};
    auto chained = iter::range(0_i32, 2_i32)
                       .chain(CountingIntoIterable { &calls, 10_i32, 12_i32 })
                       .collect<Vec<i32>>();
    EXPECT_EQ(calls, 1);
    ASSERT_EQ(chained.len(), 4_usize);
    EXPECT_EQ(chained[0_usize], 0_i32);
    EXPECT_EQ(chained[2_usize], 10_i32);

    auto right = Vec<i32>::make();
    right.push(10_i32);
    right.push(20_i32);
    auto zipped = iter::range(0_i32, 2_i32)
                      .zip(rstd::move(right))
                      .map([](auto values) {
                          return values.template get<0>() + values.template get<1>();
                      })
                      .collect<Vec<i32>>();
    EXPECT_EQ(zipped.as_slice(), (rstd::array<i32, 2> { 10_i32, 21_i32 }.as_slice()));

    EXPECT_TRUE(iter::once(7_i32).eq(Some(7_i32)));
}

TEST(Iter, TryFoldSupportsOptionResultAndControlFlow) {
    auto option =
        iter::range(1_i32, 5_i32).try_fold(0_i32, [](i32 total, i32 value) -> Option<i32> {
            return value == 3_i32 ? None() : Some(total + value);
        });
    EXPECT_TRUE(option.is_none());

    auto result_iterator = iter::range(0_i32, 5_i32);
    auto result =
        result_iterator.try_fold(0_i32, [](i32 total, i32 value) -> rstd::Result<i32, i32> {
            if (value == 2_i32) return rstd::Err(41_i32);
            return rstd::Ok(total + value);
        });
    ASSERT_TRUE(result.is_err());
    EXPECT_EQ(rstd::move(result).unwrap_err(), 41_i32);
    EXPECT_EQ(result_iterator.next(), Some(3_i32));

    i32  referenced_error = 43_i32;
    auto reference_result =
        iter::range(0_i32, 3_i32)
            .try_fold(0_i32, [&referenced_error](i32 total, i32 value) -> rstd::Result<i32, i32&> {
                if (value == 1_i32) return rstd::Err<i32&>(referenced_error);
                return rstd::Ok(total + value);
            });
    ASSERT_TRUE(reference_result.is_err());
    reference_result.unwrap_err() = 47_i32;
    EXPECT_EQ(referenced_error, 47_i32);

    auto flow_iterator = iter::range(0_i32, 5_i32);
    auto flow =
        flow_iterator.try_fold(0_i32, [](i32 total, i32 value) -> rstd::ops::ControlFlow<i32, i32> {
            if (value == 2_i32) return rstd::ops::ControlFlow<i32, i32>::Break(total);
            return rstd::ops::ControlFlow<i32, i32>::Continue(total + value);
        });
    ASSERT_TRUE(flow.is_break());
    EXPECT_EQ(rstd::move(flow).break_value_unchecked(), 1_i32);
    EXPECT_EQ(flow_iterator.next(), Some(3_i32));

    auto for_each_iterator = iter::range(0_i32, 5_i32);
    auto for_each = for_each_iterator.try_for_each([](i32 value) -> rstd::Result<rstd::empty, i32> {
        if (value == 1_i32) return rstd::Err(19_i32);
        return rstd::Ok(rstd::empty {});
    });
    ASSERT_TRUE(for_each.is_err());
    EXPECT_EQ(rstd::move(for_each).unwrap_err(), 19_i32);
    EXPECT_EQ(for_each_iterator.next(), Some(2_i32));

    auto move_only = iter::once(2_i32).try_fold(
        MoveOnlyItem(3_i32), [](MoveOnlyItem total, i32 value) -> Option<MoveOnlyItem> {
            total.value += value;
            return Some(rstd::move(total));
        });
    ASSERT_TRUE(move_only.is_some());
    EXPECT_EQ(move_only->value, 5_i32);

    auto move_only_break = iter::once(7_i32).try_fold(
        i32(), [](i32, i32 value) -> rstd::ops::ControlFlow<MoveOnlyItem, i32> {
            return rstd::ops::ControlFlow<MoveOnlyItem, i32>::Break(MoveOnlyItem(value));
        });
    ASSERT_TRUE(move_only_break.is_break());
    EXPECT_EQ(rstd::move(move_only_break).break_value_unchecked().value, 7_i32);
}

TEST(Iter, AdapterDriversMatchNextOrderAndRemainder) {
    int  mapped {};
    int  filtered {};
    int  inspected {};
    int  folded {};
    auto pipeline = iter::range(0_i32, 6_i32)
                        .map([&mapped](i32 value) {
                            ++mapped;
                            return value + 1_i32;
                        })
                        .filter([&filtered](const i32& value) {
                            ++filtered;
                            return value % 2_i32 == i32();
                        })
                        .inspect([&inspected](const i32&) {
                            ++inspected;
                        })
                        .chain(iter::once(8_i32));
    auto stopped =
        pipeline.try_fold(0_i32, [&folded](i32 total, i32 value) -> rstd::Result<i32, i32> {
            ++folded;
            if (value == 4_i32) return rstd::Err(37_i32);
            return rstd::Ok(total + value);
        });
    ASSERT_TRUE(stopped.is_err());
    EXPECT_EQ(rstd::move(stopped).unwrap_err(), 37_i32);
    EXPECT_EQ(mapped, 4);
    EXPECT_EQ(filtered, 4);
    EXPECT_EQ(inspected, 2);
    EXPECT_EQ(folded, 2);
    EXPECT_EQ(pipeline.next(), Some(6_i32));
    EXPECT_EQ(pipeline.next(), Some(8_i32));

    auto total = iter::range(0_i32, 3_i32)
                     .map([](i32 value) {
                         return value + 1_i32;
                     })
                     .chain(iter::range(4_i32, 6_i32))
                     .fold(0_i32, [](i32 sum, i32 value) {
                         return sum + value;
                     });
    EXPECT_EQ(total, 15_i32);
}

TEST(Iter, PartialConsumersPreserveRemainder) {
    auto all = iter::range(0_i32, 5_i32);
    EXPECT_FALSE(all.all([](i32 value) {
        return value < 2_i32;
    }));
    EXPECT_EQ(all.next(), Some(3_i32));

    auto any = iter::range(0_i32, 5_i32);
    EXPECT_TRUE(any.any([](i32 value) {
        return value == 1_i32;
    }));
    EXPECT_EQ(any.next(), Some(2_i32));

    auto found = iter::range(0_i32, 5_i32);
    EXPECT_EQ(found.find([](const i32& value) {
        return value == 2_i32;
    }),
              Some(2_i32));
    EXPECT_EQ(found.next(), Some(3_i32));
}

TEST(Iter, DoubleEndedProvidedMethodsPreserveOrderAndRemainder) {
    auto advanced = iter::range(0_i32, 5_i32);
    EXPECT_TRUE(advanced.advance_back_by(2_usize).is_ok());
    EXPECT_EQ(advanced.next_back(), Some(2_i32));
    auto not_advanced = advanced.advance_back_by(5_usize);
    ASSERT_TRUE(not_advanced.is_err());
    EXPECT_EQ(rstd::move(not_advanced).unwrap_err().get(), 3_usize);

    auto reverse_fold = iter::range(0_i32, 5_i32);
    auto folded = reverse_fold.try_rfold(0_i32, [](i32 total, i32 value) -> rstd::Result<i32, i32> {
        if (value == 2_i32) return rstd::Err(29_i32);
        return rstd::Ok(total * 10_i32 + value);
    });
    ASSERT_TRUE(folded.is_err());
    EXPECT_EQ(rstd::move(folded).unwrap_err(), 29_i32);
    EXPECT_EQ(reverse_fold.next_back(), Some(1_i32));

    EXPECT_EQ(iter::range(1_i32, 4_i32)
                  .rfold(0_i32,
                         [](i32 total, i32 value) {
                             return total * 10_i32 + value;
                         }),
              321_i32);

    auto found = iter::range(0_i32, 5_i32);
    EXPECT_EQ(found.rfind([](const i32& value) {
        return value == 2_i32;
    }),
              Some(2_i32));
    EXPECT_EQ(found.next_back(), Some(1_i32));

    auto exact = iter::range(0_i32, 2_i32);
    EXPECT_FALSE(exact.is_empty());
    EXPECT_EQ(exact.next(), Some(0_i32));
    EXPECT_FALSE(exact.is_empty());
    EXPECT_EQ(exact.next_back(), Some(1_i32));
    EXPECT_TRUE(exact.is_empty());
}

TEST(Iter, ExtendAndFromIteratorOwnCollectionConstruction) {
    auto values = Vec<i32>::make();
    values.push(9_i32);
    iter::extend(values, iter::range(0_i32, 3_i32));
    EXPECT_EQ(values.as_slice(), (rstd::array<i32, 4> { 9_i32, 0_i32, 1_i32, 2_i32 }.as_slice()));

    auto collected = iter::from_iter<Vec<i32>>(Some(7_i32));
    EXPECT_EQ(collected.as_slice(), (rstd::array<i32, 1> { 7_i32 }.as_slice()));

    auto partitioned = iter::range(0_i32, 5_i32).partition<ExtendOnly>([](const i32& value) {
        return value % 2_i32 == i32();
    });
    EXPECT_EQ(partitioned.template get<0>().values.as_slice(),
              (rstd::array<i32, 3> { 0_i32, 2_i32, 4_i32 }.as_slice()));
    EXPECT_EQ(partitioned.template get<1>().values.as_slice(),
              (rstd::array<i32, 2> { 1_i32, 3_i32 }.as_slice()));

    auto unzipped = iter::range(0_i32, 3_i32)
                        .map([](i32 value) {
                            return rstd::tuple<i32, i32>(value, value + 10_i32);
                        })
                        .unzip<ExtendOnly, ExtendOnly>();
    EXPECT_EQ(unzipped.template get<0>().values.as_slice(),
              (rstd::array<i32, 3> { 0_i32, 1_i32, 2_i32 }.as_slice()));
    EXPECT_EQ(unzipped.template get<1>().values.as_slice(),
              (rstd::array<i32, 3> { 10_i32, 11_i32, 12_i32 }.as_slice()));
}

TEST(Iter, VecClonedDoubleEnded) {
    Vec<i32> v;
    v.push(1_i32);
    v.push(2_i32);
    v.push(3_i32);
    auto cl = v.iter().cloned().collect<Vec<i32>>();
    ASSERT_EQ(cl.len(), 3_usize);
    EXPECT_EQ(cl[1_usize], 2_i32);

    // DoubleEndedIterator on SliceIter via trait
    auto it   = v.iter();
    auto back = rstd::as<iter::DoubleEndedIterator>(it).next_back();
    ASSERT_TRUE(back.is_some());
    EXPECT_EQ(**back, 3_i32);
}

TEST(Iter, SliceArray) {
    i32  arr[4] = { 10_i32, 20_i32, 30_i32, 40_i32 };
    auto s      = iter::from_array(arr).copied().collect<Vec<i32>>();
    ASSERT_EQ(s.len(), 4_usize);
    EXPECT_EQ(s[2_usize], 30_i32);

    iter::from_array_mut(arr).for_each([](rstd::mut_ref<i32> x) {
        *x += 1_i32;
    });
    EXPECT_EQ(arr[0], 11_i32);
    EXPECT_EQ(arr[3], 41_i32);
}

TEST(Iter, MinByMaxBy) {
    auto cmp = [](const i32& a, const i32& b) {
        return a <=> b;
    };
    EXPECT_EQ(iter::range(0_i32, 5_i32).min_by(cmp), Some(0_i32));
    EXPECT_EQ(iter::range(0_i32, 5_i32).max_by(cmp), Some(4_i32));
}

TEST(Iter, RpositionNthBackAdvanceBy) {
    auto p = iter::range(0_i32, 5_i32).rposition([](const i32& x) {
        return x < 3_i32;
    });
    EXPECT_EQ(p, Some(2_usize)); // last element < 3 is value 2 at index 2

    EXPECT_EQ(iter::range(0_i32, 5_i32).nth_back(0_usize), Some(4_i32));
    EXPECT_EQ(iter::range(0_i32, 5_i32).nth_back(1_usize), Some(3_i32));

    auto it = iter::range(0_i32, 5_i32);
    EXPECT_TRUE(it.advance_by(2_usize).is_ok());
    EXPECT_EQ(it.next(), Some(2_i32));
    auto remaining = it.advance_by(100_usize);
    ASSERT_TRUE(remaining.is_err());
    EXPECT_EQ(rstd::move(remaining).unwrap_err().get(), 98_usize);
}

TEST(Iter, IsSorted) {
    EXPECT_TRUE(iter::range(0_i32, 5_i32).is_sorted());

    Vec<i32> v;
    v.push(3_i32);
    v.push(1_i32);
    v.push(2_i32);
    EXPECT_FALSE(v.iter().copied().is_sorted());

    EXPECT_TRUE(iter::range(0_i32, 5_i32).is_sorted_by_key([](i32 x) {
        return x;
    }));
    EXPECT_FALSE(iter::range(0_i32, 5_i32).is_sorted_by_key([](i32 x) {
        return -x;
    }));
}

TEST(Iter, PartitionUnzip) {
    auto pr = iter::range(0_i32, 6_i32).partition<Vec<i32>>([](const i32& x) {
        return x % 2_i32 == i32();
    });
    ASSERT_EQ(pr.get<0>().len(), 3_usize); // evens
    ASSERT_EQ(pr.get<1>().len(), 3_usize); // odds
    EXPECT_EQ(pr.get<0>()[1_usize], 2_i32);
    EXPECT_EQ(pr.get<1>()[0_usize], 1_i32);

    auto uz = iter::range(0_i32, 3_i32)
                  .map([](i32 x) {
                      return rstd::tuple<i32, i32>(x, x * x);
                  })
                  .unzip<Vec<i32>, Vec<i32>>();
    ASSERT_EQ(uz.get<0>().len(), 3_usize);
    ASSERT_EQ(uz.get<1>().len(), 3_usize);
    EXPECT_EQ(uz.get<0>()[2_usize], 2_i32);
    EXPECT_EQ(uz.get<1>()[2_usize], 4_i32);
}

TEST(Iter, ByRef) {
    auto it        = iter::range(0_i32, 10_i32);
    auto first_two = it.by_ref().take(2_usize).collect<Vec<i32>>();
    ASSERT_EQ(first_two.len(), 2_usize);
    EXPECT_EQ(first_two[0_usize], 0_i32);
    EXPECT_EQ(first_two[1_usize], 1_i32);

    auto rest = rstd::move(it).collect<Vec<i32>>(); // continues from where by_ref left off
    ASSERT_EQ(rest.len(), 8_usize);
    EXPECT_EQ(rest[0_usize], 2_i32);
    EXPECT_EQ(rest[7_usize], 9_i32);
}

TEST(Iter, StringCharsBytes) {
    auto s   = String::make("abc"_str);
    auto cnt = s->chars().count();
    EXPECT_EQ(cnt, 3_usize);

    auto sum = s->bytes()
                   .map([](u8 b) {
                       return rstd::convert::into<i32>(b);
                   })
                   .sum();
    EXPECT_EQ(sum, 294_i32);

    auto text  = String::make("hi"_str);
    auto bytes = text->bytes().collect<Vec<u8>>();
    auto upper = String::from_utf8(rstd::move(bytes)).unwrap();
    EXPECT_EQ(upper.len(), 2_usize);
}
