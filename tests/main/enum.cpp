#include <rstd/test/gtest.hpp>
#include <concepts>
#include <memory>
#include <string>
#include <utility>

import rstd.core;

#include <rstd/enum.hpp>

namespace
{

class Message final {
    RSTD_ENUM(Message, (Quit), (Move, (int x; int y;)), (Write, (std::string text;)))
};

class DefaultMessage final {
    RSTD_ENUM_DEFAULT(DefaultMessage,
                      (Quit),
                      (Quit),
                      (Move, (int x; int y;)),
                      (Write, (std::string text;)))
};

class Box final {
    RSTD_ENUM(Box, (Empty), (Value, (std::unique_ptr<int> value;)))
};

template<class T>
class Maybe final {
    RSTD_ENUM(Maybe, (None), (Some, (T value;)))
};

template<class T>
class DefaultMaybe final {
    RSTD_ENUM_DEFAULT(DefaultMaybe, (None), (None), (Some, (T value;)))
};

class Color final {
    RSTD_ENUM(Color, (Red), (Green), (Blue))
};

class DefaultColor final {
    RSTD_ENUM_DEFAULT(DefaultColor, (Green), (Red), (Green), (Blue))
};

class DefaultPoints final {
    RSTD_ENUM_DEFAULT(DefaultPoints, (Points, 5), (Idle), (Points, (int value;)))
};

class InlineScore {
    RSTD_ENUM_DEFAULT(InlineScore, (Idle), (Idle), (Points, (int value;)))

private:
    int multiplier_ = 2;

public:
    constexpr void set_multiplier(int value) noexcept { multiplier_ = value; }

    [[nodiscard]]
    constexpr auto score() const noexcept -> int {
        if (is_Points()) {
            return as_Points().value * multiplier_;
        }
        return 0;
    }
};

struct EnumBase {
    int base_value = 4;
};

class ExtendedMessage final : public EnumBase {
    RSTD_ENUM(ExtendedMessage, (Idle), (Value, (int value;)))

public:
    [[nodiscard]]
    constexpr auto total() const noexcept -> int {
        return base_value + (is_Value() ? as_Value().value : 0);
    }
};

class OverloadedFactory final {
    RSTD_ENUM(OverloadedFactory, (Empty), (Value, (int value;)))

public:
    [[nodiscard]]
    static constexpr auto Value(char value) noexcept -> Self {
        return Self::Value(static_cast<int>(value));
    }
};

struct FallibleArg {
    int value;
};

struct NoThrowMovePayload {
    static inline int live_payloads               = 0;
    static inline int live_payloads_during_create = -1;

    int value;

    explicit NoThrowMovePayload(FallibleArg arg): value(arg.value) {
        live_payloads_during_create = live_payloads;
        ++live_payloads;
    }
    NoThrowMovePayload(const NoThrowMovePayload&)            = delete;
    NoThrowMovePayload& operator=(const NoThrowMovePayload&) = delete;
    NoThrowMovePayload(NoThrowMovePayload&& other) noexcept: value(other.value) { ++live_payloads; }
    NoThrowMovePayload& operator=(NoThrowMovePayload&& other) noexcept {
        value = other.value;
        return *this;
    }
    ~NoThrowMovePayload() { --live_payloads; }
};

struct TrackedPayload {
    static inline int live         = 0;
    static inline int copies       = 0;
    static inline int moves        = 0;
    static inline int copy_assigns = 0;
    static inline int move_assigns = 0;

    int value;

    explicit TrackedPayload(int value) noexcept: value(value) { ++live; }
    TrackedPayload(TrackedPayload const& other) noexcept: value(other.value) {
        ++live;
        ++copies;
    }
    TrackedPayload(TrackedPayload&& other) noexcept: value(other.value) {
        ++live;
        ++moves;
    }
    auto operator=(TrackedPayload const& other) noexcept -> TrackedPayload& {
        value = other.value;
        ++copy_assigns;
        return *this;
    }
    auto operator=(TrackedPayload&& other) noexcept -> TrackedPayload& {
        value = other.value;
        ++move_assigns;
        return *this;
    }
    ~TrackedPayload() { --live; }
};

struct CopyOnlyPayload {
    int value;

    explicit CopyOnlyPayload(int value) noexcept: value(value) {}
    CopyOnlyPayload(CopyOnlyPayload const&) noexcept                    = default;
    CopyOnlyPayload(CopyOnlyPayload&&)                                  = delete;
    auto operator=(CopyOnlyPayload const&) noexcept -> CopyOnlyPayload& = default;
    auto operator=(CopyOnlyPayload&&) -> CopyOnlyPayload&               = delete;
};

struct MoveOnlyPayload {
    int value;

