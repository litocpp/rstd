#include <rstd/test/gtest.hpp>
#include <memory>
import rstd.core;
using namespace rstd;
using namespace rstd::literals;

static_assert(mtp::same_as<decltype(Some(Some<int>(1))), Option<Option<int>>>);
static_assert(mtp::same_as<decltype(Some(None<int>())), Option<Option<int>>>);
static_assert(mtp::same_as<decltype(None(None<int>())), Option<Option<int>>>);
static_assert(sizeof(Option<int&>) == sizeof(int*));

struct OptionEqOnly {
    int value;
};

template<>
struct rstd::Impl<cmp::PartialEq<int>, OptionEqOnly> : ImplBase<OptionEqOnly> {
    constexpr auto eq(const int& other) const noexcept -> bool {
        return this->self().value == other;
    }
};

static_assert(Impled<Option<int>, cmp::Eq, cmp::Ord>);
static_assert(Impled<Option<OptionEqOnly>, cmp::PartialEq<Option<int>>>);
static_assert(! Impled<Option<int>, cmp::PartialEq<Option<OptionEqOnly>>>);
static_assert(! Impled<Option<OptionEqOnly>, cmp::PartialOrd<Option<int>>>);
static_assert(Some(OptionEqOnly { 1 }) == Some(1));
static_assert(Some(1) == Some(OptionEqOnly { 1 }));
static_assert(Some(1) != None());
static_assert(None() == None<int>());
static_assert(None<int>() < Some(-1));
static_assert(cmp::compare(Some(1), Some(2)) < 0);
static_assert(! Impled<Option<f64>, cmp::Eq>);
static_assert(! Impled<Option<f64>, cmp::Ord>);

TEST(Option, Comparisons) {
    auto nan = Some(f64(f64::NAN_));
    EXPECT_FALSE(nan == nan);
    EXPECT_TRUE((nan <=> nan) == partial_ordering::unordered);
    EXPECT_TRUE(None<f64>() < nan);
    int left  = 2;
    int right = 2;
    EXPECT_TRUE(cmp::compare(Some<int&>(left), Some<int&>(right)) == 0);
}

template class rstd::option::Option<std::unique_ptr<int>>;

struct TrivialMoveWithoutAssignment {
    int value;
    explicit constexpr TrivialMoveWithoutAssignment(int n): value(n) {}
    constexpr TrivialMoveWithoutAssignment(TrivialMoveWithoutAssignment&&)          = default;
    TrivialMoveWithoutAssignment(const TrivialMoveWithoutAssignment&)               = delete;
    auto operator=(TrivialMoveWithoutAssignment&&) -> TrivialMoveWithoutAssignment& = delete;
};

constexpr auto option_reconstructs_trivial_move() -> bool {
    Option<TrivialMoveWithoutAssignment> value = Some(TrivialMoveWithoutAssignment(1));
    value                                      = Some(TrivialMoveWithoutAssignment(2));
    value                                      = rstd::move(value);
    if (value->value != 2) return false;
    value = None<TrivialMoveWithoutAssignment>();
    return value.is_none();
}
static_assert(option_reconstructs_trivial_move());

TEST(Option, ReconstructsTriviallyMovableNonassignableValue) {
    EXPECT_TRUE(option_reconstructs_trivial_move());
}
static_assert(sizeof(Option<num::nonzero::NonZero<u64>>) == sizeof(u64));
static_assert(sizeof(Option<ptr_::non_null::NonNull<int>>) == sizeof(ptr_::non_null::NonNull<int>));

namespace
{

struct DropCounter {
    int* drops;

    explicit DropCounter(int& count): drops(&count) {}
    DropCounter(const DropCounter&)            = delete;
    DropCounter& operator=(const DropCounter&) = delete;
    DropCounter(DropCounter&& other) noexcept: drops(other.drops) { other.drops = nullptr; }
    DropCounter& operator=(DropCounter&& other) noexcept {
        drops       = other.drops;
        other.drops = nullptr;
        return *this;
    }
    ~DropCounter() {
        if (drops != nullptr) {
            [[unsafe]] { ++*drops; }
        }
    }
};

} // namespace

