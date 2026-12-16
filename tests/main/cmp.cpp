#include <rstd/macro.hpp>
#include <rstd/test/gtest.hpp>

import rstd;
import rstd.json;
import rstd.toml;

namespace comparisons
{
using namespace rstd;
using namespace rstd::literals;
using rstd::string::String;

struct Native {
    USE_TRAIT(Native)
    int            value;
    constexpr auto operator<=>(const Native&) const = default;
};

struct ThreeWayOnly {
    int            value;
    constexpr auto operator<=>(const ThreeWayOnly& other) const noexcept {
        return value <=> other.value;
    }
};

struct ById {
    int            value;
    constexpr auto operator<=>(const ById&) const = default;
};

struct MarkerOnly {};
struct MissingEq {};
struct MissingOrder {};
struct TraitOnly {
    int value;
};

struct Reading {
    USE_TRAIT(Reading)
    RSTD_PARTIAL_EQ()
    RSTD_PARTIAL_ORD()
    int value;
};

struct Inline : DefaultInClass<Inline, cmp::PartialEq<Inline>>,
                DefaultInClass<Inline, cmp::PartialOrd<Inline>> {
    int value;
    constexpr explicit Inline(int value): value(value) {}
    constexpr auto eq(const Inline& rhs) const noexcept -> bool { return value == rhs.value; }
    constexpr auto partial_cmp(const Inline& rhs) const noexcept -> partial_ordering {
        return value <=> rhs.value;
    }
};
struct Weak {
    int            value;
    constexpr auto operator==(const Weak&) const noexcept -> bool = default;
    constexpr auto operator<=>(const Weak& other) const noexcept -> weak_ordering {
        return value <=> other.value;
    }
};
} // namespace comparisons

namespace rstd
{
template<>
struct Impl<cmp::PartialEq<comparisons::ById>, comparisons::ById>
    : cmp::PartialEqFromOperator<comparisons::ById> {};
template<>
struct Impl<cmp::Eq, comparisons::ById> {};
template<>
struct Impl<cmp::PartialOrd<comparisons::ById>, comparisons::ById>
    : cmp::PartialOrdFromOperator<comparisons::ById> {};
template<>
struct Impl<cmp::Ord, comparisons::ById> : cmp::OrdFromOperator<comparisons::ById> {};

template<>
struct Impl<cmp::Eq, comparisons::MarkerOnly> {};

template<>
struct Impl<cmp::PartialOrd<comparisons::MissingEq>, comparisons::MissingEq>
    : DefaultInImpl<cmp::PartialOrd<comparisons::MissingEq>, comparisons::MissingEq> {
    auto partial_cmp(const comparisons::MissingEq&) const noexcept -> partial_ordering {
        return partial_ordering::equivalent;
    }
};

template<>
struct Impl<cmp::PartialEq<comparisons::MissingOrder>, comparisons::MissingOrder>
    : DefaultInImpl<cmp::PartialEq<comparisons::MissingOrder>, comparisons::MissingOrder> {
    auto eq(const comparisons::MissingOrder&) const noexcept -> bool { return true; }
};
template<>
struct Impl<cmp::Eq, comparisons::MissingOrder> {};
template<>
struct Impl<cmp::Ord, comparisons::MissingOrder> : ImplBase<comparisons::MissingOrder> {
    auto cmp(const comparisons::MissingOrder&) const noexcept -> strong_ordering {
        return strong_ordering::equal;
    }
};

template<>
struct Impl<cmp::PartialEq<comparisons::TraitOnly>, comparisons::TraitOnly>
    : DefaultInImpl<cmp::PartialEq<comparisons::TraitOnly>, comparisons::TraitOnly> {
    constexpr auto eq(const comparisons::TraitOnly& other) const noexcept -> bool {
        return self().value == other.value;
    }
};
template<>
struct Impl<cmp::Eq, comparisons::TraitOnly> {};
template<>
struct Impl<cmp::PartialOrd<comparisons::TraitOnly>, comparisons::TraitOnly>
    : DefaultInImpl<cmp::PartialOrd<comparisons::TraitOnly>, comparisons::TraitOnly> {
    constexpr auto partial_cmp(const comparisons::TraitOnly& other) const noexcept
        -> partial_ordering {
        return self().value <=> other.value;
    }
};
template<>
struct Impl<cmp::Ord, comparisons::TraitOnly> : ImplBase<comparisons::TraitOnly> {
    constexpr auto cmp(const comparisons::TraitOnly& other) const noexcept -> strong_ordering {
        return self().value <=> other.value;
    }
};

template<>
struct Impl<cmp::PartialEq<int>, comparisons::Reading>
    : DefaultInImpl<cmp::PartialEq<int>, comparisons::Reading> {
    constexpr auto eq(const int& other) const noexcept -> bool { return self().value == other; }
};
template<>
struct Impl<cmp::PartialOrd<int>, comparisons::Reading>
    : DefaultInImpl<cmp::PartialOrd<int>, comparisons::Reading> {
    constexpr auto partial_cmp(const int& other) const noexcept -> partial_ordering {
        return self().value <=> other;
    }
};
} // namespace rstd