    explicit MoveOnlyPayload(int value) noexcept: value(value) {}
    MoveOnlyPayload(MoveOnlyPayload const&)                        = delete;
    MoveOnlyPayload(MoveOnlyPayload&&) noexcept                    = default;
    auto operator=(MoveOnlyPayload const&) -> MoveOnlyPayload&     = delete;
    auto operator=(MoveOnlyPayload&&) noexcept -> MoveOnlyPayload& = default;
};

struct ImmobilePayload {
    int value;

    explicit ImmobilePayload(int value) noexcept: value(value) {}
    ImmobilePayload(ImmobilePayload const&)                    = delete;
    ImmobilePayload(ImmobilePayload&&)                         = delete;
    auto operator=(ImmobilePayload const&) -> ImmobilePayload& = delete;
    auto operator=(ImmobilePayload&&) -> ImmobilePayload&      = delete;
};

struct NonTrivialDropPayload {
    ~NonTrivialDropPayload() {}
};

class NonLiteralVariants {
    RSTD_ENUM(NonLiteralVariants,
              (First, (NonTrivialDropPayload value;)),
              (Second, (NonTrivialDropPayload value;)))
};

enum class ChoiceTag : int
{
    Empty  = -4,
    Number = 7,
    Pair   = 31,
};

using DirectChoice = rstd::Choice<RSTD_CHOICE_TYPES((ChoiceTag::Empty, void),
                                                    (ChoiceTag::Number, int),
                                                    (ChoiceTag::Pair, int, std::string))>;

using CommaTypeChoice = rstd::Choice<RSTD_CHOICE_TYPES((ChoiceTag::Pair, rstd::tuple<int, int>))>;

enum class DuplicateChoiceTag
{
    First,
    Second,
};

using DuplicateChoice = rstd::Choice<RSTD_CHOICE_TYPES((DuplicateChoiceTag::First, int),
                                                       (DuplicateChoiceTag::Second, int))>;

template<typename Choice, typename Visitor>
concept Visitable = requires(Choice&& choice, Visitor&& visitor) {
    std::forward<Choice>(choice).visit(std::forward<Visitor>(visitor));
};

template<typename Choice, typename Visitor>
concept MutVisitable = requires(Choice&& choice, Visitor&& visitor) {
    std::forward<Choice>(choice).visit_mut(std::forward<Visitor>(visitor));
};

struct MissingChoiceCaseVisitor {
    auto operator()(rstd::choice_tag<ChoiceTag::Empty>) const -> int { return 0; }
};

struct MismatchedChoiceResultVisitor {
    auto operator()(rstd::choice_tag<ChoiceTag::Empty>) const -> int { return 0; }
    auto operator()(rstd::choice_tag<ChoiceTag::Number>, int&) const -> long { return 0; }
    auto operator()(rstd::choice_tag<ChoiceTag::Pair>, rstd::tuple<int, std::string>&) const
        -> int {
        return 0;
    }
};

struct NoexceptChoiceVisitor {
    template<auto Tag, typename... Payload>
    auto operator()(rstd::choice_tag<Tag>, Payload&&...) const noexcept -> int {
        return 0;
    }
};

static_assert(! Visitable<DirectChoice&, MissingChoiceCaseVisitor>);
static_assert(! Visitable<DirectChoice&, MismatchedChoiceResultVisitor>);
static_assert(Visitable<DirectChoice&, NoexceptChoiceVisitor>);
static_assert(noexcept(rstd::declval<DirectChoice&>().visit(NoexceptChoiceVisitor {})));
static_assert(MutVisitable<DirectChoice&, NoexceptChoiceVisitor>);
static_assert(MutVisitable<DirectChoice&&, NoexceptChoiceVisitor>);
static_assert(! MutVisitable<const DirectChoice&, NoexceptChoiceVisitor>);
static_assert(! MutVisitable<const DirectChoice&&, NoexceptChoiceVisitor>);
static_assert(noexcept(rstd::declval<DirectChoice&>().visit_mut(NoexceptChoiceVisitor {})));

auto score(const Message& message) -> int {
    int result = -1;

    RSTD_MATCH(message) {
        RSTD_CASE(Quit) {
            result = 0;
        }
        RSTD_CASE(Move, x, y) {
            result = x + y;
        }
        RSTD_CASE(Write, text) {
            result = static_cast<int>(text.size());
        }
    }

    return result;
}

auto color_score(const Color& color) -> int {
    int result = -1;

    RSTD_MATCH(color) {
        RSTD_CASE(Red) {
            result = 1;
        }
        RSTD_CASE(Green) {
            result = 2;
        }
        RSTD_CASE(Blue) {
            result = 3;
        }
    }

    return result;
}

} // namespace