struct TakeOnlyValue {
    int* live;
    int* drops;

    constexpr TakeOnlyValue(int& live_count, int& drop_count)
        : live(&live_count), drops(&drop_count) {
        [[unsafe]] { ++*live; }
    }
    TakeOnlyValue(const TakeOnlyValue&)                    = delete;
    auto operator=(const TakeOnlyValue&) -> TakeOnlyValue& = delete;
    auto operator=(TakeOnlyValue&&) -> TakeOnlyValue&      = delete;
    constexpr TakeOnlyValue(TakeOnlyValue&& other) noexcept: live(other.live), drops(other.drops) {
        [[unsafe]] { ++*live; }
        other.drops = nullptr;
    }
    constexpr ~TakeOnlyValue() {
        [[unsafe]] {
            --*live;
            if (drops) ++*drops;
        }
    }
};

constexpr auto move_preserves_source_state() -> bool {
    int live  = 0;
    int drops = 0;
    {
        auto source = Some(TakeOnlyValue(live, drops));
        auto moved  = rstd::move(source);
        if (source.is_none() || source->drops != nullptr) return false;
        if (moved.is_none() || moved->drops != &drops || live != 2 || drops != 0) return false;

        Option<TakeOnlyValue> empty;
        auto                  moved_empty = rstd::move(empty);
        if (empty.is_some() || moved_empty.is_some() || live != 2) return false;
    }
    return live == 0 && drops == 1;
}

static_assert(move_preserves_source_state());

TEST(Option, MovePreservesSourceState) {
    EXPECT_TRUE(move_preserves_source_state());
}

constexpr auto take_nonassignable_callback() -> bool {
    int  calls    = 0;
    auto callback = [&] {
        return ++calls;
    };
    static_assert(mtp::triv_move<decltype(callback)>);
    static_assert(! mtp::assign_move<decltype(callback)>);
    auto value = Some(callback);
    auto taken = value.take();
    if (value.is_some() || taken.is_none() || (*taken)() != 1) return false;
    auto empty = value.take();
    return value.is_none() && empty.is_none() && calls == 1;
}

constexpr auto take_preserves_lifetimes() -> bool {
    int live  = 0;
    int drops = 0;
    {
        auto value = Some(TakeOnlyValue(live, drops));
        if (live != 1 || drops != 0) return false;
        {
            auto taken = value.take();
            if (value.is_some() || taken.is_none() || live != 1 || drops != 0) return false;
            auto empty = value.take();
            if (empty.is_some() || live != 1 || drops != 0) return false;
        }
        if (live != 0 || drops != 1) return false;
    }
    return live == 0 && drops == 1;
}

constexpr auto take_preserves_reference() -> bool {
    int  target = 3;
    auto value  = Some<int&>(target);
    auto taken  = value.take();
    if (value.is_some() || taken.is_none() || rstd::addressof(*taken) != &target) return false;
    *taken = 7;
    return target == 7 && value.take().is_none();
}

static_assert(take_nonassignable_callback());
static_assert(take_preserves_lifetimes());
static_assert(take_preserves_reference());

TEST(Option, TakeNonassignableCallback) {
    EXPECT_TRUE(take_nonassignable_callback());
}

TEST(Option, TakePreservesLifetimes) {
    EXPECT_TRUE(take_preserves_lifetimes());
}

TEST(Option, TakePreservesReference) {
    EXPECT_TRUE(take_preserves_reference());
}

TEST(Option, Basic) {
    Option<int> none;
    EXPECT_TRUE(none.is_none());
    EXPECT_FALSE(none.is_some());

    auto some = Some<int>(42);
    EXPECT_FALSE(some.is_none());
    EXPECT_TRUE(some.is_some());
    EXPECT_EQ(*some, 42);
}

TEST(Option, RejectsEmptyDereference) {
    Option<int> empty;
    const auto& view = empty;
    EXPECT_DEATH(static_cast<void>(*empty), "is_some");
    EXPECT_DEATH(static_cast<void>(view.operator->()), "is_some");
}