namespace comparisons
{
static_assert(Impled<Inline, cmp::PartialOrd<Inline>>);
static_assert(Inline(3).ne(Inline(4)) && Inline(3).lt(Inline(4)));
static_assert(cmp::max(TraitOnly { 3 }, TraitOnly { 2 }).value == 3);
static_assert(cmp::min(TraitOnly { 3 }, TraitOnly { 2 }).value == 2);
using Pointer = ptr_::non_null::NonNull<int>;
static_assert(
    mtp::same_as<decltype(mtp::declval<Pointer>() <=> mtp::declval<Pointer>()), strong_ordering>);
static_assert(! cmp::EqualityComparable<ThreeWayOnly>);
static_assert(! Impled<ThreeWayOnly, cmp::PartialOrd<ThreeWayOnly>>);
static_assert(cmp::partial_cmp(ThreeWayOnly { 1 }, ThreeWayOnly { 2 }) < 0);
static_assert(Native { 3 } == Native { 3 });
static_assert(Native { 1 } < Native { 2 });
static_assert(cmp::eq(Native { 1 }, Native { 1 }));
static_assert(! Impled<Native, cmp::PartialEq<Native>>);
static_assert(Impled<ById, cmp::Eq, cmp::Ord>);
static_assert(cmp::compare(ById { 7 }, ById { 2 }) > 0);
static_assert(cmp::partial_cmp(Weak { 3 }, Weak { 3 }) == 0);
static_assert(! Impled<Weak, cmp::Ord>);
static_assert(mtp::same_as<decltype(cmp::compare_three_way(Weak {}, Weak {})), weak_ordering>);
static_assert(mtp::same_as<decltype(cmp::compare_three_way(1.0, 2.0)), partial_ordering>);
static_assert(! Impled<MarkerOnly, cmp::Eq>);
static_assert(! Impled<MissingEq, cmp::PartialOrd<MissingEq>>);
static_assert(Impled<MissingOrder, cmp::Eq> && ! Impled<MissingOrder, cmp::Ord>);
static_assert(Impled<i32, cmp::Eq, cmp::Ord>);
static_assert(Impled<usize, cmp::Ord> && Impled<bool, cmp::Ord> && Impled<Char, cmp::Ord>);
static_assert(Impled<f64, cmp::PartialEq<f64>, cmp::PartialOrd<f64>>);
static_assert(! Impled<f64, cmp::Eq> && ! Impled<double, cmp::Ord>);
static_assert(cmp::compare(1_i32, 3_i32) < 0);
static_assert(Impled<Reading, cmp::PartialEq<int>, cmp::PartialOrd<int>>);
static_assert(! Impled<int, cmp::PartialEq<Reading>>);
static_assert(Reading { 3 } == 3 && 3 == Reading { 3 } && 1 != Reading { 2 });
static_assert(Reading { 3 } >= 2 && 4 > Reading { 3 });
static_assert(Impled<String, cmp::Ord, cmp::PartialOrd<ref<str>>>);
static_assert(Impled<ref<str>, cmp::Ord, cmp::PartialOrd<String>>);
static_assert(Impled<rstd::string::SmallStr, cmp::Ord>);
static_assert(Impled<json::Number, cmp::Eq> && ! Impled<json::Number, cmp::Ord>);
static_assert(Impled<json::Value, cmp::Eq>);
static_assert(! Impled<toml::Value, cmp::Eq>);

TEST(Comparison, PartialOrderKeepsUnorderedAndDynDispatch) {
    const auto nan   = f64::NAN_;
    const auto one   = f64(1);
    const auto order = rstd::as<cmp::PartialOrd<f64>>(nan);
    EXPECT_TRUE(order.partial_cmp(one) == partial_ordering::unordered);
    EXPECT_FALSE(order.lt(one));
    EXPECT_FALSE(order.le(one));
    EXPECT_FALSE(order.gt(one));
    EXPECT_FALSE(order.ge(one));
    EXPECT_TRUE(rstd::as<cmp::PartialEq<f64>>(nan).ne(nan));
    EXPECT_TRUE(cmp::eq(-0.0_f64, 0.0_f64));
    EXPECT_TRUE(cmp::partial_cmp(-0.0_f64, 0.0_f64) == 0);
    EXPECT_TRUE((-0.0_f64).total_cmp(0.0_f64) < 0);
    const Reading value { 2 };
    auto          view = dyn<cmp::PartialOrd<int>>::from_ref(value);
    EXPECT_TRUE(view->lt(3));
    EXPECT_TRUE(view->le(2));
    EXPECT_TRUE(view->gt(1));
    EXPECT_TRUE(view->ge(2));
    EXPECT_TRUE(view->partial_cmp(2) == 0);
}

TEST(Comparison, IteratorsAcceptExplicitTraitsWithoutOperators) {
    auto items = [] {
        return iter::once(TraitOnly { 1 }).chain(iter::once(TraitOnly { 2 }));
    };
    EXPECT_TRUE(items().is_sorted());
    EXPECT_EQ(items().max()->value, 2);
    EXPECT_EQ(items().min()->value, 1);
    EXPECT_FALSE(items().is_sorted_by_key([](const TraitOnly&) {
        return f64::NAN_;
    }));
    EXPECT_TRUE(iter::once(TraitOnly { 1 }).eq(iter::once(TraitOnly { 1 })));
    EXPECT_TRUE(iter::once(TraitOnly { 3 }).partial_cmp(iter::once(TraitOnly { 2 })) > 0);
    EXPECT_TRUE(iter::once(TraitOnly { 2 }).cmp(iter::once(TraitOnly { 3 })) < 0);
}

TEST(Comparison, TextUsesTheSameRelationAcrossBorrowedAndOwnedValues) {
    auto       owned = "a\0b"_Str;
    const auto view  = "a\0b"_str;
    EXPECT_TRUE(cmp::eq(owned, view));
    EXPECT_TRUE(cmp::eq(view, owned));
    EXPECT_TRUE(view == owned);
    EXPECT_TRUE(cmp::partial_cmp(owned, view) == 0);
    EXPECT_TRUE(cmp::partial_cmp(view, owned) == 0);
    EXPECT_TRUE(cmp::compare("a"_str, view) < 0);
    EXPECT_TRUE(cmp::compare(view, "a\0c"_str) < 0);
    EXPECT_TRUE(cmp::compare("ab"_Str, "abc"_Str) < 0);
    const char* raw = "abc";
    EXPECT_TRUE(cmp::eq("abc"_Str, raw));
    EXPECT_FALSE(cmp::eq(owned, raw));
    EXPECT_FALSE(cmp::eq(String {}, static_cast<const char*>(nullptr)));
}
} // namespace comparisons
