#include <rstd/test/gtest.hpp>

import rstd.core;
import rstd.alloc;
import rstd.tests.derive.fixture;

namespace comparison_tests
{
using namespace rstd::prelude;
using Key = derive_fixture::ExportedKey;

namespace
{
struct [[pmacro::derive("rstd::PartialEq", "rstd::Eq", "rstd::Hash")]] LocalKey {
    i32 id;
};
static_assert(
    rstd::Impled<LocalKey, rstd::cmp::PartialEq<LocalKey>, rstd::cmp::Eq, rstd::hash::Hash>);
static_assert(LocalKey { i32(1) } != LocalKey { i32(2) });
} // namespace

template<typename T>
auto digest(const T& value) -> u64 {
    rstd::hash::DefaultHasher state;
    rstd::hash::hash_into(value, state);
    return state.finish();
}

struct [[pmacro::derive("rstd::PartialEq", "rstd::PartialOrd")]] Measurement {
    f64 value;
    i32 sequence;
};

struct [[pmacro::derive("rstd::PartialEq", "rstd::Eq", "rstd::Hash")]] Role {
    rstd::any::TypeId type;
    Option<u64>       instance;
};

TEST(DeriveComparison, OptionalInstanceAndTypeIdAreHashKeys) {
    using rstd::any::TypeId;
    const auto first = Role { TypeId::of<int>(), Some(u64()) };
    const auto alias = Role { TypeId::of<const int&>(), Some(u64()) };
    const auto other = Role { TypeId::of<unsigned>(), Some(u64()) };
    const auto empty = Role { TypeId::of<int>(), None() };
    static_assert(! rstd::Impled<Option<f64>, rstd::hash::Hash>);
    EXPECT_EQ(digest(first), digest(alias));
    auto map = ::alloc::collections::HashMap<Role, int>::make();
    map.insert(first, 1);
    map.insert(other, 2);
    map.insert(empty, 3);
    EXPECT_EQ(**map.get(alias), 1);
    EXPECT_EQ(**map.get(other), 2);
    EXPECT_EQ(**map.get(empty), 3);
}

struct [[pmacro::derive("rstd::PartialEq",
                        "rstd::Eq",
                        "rstd::PartialOrd",
                        "rstd::Ord",
                        "rstd::Hash")]] Compound {
    Key key;
    i32 sequence;
};

enum class [[pmacro::derive("rstd::PartialEq",
                            "rstd::Eq",
                            "rstd::PartialOrd",
                            "rstd::Ord",
                            "rstd::Hash")]] Level : signed char
{
    High  = 8,
    Low   = -1,
    Alias = -1,
};

struct Cache {
    int value;
};

[[pmacro::invoke("rstd::Enum",
                 [[derive(PartialEq, Eq, PartialOrd, Ord, Hash)]] enum Event {
                     Missing,
                     Tuple(i32, Key),
                     Named { id: i32, [[cmp(skip)]] cache: Cache },
                 })]];

[[pmacro::invoke("rstd::Enum",
                 template<class T>
                 [[derive(PartialEq, Eq, PartialOrd, Ord, Hash)]] enum Reading {
                     Missing,
                     Value(T),
                 })]];

template<typename T>
concept OrderedKey = rstd::Impled<T,
                                  rstd::cmp::PartialEq<T>,
                                  rstd::cmp::Eq,
                                  rstd::cmp::PartialOrd<T>,
                                  rstd::cmp::Ord,
                                  rstd::hash::Hash>;
static_assert(OrderedKey<Key> && OrderedKey<Compound> && OrderedKey<Level> && OrderedKey<Event>);
static_assert(OrderedKey<Reading<i32>>);
static_assert(! rstd::Impled<Reading<f64>, rstd::cmp::Eq>);
static_assert(! rstd::Impled<Reading<f64>, rstd::cmp::Ord>);
static_assert(! rstd::Impled<Reading<f64>, rstd::hash::Hash>);
static_assert(! rstd::cmp::EqualityComparable<Reading<Cache>>);
static_assert(! rstd::Impled<Measurement, rstd::cmp::Eq>);
static_assert(! rstd::Impled<Measurement, rstd::cmp::Ord>);
static_assert(rstd::mtp::same_as<decltype(Key {} <=> Key {}), rstd::strong_ordering>);
static_assert(
    rstd::mtp::same_as<decltype(Measurement {} <=> Measurement {}), rstd::partial_ordering>);
static_assert(Key { i32(1), f64(1) } == Key { i32(1), f64(9) });
static_assert(Compound { Key {}, i32(3) } < Compound { Key {}, i32(4) });
static_assert(rstd::cmp::compare(Level::Low, Level::High) < 0);

TEST(DeriveComparison, ExportedKeySkipsSameFieldsForEqualityOrderAndHash) {
    const auto left  = Key { i32(7), f64::NAN_ };
    const auto right = Key { i32(7), f64(4) };
    EXPECT_TRUE(left == right);
    EXPECT_TRUE(! (left != right));
    EXPECT_TRUE((left <=> right) == 0);
    EXPECT_EQ(digest(left), digest(right));
    EXPECT_EQ(digest(Level::Low), digest(Level::Alias));
    EXPECT_TRUE(rstd::cmp::eq(Level::Low, Level::Alias));
    const auto a = Compound { left, i32(2) };
    const auto b = Compound { right, i32(3) };
    EXPECT_TRUE(a != b);
    EXPECT_TRUE(a < b);
    EXPECT_TRUE(b > a);
}

TEST(DeriveComparison, UnorderedStopsBeforeTheNextField) {
    const auto first  = Measurement { f64::NAN_, i32(1) };
    const auto second = Measurement { f64(1), i32(2) };
    EXPECT_TRUE(first != first);
    EXPECT_TRUE((first <=> second) == rstd::partial_ordering::unordered);
    EXPECT_TRUE(! (first < second));
    const auto value = Reading<f64>::Value(f64::NAN_);
    EXPECT_TRUE(value != value);
    EXPECT_TRUE((value <=> value) == rstd::partial_ordering::unordered);
}

TEST(DeriveComparison, VariantIndexPrecedesPayloadAndFieldOrder) {
    const auto tuple = Event::Tuple(i32(4), Key { i32(1), f64(2) });
    const auto later = Event::Tuple(i32(4), Key { i32(2), f64(0) });
    const auto named = Event::Named(i32(0), Cache { 1 });
    const auto other = Event::Named(i32(0), Cache { 2 });
    EXPECT_TRUE(Event::Missing() == Event::Missing());
    EXPECT_TRUE(Event::Missing() < tuple);
    EXPECT_TRUE(tuple < later);
    EXPECT_TRUE(later < named);
    EXPECT_TRUE(named == other);
    EXPECT_TRUE(rstd::cmp::compare(named, other) == 0);
    EXPECT_EQ(digest(named), digest(other));
}
} // namespace comparison_tests
