#include <rstd/test/gtest.hpp>
#include <string>
#include <cstdio>
#include <memory>

import rstd;
using namespace rstd;
using namespace rstd::literals;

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

} // namespace

static_assert(Impled<Result<int, int>, cmp::Eq, cmp::Ord>);
static_assert(! Impled<Result<int, f64>, cmp::Eq>);
static_assert(! Impled<Result<f64, int>, cmp::Ord>);
static_assert(cmp::compare(Ok<int, int>(99), Err<int, int>(-1)) < 0);
static_assert(Ok<int, int>(1) == Ok<long, long>(1L));
static_assert(Err<int, int>(1) == Err<long, long>(1L));
static_assert(Err<int, int>(1) < Err<long, long>(2L));
static_assert(Ok<int, int>(1) == Ok(1));
static_assert(Ok(1) == Ok<int, int>(1));
static_assert(Err<int, int>(1) == Err(1));
static_assert(Err(1) == Err<int, int>(1));

TEST(Result, Comparisons) {
    struct Throwing {
        bool operator==(const Throwing&) const { return true; }
    };
    using MayThrow = Result<Throwing, int>;
    static_assert(! Impled<MayThrow, cmp::PartialEq<MayThrow>>);
    static_assert(! noexcept(mtp::declval<const MayThrow&>() == mtp::declval<const MayThrow&>()));
    EXPECT_TRUE(MayThrow {} == MayThrow {});

    auto nan = Err<f64, int>(f64(f64::NAN_));
    EXPECT_FALSE(nan == nan);
    EXPECT_TRUE((nan <=> nan) == partial_ordering::unordered);
    EXPECT_TRUE((Ok<int, f64>(99) < nan));
}

TEST(Result, SameAlignedPayload) {
    struct alignas(64) Payload {
        int value;
    };
    using Both = Result<Payload, Payload>;
    static_assert(alignof(Both) == alignof(Payload));
    static_assert(sizeof(Both) == sizeof(Payload) + alignof(Payload));
    auto round_trip = [](int value) constexpr {
        Both result = Ok<Payload, Payload>(Payload { value });
        result      = Err<Payload, Payload>(Payload { result.unwrap().value + 1 });
        if (! result.is_err()) return false;
        result = Ok<Payload, Payload>(Payload { result.unwrap_err().value + 1 });
        return result.is_ok() && result.unwrap().value == value + 2;
    };
    static_assert(round_trip(3));
    EXPECT_TRUE(round_trip(7));
}

TEST(Result, DefaultConstructsImmovableValue) {
    struct Immovable {
        int value { 42 };
        constexpr Immovable()       = default;
        Immovable(const Immovable&) = delete;
        Immovable(Immovable&&)      = delete;
    };
    using Initial = Result<Immovable, int>;
    static_assert(noexcept(Initial {}));
    static_assert(mtp::triv_drop<Initial>);
    constexpr Initial initial {};
    static_assert(initial.is_ok());
    EXPECT_EQ((*initial).value, 42);
}

TEST(Result, SameReferencePayload) {
    int                value  = 1;
    int                error  = 2;
    Result<int&, int&> result = Ok<int&, int&>(value);
    result.unwrap()           = 3;
    result                    = Err<int&, int&>(error);
    result.unwrap_err()       = 4;
    EXPECT_EQ(value, 3);
    EXPECT_EQ(error, 4);
}

TEST(Result, BasicOperations) {
    Result<int, float> x = Ok(3);
    EXPECT_TRUE(x.is_ok());
    EXPECT_FALSE(x.is_err());
    EXPECT_EQ(x.unwrap(), 3);
}

TEST(Result, PanicUsesCallerLocation) {
    Result<int, int> error = Err(7);
    EXPECT_DEATH(error.unwrap(), "result.cpp:");
    EXPECT_DEATH(error.expect("failed"_str), "result.cpp:");

    Result<int, int> value = Ok(7);
    EXPECT_DEATH(value.unwrap_err(), "result.cpp:");
    EXPECT_DEATH(value.expect_err("failed"_str), "result.cpp:");
}

TEST(Result, CloneOperations) {
    Result<int, float> x = Ok(3);
    auto               m = x.clone();
    auto               n = x.clone();

    EXPECT_EQ(x.unwrap(), 3);
    EXPECT_EQ(m.unwrap(), 3);
    EXPECT_EQ(n.unwrap(), 3);

    Result<InClassOnlyClone, float> in_class = Ok(InClassOnlyClone { 9 });
    auto                            cloned   = in_class.clone();
    ASSERT_TRUE(cloned.is_ok());
    EXPECT_EQ(cloned.unwrap().value, 9);
}