TEST(Choice, MapsArbitraryTagsAndPayloadShapes) {
    static_assert(std::same_as<DirectChoice::Tag, ChoiceTag>);
    static_assert(std::same_as<DirectChoice::TypeForTag<ChoiceTag::Empty>, void>);
    static_assert(std::same_as<DirectChoice::TypeForTag<ChoiceTag::Number>, int>);
    static_assert(
        std::same_as<DirectChoice::TypeForTag<ChoiceTag::Pair>, rstd::tuple<int, std::string>>);

    auto choice = DirectChoice::with<ChoiceTag::Number>(3);
    EXPECT_EQ(choice.which(), ChoiceTag::Number);
    EXPECT_EQ(choice.index(), 1u);
    EXPECT_EQ(choice.as<ChoiceTag::Number>(), 3);

    choice.set<ChoiceTag::Pair>(4, "value");
    EXPECT_EQ(choice.which(), ChoiceTag::Pair);
    EXPECT_EQ(choice.index(), 2u);
    EXPECT_EQ(choice.as<ChoiceTag::Pair>().template get<0>(), 4);
    EXPECT_EQ(choice.as<ChoiceTag::Pair>().template get<1>(), "value");

    choice.set<ChoiceTag::Empty>();
    EXPECT_TRUE(choice.is<ChoiceTag::Empty>());
}

TEST(Choice, PreservesReferenceCategoriesAndTriviality) {
    using TrivialChoice =
        rstd::Choice<RSTD_CHOICE_TYPES((ChoiceTag::Empty, void), (ChoiceTag::Number, int))>;
    using TagChoice =
        rstd::Choice<RSTD_CHOICE_TYPES((ChoiceTag::Empty, void), (ChoiceTag::Number, void))>;

    static_assert(
        std::same_as<decltype(rstd::declval<TrivialChoice&>().template as<ChoiceTag::Number>()),
                     int&>);
    static_assert(std::same_as<
                  decltype(rstd::declval<TrivialChoice const&>().template as<ChoiceTag::Number>()),
                  int const&>);
    static_assert(
        std::same_as<decltype(rstd::declval<TrivialChoice&&>().template as<ChoiceTag::Number>()),
                     int&&>);
    static_assert(std::same_as<
                  decltype(rstd::declval<TrivialChoice const&&>().template as<ChoiceTag::Number>()),
                  int const&&>);
    static_assert(std::is_trivially_copy_constructible_v<TrivialChoice>);
    static_assert(std::is_trivially_move_constructible_v<TrivialChoice>);
    static_assert(std::is_trivially_copy_assignable_v<TrivialChoice>);
    static_assert(std::is_trivially_move_assignable_v<TrivialChoice>);
    static_assert(std::is_trivially_destructible_v<TrivialChoice>);
    static_assert(sizeof(TagChoice) == sizeof(rstd::u8));
    static_assert(
        std::same_as<CommaTypeChoice::TypeForTag<ChoiceTag::Pair>, rstd::tuple<int, int>>);
}

TEST(Choice, PropagatesPayloadSpecialMemberCapabilities) {
    EXPECT_TRUE(NonLiteralVariants::Second(NonTrivialDropPayload {}).is_Second());

    enum class Tag
    {
        Value,
        Empty
    };
    using CopyOnlyChoice =
        rstd::Choice<RSTD_CHOICE_TYPES((Tag::Value, CopyOnlyPayload), (Tag::Empty, void))>;
    using MoveOnlyChoice =
        rstd::Choice<RSTD_CHOICE_TYPES((Tag::Value, MoveOnlyPayload), (Tag::Empty, void))>;
    using ImmobileChoice =
        rstd::Choice<RSTD_CHOICE_TYPES((Tag::Value, ImmobilePayload), (Tag::Empty, void))>;
    using NonTrivialDropChoice =
        rstd::Choice<RSTD_CHOICE_TYPES((Tag::Value, NonTrivialDropPayload), (Tag::Empty, void))>;

    static_assert(std::is_copy_constructible_v<CopyOnlyChoice>);
    static_assert(std::is_copy_assignable_v<CopyOnlyChoice>);
    static_assert(! std::is_move_constructible_v<CopyOnlyChoice>);
    static_assert(! std::is_move_assignable_v<CopyOnlyChoice>);

    static_assert(! std::is_copy_constructible_v<MoveOnlyChoice>);
    static_assert(! std::is_copy_assignable_v<MoveOnlyChoice>);
    static_assert(std::is_move_constructible_v<MoveOnlyChoice>);
    static_assert(std::is_move_assignable_v<MoveOnlyChoice>);

    static_assert(! std::is_copy_constructible_v<ImmobileChoice>);
    static_assert(! std::is_copy_assignable_v<ImmobileChoice>);
    static_assert(! std::is_move_constructible_v<ImmobileChoice>);
    static_assert(! std::is_move_assignable_v<ImmobileChoice>);
    static_assert(! std::is_trivially_destructible_v<NonTrivialDropChoice>);

    auto copy_source = CopyOnlyChoice::with<Tag::Value>(4);
    auto copy_target = CopyOnlyChoice::with<Tag::Empty>();
    copy_target      = copy_source;
    EXPECT_EQ(copy_target.as<Tag::Value>().value, 4);

    auto move_source = MoveOnlyChoice::with<Tag::Value>(7);
    auto move_target = MoveOnlyChoice::with<Tag::Empty>();
    move_target      = std::move(move_source);
    EXPECT_EQ(move_target.as<Tag::Value>().value, 7);

    auto immobile = ImmobileChoice::with<Tag::Value>(9);
    EXPECT_EQ(immobile.as<Tag::Value>().value, 9);
}