TEST(Option, Reference) {
    int  value = 42;
    auto ref   = Some<int&>(value);
    static_assert(mtp::same_as<decltype(ref), option::Option<int&>>);
    static_assert(mtp::same_as<decltype(Some(value)), option::Option<int>>);
    {
        std::unique_ptr<int> ptr;
        static_assert(mtp::same_as<decltype(Some(ptr)), option::Option<std::unique_ptr<int>&>>);
        static_assert(
            mtp::same_as<decltype(Some(std::move(ptr))), option::Option<std::unique_ptr<int>>>);
    }
    EXPECT_TRUE(ref.is_some());
    EXPECT_EQ(*ref, 42);

    value = 100;
    EXPECT_EQ(*ref, 100);

    auto& unwrapped = ref.unwrap_unchecked();
    static_assert(mtp::same_as<decltype(unwrapped), int&>);
    unwrapped = 120;
    EXPECT_EQ(value, 120);

    const auto& cref = ref;
    static_assert(mtp::same_as<decltype(*cref), const int&>);
    EXPECT_EQ(*cref, 120);

    auto   rref             = Some<int&&>(rstd::move(value));
    auto&& unwrapped_rvalue = rref.unwrap_unchecked();
    static_assert(mtp::same_as<decltype(unwrapped_rvalue), int&&>);
    unwrapped_rvalue = 140;
    EXPECT_EQ(value, 140);
}

struct CloneType : clone::Clone::Members<CloneType> {
    int value;
    explicit CloneType(int v): value(v) {}
    auto clone() const -> CloneType { return CloneType { value }; }
};

struct InClassOnlyClone : clone::Clone::Members<InClassOnlyClone> {
    int value;

    explicit InClassOnlyClone(int v): value(v) {}
    InClassOnlyClone(const InClassOnlyClone&)            = delete;
    InClassOnlyClone& operator=(const InClassOnlyClone&) = delete;
    InClassOnlyClone(InClassOnlyClone&&)                 = default;
    InClassOnlyClone& operator=(InClassOnlyClone&&)      = default;

    auto clone() const -> InClassOnlyClone { return InClassOnlyClone { value }; }
};

static_assert(Impled<InClassOnlyClone, clone::Clone>);

TEST(Option, Clone) {
    auto original = Some(CloneType { 42 });
    auto cloned   = original.clone();
    EXPECT_TRUE(cloned.is_some());
    EXPECT_EQ((*cloned).value, 42);

    auto in_class_original = Some(InClassOnlyClone { 7 });
    auto in_class_cloned   = in_class_original.clone();
    ASSERT_TRUE(in_class_cloned.is_some());
    EXPECT_EQ((*in_class_cloned).value, 7);
}

TEST(Option, Map) {
    auto some   = Some(42);
    auto mapped = some.map([](int x) {
        return x * 2;
    });
    EXPECT_TRUE(mapped.is_some());
    EXPECT_EQ(*mapped, 84);

    Option<int> none;
    auto        mapped_none = none.map([](int x) {
        return x * 2;
    });
    EXPECT_TRUE(mapped_none.is_none());
}

TEST(Option, AsRef) {
    auto value    = Some(42);
    auto borrowed = value.as_ref();
    static_assert(mtp::same_as<decltype(borrowed), Option<const int&>>);
    ASSERT_TRUE(borrowed.is_some());
    EXPECT_EQ(rstd::addressof(*borrowed), rstd::addressof(*value));

    int  target       = 7;
    auto reference    = Some<int&>(target);
    auto borrowed_ref = reference.as_ref();
    static_assert(mtp::same_as<decltype(borrowed_ref), Option<const int&>>);
    ASSERT_TRUE(borrowed_ref.is_some());
    EXPECT_EQ(rstd::addressof(*borrowed_ref), rstd::addressof(target));

    const Option<int> empty;
    EXPECT_TRUE(empty.as_ref().is_none());

    Option<std::unique_ptr<int>> up     = Some(std::make_unique<int>(3));
    auto                         up_ref = up.as_ref();

    EXPECT_EQ(*up_ref.unwrap(), 3);
    // Verify reference doesn't destroy original
    EXPECT_EQ(*up_ref.unwrap(), 3);
}