TEST(Result, CloneFromOperations) {
    Result<int, float> ok  = Ok(7);
    Result<int, float> err = Err(1.5f);

    err.clone_from(ok);
    ASSERT_TRUE(err.is_ok());
    EXPECT_EQ(err.unwrap(), 7);

    Result<int, float> next_err = Err(2.5f);
    ok.clone_from(next_err);
    ASSERT_TRUE(ok.is_err());
    EXPECT_EQ(ok.unwrap_err(), 2.5f);
}

TEST(Result, UniquePtr) {
    Result<std::unique_ptr<int>, float> up = Ok(std::make_unique<int>(3));
    EXPECT_EQ(*up.unwrap(), 3);

    // Test move semantics
    EXPECT_EQ(up.unwrap().get(), nullptr);
}

TEST(Result, OkAndErrSupportMoveOnlyValues) {
    int  value_drops = 0;
    auto value       = Result<DropCounter, int>(Ok(DropCounter { value_drops })).ok();
    ASSERT_TRUE(value.is_some());
    EXPECT_EQ(value_drops, 0);

    int  error_drops = 0;
    auto error       = Result<int, DropCounter>(Err(DropCounter { error_drops })).err();
    ASSERT_TRUE(error.is_some());
    EXPECT_EQ(error_drops, 0);
}

TEST(Result, Reference) {
    Result<std::unique_ptr<int>, float> up     = Ok(std::make_unique<int>(3));
    auto                                up_ref = up.as_ref();

    EXPECT_EQ(*up_ref.unwrap(), 3);
    // Verify reference doesn't destroy original
    EXPECT_EQ(*up_ref.unwrap(), 3);
}

TEST(Result, MapOperations) {
    Result<std::unique_ptr<int>, float> up     = Ok(std::make_unique<int>(3));
    auto                                up_ref = up.as_ref();

    // Test map
    EXPECT_EQ(up_ref.map([](auto& t) -> int {
        return *t + 100;
    }),
              Ok(103));

    // Test map_or
    EXPECT_EQ(up_ref.map_or(4,
                            [](auto& t) -> int {
                                return *t + 100;
                            }),
              103);
}

TEST(Result, CloneAfterRef) {
    Result<std::unique_ptr<int>, float> up           = Ok(std::make_unique<int>(3));
    auto                                up_ref       = up.as_ref();
    auto                                up_ref_clone = up_ref.clone();
    EXPECT_EQ(*up_ref_clone.unwrap(), 3);
}

TEST(Result, MapWithMove) {
    Result<int, float> n = Ok(3);
    EXPECT_EQ(n.map([](auto t) -> int {
        return t + 100;
    }),
              Ok(103));
}

TEST(Result, CombinatorsPreserveMoveOnlyErrors) {
    int drops = 0;
    {
        Result<int&, DropCounter> borrowed = Err(DropCounter { drops });
        auto                      copied   = borrowed.copied();
        auto                      mapped   = copied.map([](int value) {
            return long(value);
        });
        auto                      remapped = mapped.map_err([](DropCounter error) {
            return rstd::move(error);
        });
        Result<Result<long, DropCounter>, DropCounter> nested    = Ok(rstd::move(remapped));
        auto                                           flattened = nested.flatten();
        ASSERT_TRUE(flattened.is_err());
        Result<Result<long, DropCounter>, DropCounter> outer = Err(flattened.unwrap_err());
        auto                                           final = outer.flatten();
        ASSERT_TRUE(final.is_err());
        auto error = final.unwrap_err();
        EXPECT_EQ(error.drops, &drops);
        EXPECT_EQ(drops, 0);
    }
    EXPECT_EQ(drops, 1);

    auto fallback = Result<int, int>(Err(1)).map_or(std::make_unique<int>(7), [](int value) {
        return std::make_unique<int>(value);
    });
    EXPECT_EQ(*fallback, 7);
}

TEST(Result, ErrorCase) {
    Result<int, std::string> err = Err("error message");
    EXPECT_TRUE(err.is_err());
    EXPECT_FALSE(err.is_ok());
}

TEST(Result, MapOrWithError) {
    Result<int, std::string> err = Err("error message");
    EXPECT_EQ(err.map_or(42,
                         [](auto t) {
                             return t;
                         }),
              42);
}