TEST(Choice, SupportsConstexprConstructionAndSwitching) {
    constexpr auto result = [] {
        auto choice = DirectChoice::with<ChoiceTag::Number>(5);
        choice.set<ChoiceTag::Pair>(8, "ok");
        return choice.as<ChoiceTag::Pair>().template get<0>();
    }();
    static_assert(result == 8);
}

TEST(Choice, SwitchesAlignedSecondPayloadAtCompileTime) {
    struct alignas(64) Payload {
        int  value;
        int& drops;

        constexpr Payload(int value, int& drops) noexcept: value(value), drops(drops) {}
        Payload(Payload const&) = delete;
        Payload(Payload&&)      = delete;
        constexpr ~Payload() { ++drops; }
    };
    using Pair = rstd::Choice<rstd::choice_case<7, int>, rstd::choice_case<-3, Payload>>;
    static_assert(alignof(Pair) == alignof(Payload));
    static_assert(sizeof(Pair) == sizeof(Payload) + alignof(Payload));
    constexpr auto switch_tags = [] {
        int drops = 0;
        {
            auto pair = Pair::with<-3>(8, drops);
            if (pair.index() != 1 || pair.as<-3>().value != 8) return false;
            pair.set<7>(3);
            if (drops != 1 || pair.as<7>() != 3) return false;
            pair.set<-3>(4, drops);
            if (pair.as<-3>().value != 4) return false;
        }
        return drops == 2;
    };
    static_assert(switch_tags());
    EXPECT_TRUE(switch_tags());
}

TEST(Choice, SwitchesSparseTagsAcrossLargeGroups) {
    using Wide = decltype([]<std::size_t... I>(std::index_sequence<I...>) {
        using Cases = rstd::Choice<rstd::choice_case<10 + 3 * static_cast<int>(I), int>...>;
        return Cases::template with<10>(0);
    }(std::make_index_sequence<86> {}));
    static_assert(std::is_trivially_copyable_v<Wide>);
    static_assert(std::same_as<decltype(std::declval<Wide const&&>().as<265>()), int const&&>);
    static_assert(std::same_as<decltype(std::declval<Wide&&>().as<136>()), int&&>);
    constexpr auto exercise = [] {
        auto value = Wide::with<265>(5);
        if (value.index() != 85 || value.as<265>() != 5) return false;
        value.set<136>(6);
        auto copy = value;
        if (copy.index() != 42 || copy.as<136>() != 6) return false;
        value.set<139>(7);
        if (value.index() != 43 || value.which() != 139 || value.as<139>() != 7) return false;
        value.set<10>(8);
        return value.index() == 0 && value.as<10>() == 8 && copy.is<136>();
    };
    static_assert(exercise());
    EXPECT_TRUE(exercise());
}

TEST(Choice, CopiesMovesAndAssignsAcrossUnevenGroups) {
    using Cases = rstd::Choice<rstd::choice_case<9, TrackedPayload>,
                               rstd::choice_case<4, void>,
                               rstd::choice_case<11, int>,
                               rstd::choice_case<-5, TrackedPayload>,
                               rstd::choice_case<22, void>,
                               rstd::choice_case<13, int>,
                               rstd::choice_case<15, TrackedPayload>>;
    EXPECT_EQ(TrackedPayload::live, 0);
    {
        auto first = Cases::with<9>(1);
        auto last  = Cases::with<15>(2);
        auto copy  = last;
        first      = copy;
        EXPECT_EQ(first.as<15>().value, 2);
        copy.set<-5>(3);
        auto moved = std::move(copy);
        last       = std::move(moved);
        EXPECT_EQ(last.as<-5>().value, 3);
        first                = last;
        first.as<-5>().value = 4;
        last                 = std::move(first);
        EXPECT_EQ(std::as_const(last).as<-5>().value, 4);
        last.set<4>();
        EXPECT_TRUE(last.is<4>());
        EXPECT_EQ(TrackedPayload::live, 3);
    }
    EXPECT_EQ(TrackedPayload::live, 0);
}