TEST(Option, AndThen) {
    auto some   = Some(42);
    auto mapped = some.and_then([](int x) {
        return Some(x * 2.0);
    });
    EXPECT_TRUE(mapped.is_some());
    EXPECT_EQ(*mapped, 84.0);
}

TEST(Option, UnwrapOr) {
    auto some = Some(42);
    EXPECT_EQ(some.unwrap_or(0), 42);

    auto none = None<int>();
    EXPECT_EQ(none.unwrap_or(0), 0);
}

TEST(Option, UnwrapOrElse) {
    auto some = Some(42);
    EXPECT_EQ(some.unwrap_or_else([]() {
        return 0;
    }),
              42);

    auto none = None<int>();
    EXPECT_EQ(none.unwrap_or_else([]() {
        return 0;
    }),
              0);
}

TEST(Option, IsSomeAnd) {
    auto some = Some(42);
    EXPECT_TRUE(some.is_some_and([](int x) {
        return x > 40;
    }));
    EXPECT_FALSE(some.is_some_and([](int x) {
        return x < 40;
    }));

    auto none = None<int>();
    EXPECT_FALSE(none.is_some_and([](int x) {
        return x > 40;
    }));
}

TEST(Option, MoveSemantics) {
    auto some = Some<std::unique_ptr<int>>(std::make_unique<int>(42));
    EXPECT_TRUE(some.is_some());

    auto moved = std::move(some);
    EXPECT_TRUE(moved.is_some());
    EXPECT_EQ(**moved, 42);
}

TEST(Option, TakeLeavesNone) {
    auto value = Some<std::unique_ptr<int>>(std::make_unique<int>(7));
    auto taken = value.take();

    EXPECT_TRUE(value.is_none());
    ASSERT_TRUE(taken.is_some());
    EXPECT_EQ(**taken, 7);
}

TEST(Option, NonZeroNicheStorage) {
    using NonZeroU64 = num::nonzero::NonZero<u64>;

    auto value = Some(NonZeroU64::make_unchecked(u64(11)));
    ASSERT_TRUE(value.is_some());
    EXPECT_EQ(value.unwrap().get(), u64(11));

    value = None<NonZeroU64>();
    EXPECT_TRUE(value.is_none());

    value      = Some(NonZeroU64::make_unchecked(u64(12)));
    auto taken = value.take();
    EXPECT_TRUE(value.is_none());
    ASSERT_TRUE(taken.is_some());
    EXPECT_EQ(taken.unwrap().get(), u64(12));
}

TEST(Option, SelfMoveAssignmentKeepsValue) {
    auto value = Some<std::unique_ptr<int>>(std::make_unique<int>(9));
    auto same  = &value;
    [[unsafe]] { value = std::move(*same); }

    ASSERT_TRUE(value.is_some());
    ASSERT_NE(*value, nullptr);
    EXPECT_EQ(**value, 9);
}

TEST(Option, DropsNonTrivialValue) {
    int drops = 0;
    {
        auto value = Some(DropCounter { drops });
        EXPECT_TRUE(value.is_some());
    }
    EXPECT_EQ(drops, 1);
}

TEST(Option, ExpectUnwrap) {
    auto some = Some(42);
    EXPECT_EQ(some.unwrap(), 42);
    EXPECT_EQ(some.expect("shouldn't fail"_str), 42);

    auto none = None<int>();
    EXPECT_DEATH(none.unwrap(), "option.cpp:");
    EXPECT_DEATH(none.expect("failed"_str), "option.cpp:");
}

TEST(Option, OkOr) {
    auto some = Some(42);
    auto none = None<int>();
    EXPECT_EQ(some.ok_or(1), Ok(42));
    EXPECT_EQ(none.ok_or(1), Err(1));

    EXPECT_EQ(none.ok_or_else([] {
        return 1;
    }),
              Err(1));
}

TEST(Option, Transpose) {
    auto opt = Some(Ok(42));
    EXPECT_EQ(opt.transpose(), Ok(Some(42)));
}

TEST(Option, Flatten) {
    auto opt = Some(Some(42));
    EXPECT_EQ(opt.flatten(), Some(42));
}