TEST(Result, ReferenceValue) {
    int                       value = 3;
    Result<int&, std::string> ref   = Ok<int&>(value);

    ASSERT_TRUE(ref.is_ok());
    EXPECT_EQ(*ref, 3);

    value = 9;
    EXPECT_EQ(ref.unwrap(), 9);
}

TEST(Result, RvalueDereferencePreservesValueCategory) {
    auto make_result = []() -> Result<Option<int>, int> {
        return Ok(Some(7));
    };

    auto value = *make_result();
    ASSERT_TRUE(value.is_some());
    EXPECT_EQ(value.unwrap(), 7);
    EXPECT_EQ(**make_result(), 7);

    const Result<Option<int>, int> source = Ok(Some(9));
    auto                           copied = *rstd::move(source);
    EXPECT_EQ(copied.unwrap(), 9);
}

TEST(Result, MoveAssignmentChangesVariantAndDropsOldPayload) {
    int drops = 0;
    {
        Result<DropCounter, DropCounter> value = Ok(DropCounter { drops });
        EXPECT_TRUE(value.is_ok());

        value = Result<DropCounter, DropCounter>(Err(DropCounter { drops }));
        EXPECT_TRUE(value.is_err());
        EXPECT_EQ(drops, 1);
    }
    EXPECT_EQ(drops, 2);
}

namespace
{
template<typename T>
concept CanFlatten = requires(T v) { v.flatten(); };
template<typename T>
concept CanCopyPayload = requires(T v) { v.copied(); };
template<typename T>
concept CanClonePayload = requires(T v) { v.cloned(); };
template<typename T>
concept CanTranspose = requires(T v) { v.transpose(); };

static_assert(CanFlatten<Option<Option<int>>> && ! CanFlatten<Option<int>>);
static_assert(CanFlatten<Result<Result<int, int>, int>>);
static_assert(! CanFlatten<Result<Result<int, long>, int>> && ! CanFlatten<Result<int, int>>);
static_assert(CanCopyPayload<Result<const int&, int>> && CanCopyPayload<Result<int&, int>>);
static_assert(! CanCopyPayload<Result<int, int>> && ! CanCopyPayload<Result<DropCounter&, int>>);
static_assert(CanClonePayload<Result<const InClassOnlyClone&, int>>);
static_assert(! CanClonePayload<Result<InClassOnlyClone, int>>);
static_assert(CanTranspose<Option<Result<int, int>>> && ! CanTranspose<Option<int>>);
static_assert(mtp::triv_copyable<Result<u32, u32>> && mtp::triv_move<Result<int&, int&>>);
static_assert(mtp::triv_assign_move<Result<int, int>> && ! mtp::assign_copy<Result<int, int>>);
static_assert(! mtp::triv_move<Result<int, DropCounter>>);
static_assert(mtp::is_standard_layout<Result<int, int>> && mtp::is_standard_layout<Option<int>>);

constexpr bool reference_moves() {
    int                x = 1, y = 2;
    Result<int&, int&> r = Ok<int&, int&>(x);
    r                    = Err<int&, int&>(y);
    if (! r.is_err() || &r.unwrap_err_unchecked() != &y) return false;
    r = Ok<int&, int&>(y);
    return &r.unwrap_unchecked() == &y && r.copied().unwrap() == 2;
}
static_assert(reference_moves());
static_assert(Some(Some(7)).flatten().unwrap() == 7);
static_assert(Ok<Result<int, int>, int>(Ok(4)).flatten().unwrap() == 4);
static_assert(Some(Err<int, int>(5)).transpose().unwrap_err() == 5);
static_assert(None<Result<int, int>>().transpose().unwrap().is_none());
} // namespace

TEST(Result, BorrowedCloneAndOptionalError) {
    const InClassOnlyClone payload(42);
    auto                   cloned = Ok<const InClassOnlyClone&, int>(payload).cloned();
    ASSERT_TRUE(cloned.is_ok());
    EXPECT_EQ(cloned.unwrap().value, 42);
    int  calls  = 0;
    auto result = Some(8).ok_or_else([&] {
        return ++calls;
    });
    EXPECT_EQ(result.unwrap(), 8);
    EXPECT_EQ(calls, 0);
    auto error = None<int>().ok_or(std::make_unique<int>(9)).unwrap_err();
    EXPECT_EQ(*error, 9);
}