#if defined(__cpp_exceptions)
TEST(Choice, ReusesStorageAfterFailedGroupedConstruction) {
    struct alignas(64) Payload {
        int& drops;
        explicit Payload(int& drops, bool fail): drops(drops) {
            if (fail) throw 17;
        }
        Payload(const Payload&) = delete;
        Payload(Payload&&)      = delete;
        ~Payload() { ++drops; }
    };
    using Cases = rstd::Choice<rstd::choice_case<1, Payload>,
                               rstd::choice_case<2, void>,
                               rstd::choice_case<3, int>,
                               rstd::choice_case<4, int>,
                               rstd::choice_case<5, Payload>>;
    static_assert(alignof(Cases) == alignof(Payload));
    static_assert(sizeof(Cases) == sizeof(Payload) + alignof(Payload));
    static_assert(! std::is_move_constructible_v<Cases>);
    int drops = 0;
    {
        auto value  = Cases::with<1>(drops, false);
        bool caught = false;
        try {
            value.set<5>(drops, true);
        } catch (int error) {
            caught = error == 17;
        }
        EXPECT_TRUE(caught);
        EXPECT_EQ(drops, 1);
        value.set<5>(drops, false);
        EXPECT_TRUE(value.is<5>());
        EXPECT_EQ(drops, 1);
    }
    EXPECT_EQ(drops, 2);
}
#endif

TEST(Choice, ReplacesTrivialPayloadsAcrossTags) {
    enum class Tag
    {
        Empty,
        First,
        Second
    };
    using Choice =
        rstd::Choice<RSTD_CHOICE_TYPES((Tag::Empty, void), (Tag::First, int), (Tag::Second, int))>;
    constexpr auto switch_tags = [] {
        auto value = Choice::with<Tag::Empty>();
        value.set<Tag::Second>(2);
        if (value.as<Tag::Second>() != 2) return false;
        value.set<Tag::First>(3);
        value.set<Tag::First>(4);
        if (value.as<Tag::First>() != 4) return false;
        value.set<Tag::Empty>();
        return value.is<Tag::Empty>();
    };
    static_assert(switch_tags());
    EXPECT_TRUE(switch_tags());
}

TEST(Choice, VisitsCasesWithTagsAndForwardedPayloads) {
    auto choice = DirectChoice::with<ChoiceTag::Number>(5);
    auto result = choice.visit([]<auto Tag>(rstd::choice_tag<Tag>, auto&&... payload) -> int {
        if constexpr (Tag == ChoiceTag::Empty) {
            return 0;
        } else {
            auto& value = std::get<0>(std::forward_as_tuple(payload...));
            if constexpr (Tag == ChoiceTag::Number) {
                if constexpr (! std::is_const_v<std::remove_reference_t<decltype(value)>>) {
                    value += 2;
                }
                return value;
            } else {
                return value.template get<0>();
            }
        }
    });

    EXPECT_EQ(result, 7);
    EXPECT_EQ(choice.as<ChoiceTag::Number>(), 7);

    choice.set<ChoiceTag::Empty>();
    EXPECT_EQ(choice.visit(NoexceptChoiceVisitor {}), 0);
}

TEST(Choice, VisitMutAcceptsMutableOnlyGenericVisitor) {
    auto choice = DuplicateChoice::with<DuplicateChoiceTag::First>(8);
    auto result = choice.visit_mut([]<auto Tag>(rstd::choice_tag<Tag>, auto& value) {
        value += Tag == DuplicateChoiceTag::First ? 2 : 4;
        return value;
    });

    EXPECT_EQ(result, 10);
    EXPECT_EQ(choice.as<DuplicateChoiceTag::First>(), 10);
}

TEST(Choice, VisitMutPreservesRvaluePayloads) {
    auto choice  = DuplicateChoice::with<DuplicateChoiceTag::Second>(8);
    auto visitor = []<auto Tag>(rstd::choice_tag<Tag>, auto&& value) -> decltype(auto) {
        return std::forward<decltype(value)>(value);
    };

    static_assert(std::same_as<decltype(std::move(choice).visit_mut(visitor)), int&&>);
    auto&& value = std::move(choice).visit_mut(visitor);
    EXPECT_EQ(value, 8);
}

TEST(Choice, DistinguishesCasesWithTheSamePayloadType) {
    auto choice = DuplicateChoice::with<DuplicateChoiceTag::Second>(8);
    auto result = choice.visit([]<auto Tag>(rstd::choice_tag<Tag>, int& value) -> int {
        if constexpr (Tag == DuplicateChoiceTag::First) return 1;
        return value;
    });

    EXPECT_EQ(result, 8);
}

TEST(Choice, PreservesVisitReferenceCategories) {
    auto choice  = DuplicateChoice::with<DuplicateChoiceTag::First>(11);
    auto visitor = []<auto Tag>(rstd::choice_tag<Tag>, auto&& value) -> decltype(auto) {
        return std::forward<decltype(value)>(value);
    };

    static_assert(std::same_as<decltype(choice.visit(visitor)), int&>);
    static_assert(std::same_as<decltype(std::as_const(choice).visit(visitor)), const int&>);
    static_assert(std::same_as<decltype(std::move(choice).visit(visitor)), int&&>);

    auto& value = choice.visit(visitor);
    value       = 13;
    EXPECT_EQ(choice.as<DuplicateChoiceTag::First>(), 13);
}

TEST(Choice, OwnsCopyMoveAndDestructionLifecycle) {
    enum class Tag
    {
        Tracked,
        Number
    };
    using Choice =
        rstd::Choice<RSTD_CHOICE_TYPES((Tag::Tracked, TrackedPayload), (Tag::Number, int))>;

    TrackedPayload::live         = 0;
    TrackedPayload::copies       = 0;
    TrackedPayload::moves        = 0;
    TrackedPayload::copy_assigns = 0;
    TrackedPayload::move_assigns = 0;

    {
        auto first = Choice::with<Tag::Tracked>(3);
        EXPECT_EQ(TrackedPayload::live, 1);

        auto copied = first;
        EXPECT_EQ(TrackedPayload::live, 2);
        EXPECT_EQ(TrackedPayload::copies, 1);

        auto moved = std::move(copied);
        EXPECT_EQ(TrackedPayload::live, 3);
        EXPECT_EQ(TrackedPayload::moves, 1);

        moved.set<Tag::Number>(7);
        EXPECT_EQ(TrackedPayload::live, 2);
        EXPECT_EQ(moved.as<Tag::Number>(), 7);
    }

    EXPECT_EQ(TrackedPayload::live, 0);
}

TEST(Choice, AssignsWithinAndAcrossActiveVariants) {
    enum class Tag
    {
        Tracked,
        Number
    };
    using Choice =
        rstd::Choice<RSTD_CHOICE_TYPES((Tag::Tracked, TrackedPayload), (Tag::Number, int))>;

    TrackedPayload::live         = 0;
    TrackedPayload::copies       = 0;
    TrackedPayload::moves        = 0;
    TrackedPayload::copy_assigns = 0;
    TrackedPayload::move_assigns = 0;

    {
        auto source = Choice::with<Tag::Tracked>(3);
        auto same   = Choice::with<Tag::Tracked>(5);
        auto other  = Choice::with<Tag::Number>(8);

        same = source;
        EXPECT_EQ(same.as<Tag::Tracked>().value, 3);
        EXPECT_EQ(TrackedPayload::copy_assigns, 1);

        other = source;
        EXPECT_EQ(other.as<Tag::Tracked>().value, 3);
        EXPECT_EQ(TrackedPayload::copies, 1);

        same = std::move(source);
        EXPECT_EQ(same.as<Tag::Tracked>().value, 3);
        EXPECT_EQ(TrackedPayload::move_assigns, 1);

        auto* source_alias = &source;
        [[unsafe]] { source = *source_alias; }
        EXPECT_TRUE(source.is<Tag::Tracked>());
        [[unsafe]] { source = std::move(*source_alias); }
        EXPECT_TRUE(source.is<Tag::Tracked>());
    }

    EXPECT_EQ(TrackedPayload::live, 0);
}

TEST(Choice, RejectsWrongActiveTagAccess) {
    auto choice = DirectChoice::with<ChoiceTag::Number>(3);
    EXPECT_DEATH((void)choice.as<ChoiceTag::Pair>(), "");
}

TEST(Enum, ConstructsAndReadsPayload) {
    auto message = Message::Move(3, 4);

    EXPECT_TRUE(message.is_Move());
    EXPECT_FALSE(message.is_Quit());
    EXPECT_EQ(message.tag(), Message::Tag::Move);
    EXPECT_EQ(message.index(), 1u);
    EXPECT_EQ(message.as_Move().x, 3);
    EXPECT_EQ(message.as_Move().y, 4);
}

TEST(Enum, MatchesByReference) {
    EXPECT_EQ(score(Message::Quit()), 0);
    EXPECT_EQ(score(Message::Move(5, 7)), 12);
    EXPECT_EQ(score(Message::Write("hello")), 5);
}

TEST(Enum, DefaultDoesNotRunAfterAnExplicitCase) {
    int  defaults = 0;
    auto score    = [&](const Color& color) {
        int result = -1;
        RSTD_MATCH(color) {
            RSTD_CASE(Red) {
                result = 1;
            }
            RSTD_CASE_DEFAULT {
                ++defaults;
                result = 9;
            }
        }
        return result;
    };
    EXPECT_EQ(score(Color::Red()), 1);
    EXPECT_EQ(defaults, 0);
    EXPECT_EQ(score(Color::Green()), 9);
    EXPECT_EQ(score(Color::Blue()), 9);
    EXPECT_EQ(defaults, 2);
}

TEST(Enum, DefaultPreservesNestedMatchesAndLoopControl) {
    int  evaluated = 0;
    int  completed = 0;
    int  defaults  = 0;
    auto next      = [&](int index) {
        ++evaluated;
        return index == 0 ? Color::Red() : Color::Blue();
    };
    for (int index = 0; index < 3; ++index) {
        RSTD_MATCH(next(index)) {
            RSTD_CASE(Red) {
                continue;
            }
            RSTD_CASE_DEFAULT {
                RSTD_MATCH(Message::Move(index, 4)) {
                    RSTD_CASE_PAYLOAD(Move, payload) {
                        defaults += payload.x;
                    }
                    RSTD_CASE_DEFAULT {
                        defaults = -100;
                    }
                }
                break;
            }
        }
        ++completed;
    }
    EXPECT_EQ(evaluated, 3);
    EXPECT_EQ(completed, 2);
    EXPECT_EQ(defaults, 3);
}

TEST(Enum, DefaultPreservesMoveOnlyPayloadAndMatchLifetime) {
    auto                 box = Box::Value(std::make_unique<int>(42));
    std::unique_ptr<int> taken;
    RSTD_MATCH(std::move(box)) {
        RSTD_CASE(Value, value) {
            taken = std::move(value);
        }
        RSTD_CASE_DEFAULT {
            taken = nullptr;
        }
    }
    ASSERT_NE(taken, nullptr);
    EXPECT_EQ(*taken, 42);
}

TEST(Enum, MatchesWholePayload) {
    auto message = Message::Write("payload");
    int  result  = 0;

    RSTD_MATCH(message) {
        RSTD_CASE(Quit) {
            result = 0;
        }
        RSTD_CASE(Move, x, y) {
            result = x + y;
        }
        RSTD_CASE_PAYLOAD(Write, payload) {
            result = static_cast<int>(payload.text.size());
        }
    }

    EXPECT_EQ(result, 7);
}

TEST(Enum, ReplacesVariantThroughGeneratedInterface) {
    auto message = Message::Quit();

    message.replace_Move(2, 5);
    ASSERT_TRUE(message.is_Move());
    EXPECT_EQ(message.as_Move().x, 2);
    EXPECT_EQ(message.as_Move().y, 5);

    message.replace_Write("done");
    ASSERT_TRUE(message.is_Write());
    EXPECT_EQ(message.as_Write().text, "done");
}

TEST(Enum, SupportsMoveOnlyPayload) {
    static_assert(! std::copy_constructible<Box>);
    static_assert(std::move_constructible<Box>);

    auto                 box = Box::Value(std::make_unique<int>(42));
    std::unique_ptr<int> taken;

    RSTD_MATCH(std::move(box)) {
        RSTD_CASE(Empty) {
        }
        RSTD_CASE(Value, value) {
            taken = std::move(value);
        }
    }

    ASSERT_NE(taken, nullptr);
    EXPECT_EQ(*taken, 42);
}

TEST(Enum, VisitsWithGenericCallable) {
    auto message = Message::Move(4, 6);
    auto score   = message.visit([]<auto Tag>(rstd::choice_tag<Tag>, auto&&... payload) -> int {
        if constexpr (Tag == Message::Tag::Quit) {
            return 0;
        } else {
            auto&& value = std::get<0>(std::forward_as_tuple(payload...));
            if constexpr (Tag == Message::Tag::Move) {
                return value.x + value.y;
            } else {
                return static_cast<int>(value.text.size());
            }
        }
    });
    EXPECT_EQ(score, 10);

    auto color       = Color::Blue();
    auto color_value = color.visit([]<auto Tag>(rstd::choice_tag<Tag>) -> int {
        if constexpr (Tag == Color::Tag::Red) return 1;
        if constexpr (Tag == Color::Tag::Green) return 2;
        return 3;
    });
    EXPECT_EQ(color_value, 3);
}

TEST(Enum, VisitMutAcceptsMutableOnlyGenericVisitor) {
    auto message = Message::Move(4, 6);
    auto score   = message.visit_mut([]<auto Tag>(rstd::choice_tag<Tag>, auto&... payload) -> int {
        if constexpr (Tag == Message::Tag::Quit) {
            return 0;
        } else {
            auto& value = std::get<0>(std::forward_as_tuple(payload...));
            if constexpr (Tag == Message::Tag::Move) {
                value.x += 3;
                return value.x + value.y;
            } else {
                value.text += "!";
                return static_cast<int>(value.text.size());
            }
        }
    });

    EXPECT_EQ(score, 13);
    EXPECT_EQ(message.as_Move().x, 7);
}

TEST(Enum, MovesPayloadThroughRvalueVisit) {
    auto box   = Box::Value(std::make_unique<int>(17));
    auto value = std::move(box).visit(
        []<auto Tag>(rstd::choice_tag<Tag>, auto&&... payload) -> std::unique_ptr<int> {
            if constexpr (Tag == Box::Tag::Empty) {
                return {};
            } else {
                auto&& value = std::get<0>(std::forward_as_tuple(payload...));
                if constexpr (std::is_const_v<std::remove_reference_t<decltype(value)>>) {
                    return {};
                } else {
                    return std::move(value.value);
                }
            }
        });

    ASSERT_NE(value, nullptr);
    EXPECT_EQ(*value, 17);
}

TEST(Enum, SupportsTemplateEnum) {
    auto value = Maybe<int>::Some(9);
    auto none  = Maybe<int>::None();

    EXPECT_TRUE(value.is_Some());
    EXPECT_TRUE(none.is_None());
    EXPECT_EQ(value.as_Some().value, 9);
}

TEST(Enum, SupportsDefaultVariant) {
    static_assert(std::default_initializable<DefaultMessage>);
    static_assert(std::default_initializable<DefaultMaybe<int>>);
    static_assert(std::default_initializable<DefaultColor>);
    static_assert(std::default_initializable<DefaultPoints>);

    DefaultMessage message;
    EXPECT_TRUE(message.is_Quit());
    EXPECT_EQ(message.tag(), DefaultMessage::Tag::Quit);

    DefaultMaybe<int> maybe;
    EXPECT_TRUE(maybe.is_None());

    DefaultColor color;
    EXPECT_TRUE(color.is_Green());
    EXPECT_EQ(color.tag(), DefaultColor::Tag::Green);

    DefaultPoints points;
    EXPECT_TRUE(points.is_Points());
    EXPECT_EQ(points.as_Points().value, 5);
}

TEST(Enum, SupportsTagOnlyEnum) {
    static_assert(sizeof(Color) == sizeof(rstd::u8));

    auto color = Color::Red();
    EXPECT_TRUE(color.is_Red());
    EXPECT_FALSE(color.is_Green());
    EXPECT_EQ(color.tag(), Color::Tag::Red);
    EXPECT_EQ(color.index(), 0u);
    EXPECT_EQ(color_score(color), 1);

    color.replace_Blue();
    EXPECT_TRUE(color.is_Blue());
    EXPECT_EQ(color.tag(), Color::Tag::Blue);
    EXPECT_EQ(color.index(), 2u);
    EXPECT_EQ(color_score(color), 3);
}

TEST(Enum, SupportsCustomClassWithInlineParts) {
    InlineScore idle;
    auto        score = InlineScore::Points(6);

    EXPECT_TRUE(idle.is_Idle());
    EXPECT_EQ(idle.score(), 0);

    EXPECT_TRUE(score.is_Points());
    EXPECT_EQ(score.score(), 12);

    score.set_multiplier(3);
    EXPECT_EQ(score.score(), 18);

    score.replace_Idle();
    EXPECT_TRUE(score.is_Idle());
    EXPECT_EQ(score.score(), 0);
}

TEST(Enum, SupportsInheritanceAndFactoryOverloads) {
    auto extended = ExtendedMessage::Value(5);
    EXPECT_EQ(extended.total(), 9);

    auto overloaded = OverloadedFactory::Value('A');
    EXPECT_EQ(overloaded.as_Value().value, 65);
}

TEST(Enum, ReplaceBuildsTemporaryBeforeDestroyingCurrentPayload) {
    static_assert(! rstd::mtp::noex_init<NoThrowMovePayload, FallibleArg>);
    static_assert(rstd::mtp::noex_move<NoThrowMovePayload>);

    {
        enum class Tag
        {
            Value
        };
        using Choice = rstd::Choice<RSTD_CHOICE_TYPES((Tag::Value, NoThrowMovePayload))>;
        auto storage = Choice::with<Tag::Value>(FallibleArg { 1 });

        NoThrowMovePayload::live_payloads_during_create = -1;
        storage.set<Tag::Value>(FallibleArg { 2 });

        EXPECT_TRUE(storage.is<Tag::Value>());
        EXPECT_EQ(storage.as<Tag::Value>().value, 2);
        EXPECT_EQ(NoThrowMovePayload::live_payloads_during_create, 1);
        EXPECT_EQ(NoThrowMovePayload::live_payloads, 1);
    }

    EXPECT_EQ(NoThrowMovePayload::live_payloads, 0);
}
