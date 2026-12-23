#include <rstd/test/gtest.hpp>

import rstd.parse.core;
import rstd.parse.alloc;

using namespace rstd::literals;
using namespace rstd::parse;
using namespace rstd::prelude;

template<typename T, typename Range>
concept CanView = requires(const Cursor<T>& cursor, Range span) { cursor.view(span); };

static_assert(CanView<u8, ByteSpan>);
static_assert(! CanView<u8, Utf16Span>);
static_assert(! CanView<int, ByteSpan>);
static_assert(CanView<int, UnitSpan<int>>);

TEST(Parse, LineIndexUsesPhysicalOffsetsAndCanBeReused) {
    LineIndex<u8, u32> lines;
    EXPECT_EQ(lines.line_count(), usize(1));
    EXPECT_EQ(lines.position(usize()), SourcePosition {});
    EXPECT_TRUE(lines.content_span({}, usize()).is_empty());
    auto input = "中\r\n\ra\n"_str.as_bytes();
    lines.update(input);
    ASSERT_EQ(lines.line_count(), usize(4));
    EXPECT_EQ(lines.line_start(usize(1)), usize(5));
    EXPECT_EQ(lines.line_start(usize(3)), input.len());
    EXPECT_EQ(lines.content_span(input, usize()), (ByteSpan { usize(), usize(3) }));
    EXPECT_TRUE(lines.content_span(input, usize(1)).is_empty());
    EXPECT_EQ(lines.content_span(input, usize(2)), (ByteSpan { usize(6), usize(7) }));
    EXPECT_TRUE(lines.content_span(input, usize(3)).is_empty());
    EXPECT_EQ(lines.position(usize(4)), (SourcePosition { usize(1), usize(5) }));
    EXPECT_EQ(lines.position(input.len()), (SourcePosition { usize(4), usize(1) }));
    EXPECT_EQ(lines.used_bytes(), usize(3 * sizeof(u32)));
    auto             capacity = lines.retained_bytes();
    PositionedCursor cursor { Input<u8>(input) };
    EXPECT_EQ(cursor.text(lines.content_span(input, usize())).unwrap(), "中"_str);
    for (usize offset {}; offset <= input.len(); ++offset) {
        EXPECT_EQ(lines.prefix_position(input, offset), cursor.source_position());
        (void)cursor.take();
    }
    lines.update("abc"_str.as_bytes());
    EXPECT_EQ(lines.line_count(), usize(1));
    EXPECT_EQ(lines.used_bytes(), usize());
    EXPECT_EQ(lines.retained_bytes(), capacity);
    EXPECT_DEATH((void)lines.line_at(usize(4)), "offset is out of bounds");
    EXPECT_DEATH((void)lines.line_start(usize(1)), "line number is out of bounds");
    EXPECT_DEATH((void)lines.content_span(input, usize()), "source length mismatch");
}

TEST(Parse, LfOnlyIndexAgreesWithUntrackedCursor) {
    auto                                 text = "\r\nx\ry\n"_str;
    TextCursor                           cursor(text_input(text));
    LineIndex<u8, usize, LineBreaks::Lf> lines(text.as_bytes());
    EXPECT_EQ(lines.content_span(text.as_bytes(), usize()), (ByteSpan { usize(), usize(1) }));
    for (usize i {}; i <= text.len(); ++i) {
        EXPECT_EQ(lines.position(i), cursor.source_position(i));
        EXPECT_EQ(lines.prefix_position(text.as_bytes(), i), cursor.source_position(i));
    }
}

TEST(Parse, LineIndexPreservesUtf16UnitsAndExtraTerminators) {
    auto           units = array<u16, 8> { u16(0xd801), u16(0x2028), u16(0xdc00), u16(0x2029),
                                           u16('\r'),   u16('\n'),   u16(0xd800), u16(0xdc00) };
    LineIndex<u16> lines;
    lines.update(units.as_slice(), [](u16 unit) {
        return unit == u16(0x2028) || unit == u16(0x2029);
    });
    ASSERT_EQ(lines.line_count(), usize(4));
    EXPECT_EQ(lines.content_span(units.as_slice(), usize(1)), (Utf16Span { usize(2), usize(3) }));
    EXPECT_TRUE(lines.content_span(units.as_slice(), usize(2)).is_empty());
    EXPECT_EQ(lines.prefix_position(units.as_slice(), usize(5)),
              (SourcePosition { usize(4), usize(1) }));
    EXPECT_EQ(lines.position(units.len()), (SourcePosition { usize(4), usize(3) }));
    Cursor<u16> cursor { Input<u16>(units.as_slice()) };
    auto        begin = cursor.checkpoint();
    ASSERT_TRUE(cursor.advance(usize(1)));
    auto span = cursor.unit_span_from(begin);
    EXPECT_EQ(span.untyped(), cursor.span_from(begin));
    EXPECT_EQ(cursor.view(span)[usize()], u16(0xd801));
}

TEST(Parse, CommitUsesFailedBranchDespiteEarlierReads) {
    auto         id   = RuleId("part"_str);
    auto         rule = choice(id, text(id, "abcdefx"_str), commit(id, text(id, "ax"_str)));
    BasicAdapter adapter;
    NoopObserver observer;
    Driver       driver(text_input("abcdefg"_str), adapter, observer);
    auto         result = driver.apply(rule);
    ASSERT_TRUE(result.is_err());
    EXPECT_EQ(result.unwrap_err().span.begin, usize(2));
    EXPECT_EQ(driver.cursor().position(), usize());
    EXPECT_EQ(driver.cursor().furthest_position(), usize(7));

    auto probe    = lookahead(id, text(id, "abcdefg"_str));
    auto sequence = commit(id, seq(id, rstd::move(probe), text(id, "z"_str)));
    auto next     = driver.apply(sequence);
    ASSERT_TRUE(next.is_err());
    EXPECT_EQ(next.unwrap_err().span.begin, usize(1));

    auto negative = commit(id, not_at(id, text(id, "abcdefg"_str)));
    auto blocked  = driver.apply(negative);
    ASSERT_TRUE(blocked.is_err());
    EXPECT_EQ(blocked.unwrap_err().span.begin, usize());
    EXPECT_EQ(driver.cursor().furthest_position(), usize(7));
}

TEST(Parse, CommitMergesOnlyAlternativesThatAllFailed) {
    auto id     = RuleId("part"_str);
    auto both   = commit(id, choice(id, text(id, "abcd"_str), text(id, "x"_str)));
    auto result = parse(text_input("abc"_str), both);
    ASSERT_TRUE(result.is_err());
    EXPECT_EQ(result.unwrap_err().span.begin, usize(3));
    auto prefix   = choice(id, text(id, "abcd"_str), text(id, "a"_str));
    auto sequence = commit(id, seq(id, rstd::move(prefix), text(id, "x"_str)));
    auto later    = parse(text_input("abc"_str), sequence);
    ASSERT_TRUE(later.is_err());
    EXPECT_EQ(later.unwrap_err().span.begin, usize(2));
}

TEST(Parse, CompleteInputLiteralDoesNotDistinguishTruncationFromMismatch) {
    auto rule   = text(RuleId("terminator"_str), "\r\n"_str);
    auto inputs = array<ref<str>, 3> { ""_str, "\r"_str, "\rx"_str };
    for (auto input : inputs) {
        BasicAdapter adapter;
        NoopObserver observer;
        Driver       driver(text_input(input), adapter, observer);
        auto         result = driver.apply(rule);
        ASSERT_TRUE(result.is_ok());
        EXPECT_TRUE(result->is_none());
        EXPECT_EQ(driver.cursor().position(), usize());
    }
    auto complete = parse(text_input("\r\n"_str), rule);
    ASSERT_TRUE(complete.is_ok());
    ASSERT_TRUE(complete->is_some());
    EXPECT_EQ(complete->unwrap(), (Span { usize(), usize(2) }));
}

TEST(Parse, CompleteInputChoiceMayAcceptShorterPrefixAtBufferEnd) {
    auto rule        = choice(RuleId("choice"_str),
                              text(RuleId("long"_str), "ab"_str),
                              text(RuleId("short"_str), "a"_str));
    auto short_input = parse(text_input("a"_str), rule);
    ASSERT_TRUE(short_input.is_ok());
    ASSERT_TRUE(short_input->is_some());
    EXPECT_EQ(short_input->unwrap().len(), usize(1));
    auto full_input = parse(text_input("ab"_str), rule);
    ASSERT_TRUE(full_input.is_ok());
    ASSERT_TRUE(full_input->is_some());
    EXPECT_EQ(full_input->unwrap().len(), usize(2));
}

TEST(Parse, CompleteInputEndMeansSliceEndNotTransportEof) {
    auto rule =
        seq(RuleId("terminated"_str), text(RuleId("prefix"_str), "a"_str), end(RuleId("end"_str)));
    auto at_end = parse(text_input("a"_str), rule);
    ASSERT_TRUE(at_end.is_ok());
    EXPECT_TRUE(at_end->is_some());
    auto extended = parse(text_input("ab"_str), rule);
    ASSERT_TRUE(extended.is_ok());
    EXPECT_TRUE(extended->is_none());
}

TEST(Parse, ReplayingGrowingSlicesRepeatsPredicateWork) {
    auto input  = "aaaaaaaa"_str;
    int  visits = 0;
    auto rule =
        repeat_one_fixed<8>(RuleId("letters"_str), atomic(RuleId("letter"_str), [&](u8 byte) {
                                ++visits;
                                return byte == u8('a');
                            }));
    for (usize size(1); size <= input.len(); ++size) {
        [[unsafe]] {
            auto prefix = Input<u8>(slice<u8>::from_raw_parts(input.as_bytes().as_raw_ptr(), size));
            auto result = parse(prefix, rule);
            ASSERT_TRUE(result.is_ok());
            ASSERT_TRUE(result->is_some());
            EXPECT_EQ(result->unwrap().len(), size);
        }
    }
    EXPECT_EQ(visits, 36);
    visits      = 0;
    auto result = parse(text_input(input), rule);
    ASSERT_TRUE(result.is_ok());
    ASSERT_TRUE(result->is_some());
    EXPECT_EQ(visits, 8);
}

TEST(Parse, ParentMismatchRewindsInputButNotMappingSideEffects) {
    int  calls  = 0;
    auto mapped = map(RuleId("mapped"_str), text(RuleId("prefix"_str), "a"_str), [&](Span span) {
        ++calls;
        return span;
    });
    auto rule =
        seq(RuleId("sequence"_str), rstd::move(mapped), text(RuleId("suffix"_str), "b"_str));
    BasicAdapter adapter;
    NoopObserver observer;
    Driver       driver(text_input("a"_str), adapter, observer);
    auto         result = driver.apply(rule);
    ASSERT_TRUE(result.is_ok());
    EXPECT_TRUE(result->is_none());
    EXPECT_EQ(driver.cursor().position(), usize());
    EXPECT_EQ(calls, 1);
}

TEST(Parse, SuccessfulPrefixLeavesFollowingMessageInCursor) {
    auto         rule = text(RuleId("line"_str), "a\r\n"_str);
    BasicAdapter adapter;
    NoopObserver observer;
    Driver       driver(text_input("a\r\na\r\n"_str), adapter, observer);
    auto         first = driver.apply(rule);
    ASSERT_TRUE(first.is_ok());
    ASSERT_TRUE(first->is_some());
    EXPECT_EQ(first->unwrap(), (Span { usize(), usize(3) }));
    EXPECT_EQ(driver.cursor().remaining_text().unwrap(), "a\r\n"_str);
    auto second = driver.apply(rule);
    ASSERT_TRUE(second.is_ok());
    ASSERT_TRUE(second->is_some());
    EXPECT_EQ(second->unwrap(), (Span { usize(3), usize(6) }));
    EXPECT_TRUE(driver.cursor().is_eof());
}

TEST(Parse, PositionedCursorRestoresNewlineState) {
    PositionedCursor cursor(text_input("a\r\nb\rc\n"_str));
    auto             start = cursor.checkpoint();
    ASSERT_TRUE(cursor.advance(usize(2)));
    EXPECT_EQ(cursor.source_position(), (SourcePosition { usize(2), usize(1) }));
    auto after_cr = cursor.checkpoint();
    EXPECT_FALSE(cursor.advance(cursor.len()));
    EXPECT_EQ(cursor.position(), usize(2));
    EXPECT_EQ(cursor.source_position(), (SourcePosition { usize(2), usize(1) }));
    ASSERT_TRUE(consume_literal(cursor, "\nb\rc\n"_str).is_some());
    EXPECT_EQ(cursor.source_position(), (SourcePosition { usize(4), usize(1) }));
    EXPECT_TRUE(cursor.is_eof());
    EXPECT_FALSE(cursor.advance(usize(1)));
    EXPECT_TRUE(cursor.take().is_none());
    EXPECT_EQ(cursor.source_position(), (SourcePosition { usize(4), usize(1) }));
    cursor.rewind(after_cr);
    ASSERT_TRUE(cursor.take().is_some());
    EXPECT_EQ(cursor.source_position(), (SourcePosition { usize(2), usize(1) }));
    cursor.rewind(after_cr);
    EXPECT_TRUE(consume_literal(cursor, "\nx"_str).is_none());
    EXPECT_EQ(cursor.position(), usize(2));
    EXPECT_EQ(cursor.source_position(), (SourcePosition { usize(2), usize(1) }));
    cursor.rewind(start);
    EXPECT_EQ(cursor.source_position(), SourcePosition {});
    EXPECT_EQ(cursor.furthest_position(), cursor.len());
    ASSERT_TRUE(cursor.advance(cursor.len()));
    EXPECT_EQ(cursor.source_position(), (SourcePosition { usize(4), usize(1) }));
}

TEST(Parse, SingleLineAdvancePreservesBoundariesAndCarriageReturnState) {
    PositionedCursor cursor(text_input("\rX\n"_str));
    ASSERT_TRUE(cursor.advance(usize(1)));
    auto start = cursor.checkpoint();
    EXPECT_FALSE(cursor.advance_single_line_unchecked(usize(3)));
    EXPECT_EQ(cursor.position(), usize(1));
    EXPECT_TRUE(cursor.advance_single_line_unchecked(usize()));
    EXPECT_TRUE(cursor.advance_single_line_unchecked(usize(1)));
    EXPECT_EQ(cursor.source_position(), (SourcePosition { usize(2), usize(2) }));
    ASSERT_TRUE(cursor.advance(usize(1)));
    EXPECT_EQ(cursor.source_position(), (SourcePosition { usize(3), usize(1) }));
    cursor.rewind(start);
    EXPECT_EQ(cursor.source_position(), (SourcePosition { usize(2), usize(1) }));
    EXPECT_EQ(cursor.furthest_position(), usize(3));
}

TEST(Parse, PositionedCursorBatchAndByteConsumptionAgree) {
    TextCursor legacy(text_input("a\rb"_str));
    ASSERT_TRUE(legacy.advance(usize(2)));
    EXPECT_EQ(legacy.source_position(), (SourcePosition { usize(1), usize(3) }));
    PositionedCursor empty(text_input(""_str));
    EXPECT_TRUE(empty.is_eof());
    EXPECT_TRUE(empty.advance(usize()));
    EXPECT_FALSE(empty.advance(usize(1)));
    EXPECT_EQ(empty.source_position(), SourcePosition {});
    auto             input = text_input("\r\n\r\n中\n\rX"_str);
    PositionedCursor bytes(input);
    PositionedCursor batch(input);
    for (usize offset {}; offset <= input.len(); ++offset) {
        EXPECT_EQ(bytes.source_position(), batch.source_position(offset));
        if (! bytes.is_eof()) (void)bytes.take();
    }
    ASSERT_TRUE(batch.advance(input.len()));
    EXPECT_EQ(bytes.source_position(), batch.source_position());
    auto begin = batch.checkpoint();
    EXPECT_EQ(consume_while(batch,
                            [](u8) {
                                return true;
                            })
                  .len(),
              usize());
    EXPECT_EQ(batch.span_from(begin).len(), usize());
    EXPECT_TRUE(batch.advance(usize()));

    PositionedCursor other(input);
    EXPECT_DEATH(other.rewind(begin), "checkpoint belongs to another cursor");
    EXPECT_DEATH((void)other.span_from(begin), "invalid parse checkpoint span");
}

TEST(Parse, TextViewsValidateBytesAndCodepointBoundaries) {
    TextCursor text_cursor(text_input("a中z"_str));
    auto       valid = text_cursor.text({ usize(1), usize(4) });
    ASSERT_TRUE(valid.is_ok());
    EXPECT_EQ(*valid, "中"_str);
    [[unsafe]] { EXPECT_EQ(valid->as_bytes().as_raw_ptr(), text_cursor.input().as_raw_ptr() + 1); }
    EXPECT_TRUE(text_cursor.text({ usize(1), usize(3) }).is_err());
    EXPECT_TRUE(text_cursor.text({ usize(2), usize(4) }).is_err());
    EXPECT_TRUE(text_cursor.text({ usize(2), usize(2) }).is_err());
    EXPECT_TRUE(text_cursor.text({ usize(4), usize(4) }).is_ok());
    ASSERT_TRUE(text_cursor.advance(usize(2)));
    EXPECT_TRUE(text_cursor.remaining_text().is_err());

    auto       raw = array<u8, 4> { u8('a'), u8(0xff), u8(0xe4), u8(0xb8) };
    TextCursor bytes(Input<u8>(raw.as_slice()));
    EXPECT_TRUE(bytes.remaining_text().is_err());
    EXPECT_EQ(bytes.text({ usize(), usize(1) }).unwrap(), "a"_str);
    EXPECT_TRUE(bytes.text({ usize(2), usize(4) }).is_err());
    auto begin = bytes.checkpoint();
    EXPECT_EQ(consume_while(bytes,
                            [](u8) {
                                return true;
                            })
                  .len(),
              raw.len());
    EXPECT_EQ(bytes.consumed(begin).len(), raw.len());
    EXPECT_TRUE(bytes.consumed_text(begin).is_err());
    EXPECT_TRUE(bytes.remaining_text().is_ok());
}

static_assert([] {
    PositionedCursor cursor(text_input("x\r\n"_str));
    (void)cursor.advance(usize(2));
    auto checkpoint = cursor.checkpoint();
    (void)cursor.take();
    cursor.rewind(checkpoint);
    (void)cursor.take();
    return cursor.source_position() == SourcePosition { usize(2), usize(1) };
}());

namespace
{

struct Observer {
    int starts {};
    int successes {};
    int mismatches {};
    int errors {};

    void start(RuleId, rstd::usize) noexcept { ++starts; }
    void success(RuleId, Span) noexcept { ++successes; }
    void mismatch(RuleId, rstd::usize) noexcept { ++mismatches; }
    void error(RuleId, const ParseError&) noexcept { ++errors; }
};

struct StalledRule {
    using value_type               = Span;
    static constexpr bool nullable = false;

    constexpr auto id() const noexcept -> RuleId { return RuleId("stalled"_str); }

    template<typename T, typename Adapter, typename ObserverType>
    auto match(Driver<T, Adapter, ObserverType>& driver)
        -> Match<Span, typename Adapter::error_type> {
        auto position = driver.cursor().position();
        return rstd::Ok(rstd::Some(Span { .begin = position, .end = position }));
    }
};

} // namespace

TEST(Parse, OrderedChoiceRewindsConsumedInput) {
    auto     first  = text(RuleId("first"_str), "abx"_str);
    auto     second = text(RuleId("second"_str), "abc"_str);
    auto     rule   = choice(RuleId("choice"_str), rstd::move(first), rstd::move(second));
    Observer observer;

    auto result = parse(text_input("abc"_str), SourceId("fixture"_str), rule, observer);

    ASSERT_TRUE(result.is_ok());
    ASSERT_TRUE(result->is_some());
    EXPECT_EQ(result->unwrap().begin, rstd::usize());
    EXPECT_EQ(result->unwrap().end, rstd::usize(3));
    EXPECT_GT(observer.mismatches, 0);
    EXPECT_EQ(observer.starts, observer.successes + observer.mismatches + observer.errors);
}

TEST(Parse, CommitStopsOrderedChoice) {
    auto     prefix    = text(RuleId("prefix"_str), "abx"_str);
    auto     committed = commit(RuleId("committed"_str), rstd::move(prefix));
    auto     fallback  = text(RuleId("fallback"_str), "abc"_str);
    auto     rule      = choice(RuleId("choice"_str), rstd::move(committed), rstd::move(fallback));
    Observer observer;

    auto result = parse(text_input("abc"_str), SourceId("fixture"_str), rule, observer);

    ASSERT_TRUE(result.is_err());
    auto error = rstd::move(result).unwrap_err();
    EXPECT_EQ(error.diagnostic().kind(), ErrorKind::Expected);
    EXPECT_EQ(error.diagnostic().span(), (Span { .begin = rstd::usize(3), .end = rstd::usize(3) }));
    ASSERT_TRUE(error.diagnostic().expected().is_some());
    EXPECT_EQ(*error.diagnostic().expected(), "prefix"_str);
    EXPECT_EQ(observer.starts, observer.successes + observer.mismatches + observer.errors);
}

TEST(Parse, RepeatAndOptionalOwnTheirValues) {
    auto digit  = atomic(RuleId("digit"_str), ascii::digit);
    auto digits = repeat_one(RuleId("digits"_str), rstd::move(digit));
    auto sign   = optional(RuleId("sign"_str), text(RuleId("minus"_str), "-"_str));
    auto rule   = seq(RuleId("number"_str), rstd::move(sign), rstd::move(digits));

    auto result = parse(text_input("-42x"_str), SourceId("fixture"_str), rule);

    ASSERT_TRUE(result.is_ok());
    ASSERT_TRUE(result->is_some());
    auto value = result->unwrap();
    EXPECT_TRUE(rstd::get<0>(value).is_some());
    EXPECT_EQ(rstd::get<1>(value).len(), rstd::usize(2));
}

TEST(Parse, TokenInputUsesTheSameDriver) {
    int  tokens[] { 1, 2, 3 };
    auto token = atomic(RuleId("two"_str), [](int value) {
        return value == 2;
    });
    auto any   = atomic(RuleId("any"_str), [](int) {
        return true;
    });
    auto rule  = seq(RuleId("tokens"_str), rstd::move(any), rstd::move(token));

    [[unsafe]] {
        auto input  = Input<int>(rstd::slice<int>::from_raw_parts(tokens, rstd::usize(3)));
        auto result = parse(input, SourceId("tokens"_str), rule);

        ASSERT_TRUE(result.is_ok());
        ASSERT_TRUE(result->is_some());
        EXPECT_EQ(rstd::get<1>(result->unwrap()).begin, rstd::usize(1));
        EXPECT_EQ(rstd::get<1>(result->unwrap()).end, rstd::usize(2));
    }
}

TEST(Parse, SourcePositionUsesUtf8ByteOffsets) {
    auto       input = text_input("a\n中"_str);
    TextCursor cursor(input);
    (void)cursor.take();
    (void)cursor.take();
    (void)cursor.take();

    EXPECT_EQ(cursor.position(), rstd::usize(3));
    EXPECT_EQ(cursor.source_position(cursor.position()),
              (SourcePosition { .line = rstd::usize(2), .column = rstd::usize(2) }));
}

TEST(Parse, CursorOwnsLookaheadSpansAndConsumedViews) {
    TextCursor cursor(text_input("ab\nc"_str));
    auto       begin = cursor.checkpoint();

    ASSERT_TRUE(cursor.peek(rstd::usize(1)).is_some());
    EXPECT_EQ(cursor.peek(rstd::usize(1))->get(), rstd::u8('b'));
    EXPECT_EQ(cursor.len(), rstd::usize(4));
    EXPECT_EQ(cursor.remaining(), rstd::usize(4));

    (void)cursor.take();
    (void)cursor.take();
    EXPECT_EQ(cursor.consumed_text(begin).unwrap(), "ab"_str);
    EXPECT_EQ(cursor.view(cursor.span_from(begin)).len(), rstd::usize(2));
    EXPECT_EQ(cursor.remaining(), rstd::usize(2));
    EXPECT_EQ(cursor.source_position(),
              (SourcePosition { .line = rstd::usize(1), .column = rstd::usize(3) }));

    (void)cursor.take();
    EXPECT_EQ(cursor.source_position(),
              (SourcePosition { .line = rstd::usize(2), .column = rstd::usize(1) }));
    cursor.rewind(begin);
    EXPECT_EQ(cursor.position(), rstd::usize());
    EXPECT_EQ(cursor.furthest_position(), rstd::usize(3));
}

TEST(Parse, DelimitedAndSeparatedKeepOnlyValues) {
    auto item  = atomic(RuleId("item"_str), [](rstd::u8 value) {
        return value >= rstd::u8('a') && value <= rstd::u8('z');
    });
    auto comma = text(RuleId("comma"_str), ","_str);
    auto items = separated_one(RuleId("items"_str), rstd::move(item), rstd::move(comma));
    auto rule  = delimited(RuleId("list"_str),
                           text(RuleId("open"_str), "["_str),
                           rstd::move(items),
                           text(RuleId("close"_str), "]"_str));

    auto result = parse(text_input("[a,b,c]"_str), SourceId("fixture"_str), rule);

    ASSERT_TRUE(result.is_ok());
    ASSERT_TRUE(result->is_some());
    EXPECT_EQ(result->unwrap().len(), rstd::usize(3));
}

TEST(Parse, SeparatedDoesNotConsumeTrailingSeparator) {
    auto           item  = text(RuleId("item"_str), "a"_str);
    auto           comma = text(RuleId("comma"_str), ","_str);
    auto           rule  = separated_one(RuleId("items"_str), rstd::move(item), rstd::move(comma));
    NoopObserver   observer;
    RuntimeAdapter adapter(SourceId("fixture"_str));
    Driver         driver(text_input("a,"_str), adapter, observer);

    auto result = driver.apply(rule);

    ASSERT_TRUE(result.is_ok());
    ASSERT_TRUE(result->is_some());
    EXPECT_EQ(result->unwrap().len(), rstd::usize(1));
    EXPECT_EQ(driver.cursor().position(), rstd::usize(1));
}

TEST(Parse, LookaheadRulesNeverConsumeInput) {
    auto positive = lookahead(RuleId("positive"_str), text(RuleId("prefix"_str), "ab"_str));
    auto negative = not_at(RuleId("negative"_str), text(RuleId("excluded"_str), "x"_str));
    auto prefix   = seq(RuleId("predicates"_str), rstd::move(positive), rstd::move(negative));
    auto rule = seq(RuleId("input"_str), rstd::move(prefix), text(RuleId("value"_str), "ab"_str));

    auto result = parse(text_input("ab"_str), SourceId("fixture"_str), rule);

    ASSERT_TRUE(result.is_ok());
    ASSERT_TRUE(result->is_some());
    EXPECT_EQ(rstd::get<1>(result->unwrap()).begin, rstd::usize());
    EXPECT_EQ(rstd::get<1>(result->unwrap()).end, rstd::usize(2));
}

TEST(Parse, FailedSemanticBranchDoesNotPublishAValue) {
    int  calls  = 0;
    auto first  = map(RuleId("first-value"_str), text(RuleId("first"_str), "abx"_str), [&](Span) {
        ++calls;
        return 1;
    });
    auto second = map(RuleId("second-value"_str), text(RuleId("second"_str), "abc"_str), [&](Span) {
        ++calls;
        return 2;
    });
    auto rule   = choice(RuleId("choice"_str), rstd::move(first), rstd::move(second));

    auto result = parse(text_input("abc"_str), SourceId("fixture"_str), rule);

    ASSERT_TRUE(result.is_ok());
    ASSERT_TRUE(result->is_some());
    EXPECT_EQ(result->unwrap(), 2);
    EXPECT_EQ(calls, 1);
}

TEST(Parse, RepeatRejectsAFalseProgressDeclarationAtRuntime) {
    auto rule = repeat(RuleId("repeat"_str), StalledRule {});

    auto result = parse(text_input("input"_str), SourceId("fixture"_str), rule);

    ASSERT_TRUE(result.is_err());
    EXPECT_EQ(result.unwrap_err().diagnostic().kind(), ErrorKind::Stalled);
}

TEST(Parse, AsciiPredicatesComposeWithoutRules) {
    constexpr auto bare_key = any_of(ascii::alnum, one_of(rstd::u8('_'), rstd::u8('-')));

    static_assert(ascii::digit(rstd::u8('0')));
    static_assert(ascii::hex_digit(rstd::u8('F')));
    static_assert(! ascii::digit(rstd::u8('a')));
    static_assert(bare_key(rstd::u8('_')));
    static_assert(bare_key(rstd::u8('z')));
    static_assert(! bare_key(rstd::u8('.')));

    EXPECT_EQ(*rstd::ascii::digit_value(rstd::u8('f'), rstd::u8(16)), rstd::u8(15));
    EXPECT_TRUE(rstd::ascii::digit_value(rstd::u8('2'), rstd::u8(2)).is_none());

    for (rstd::uint16_t raw = 0; raw <= 0xff; ++raw) {
        auto const value = rstd::u8(static_cast<rstd::uint8_t>(raw));
        EXPECT_EQ(rstd::ascii::is_digit(value), raw >= '0' && raw <= '9');
        EXPECT_EQ(rstd::ascii::is_alpha(value),
                  (raw >= 'a' && raw <= 'z') || (raw >= 'A' && raw <= 'Z'));
        EXPECT_EQ(rstd::ascii::is_space(value),
                  raw == ' ' || raw == '\t' || raw == '\n' || raw == '\r' || raw == '\v' ||
                      raw == '\f');
    }
}

TEST(Parse, ConsumeFragmentsOwnRollbackAndSpans) {
    TextCursor cursor(text_input("12ab"_str));

    auto digits = consume_while_one(cursor, ascii::digit);
    ASSERT_TRUE(digits.is_some());
    EXPECT_EQ(*digits, (Span { .begin = rstd::usize(), .end = rstd::usize(2) }));

    auto before = cursor.position();
    auto failed = consume_n(cursor, rstd::usize(3), ascii::alpha);
    EXPECT_TRUE(failed.is_none());
    EXPECT_EQ(cursor.position(), before);
    EXPECT_EQ(cursor.furthest_position(), rstd::usize(4));

    auto literal = consume_literal(cursor, "ab"_str);
    ASSERT_TRUE(literal.is_some());
    EXPECT_EQ(cursor.text(*literal).unwrap(), "ab"_str);
    EXPECT_TRUE(cursor.is_eof());
}

TEST(Parse, FixedCollectionReportsCapacityThroughAdapter) {
    auto digit  = atomic(RuleId("digit"_str), ascii::digit);
    auto digits = repeat_one_fixed<2>(RuleId("digits"_str), rstd::move(digit));

    auto result = parse(text_input("123"_str), digits);

    ASSERT_TRUE(result.is_err());
    EXPECT_EQ(result.unwrap_err().kind, ErrorKind::Capacity);
}

TEST(Parse, FixedAndVecCollectionsPreserveTheSameGrammarResult) {
    auto fixed_digit  = atomic(RuleId("digit"_str), ascii::digit);
    auto fixed_digits = repeat_one_fixed<3>(RuleId("digits"_str), rstd::move(fixed_digit));
    auto fixed        = parse(text_input("123x"_str), fixed_digits).unwrap().unwrap();

    auto vec_digit  = atomic(RuleId("digit"_str), ascii::digit);
    auto vec_digits = repeat_one(RuleId("digits"_str), rstd::move(vec_digit));
    auto dynamic =
        parse(text_input("123x"_str), SourceId("fixture"_str), vec_digits).unwrap().unwrap();

    ASSERT_EQ(fixed.len(), dynamic.len());
    for (rstd::usize index {}; index < fixed.len(); ++index) {
        EXPECT_EQ(fixed[index], dynamic[index]);
    }
}

static_assert([] {
    TextCursor cursor(text_input("abc"_str));
    {
        auto trial = attempt(cursor);
        if (! consume_literal(cursor, "a"_str)) return false;
        if (! starts_with(cursor, "c"_str, usize(1))) return false;
    }
    return cursor.position() == usize() && cursor.furthest_position() == usize(1);
}());

TEST(Parse, PrefixLookaheadLeavesPositionAndFurthestUnchanged) {
    PositionedCursor cursor(text_input("a\r\n中"_str));
    EXPECT_TRUE(starts_with(cursor, "\r\n"_str, usize(1)));
    EXPECT_TRUE(starts_with(cursor, "中"_str, usize(3)));
    EXPECT_FALSE(starts_with(cursor, "中x"_str, usize(3)));
    EXPECT_TRUE(starts_with(cursor, ""_str, cursor.len()));
    EXPECT_FALSE(starts_with(cursor, ""_str, usize::MAX));
    EXPECT_EQ(cursor.position(), usize());
    EXPECT_EQ(cursor.furthest_position(), usize());
    EXPECT_EQ(cursor.source_position(), SourcePosition {});
}

TEST(Parse, LiteralConsumptionKeepsUtf16CodeUnitsAndAsciiDistinct) {
    auto        input = array<u16, 4> { u16('a'), u16('b'), u16(0xd800), u16('!') };
    Cursor<u16> cursor(Input<u16>(input.as_slice()));
    EXPECT_FALSE(consume_ascii_literal(cursor, "ax"_str));
    EXPECT_EQ(cursor.position(), usize());
    EXPECT_EQ(cursor.furthest_position(), usize(2));
    EXPECT_TRUE(consume_ascii_literal(cursor, "ab"_str));
    auto suffix = input.as_slice().subslice(usize(2), usize(2));
    EXPECT_TRUE(starts_with(cursor, suffix));
    EXPECT_FALSE(consume_literal(cursor, input.as_slice()));
    EXPECT_EQ(cursor.position(), usize(2));
    EXPECT_EQ(consume_literal(cursor, suffix).unwrap(), (Span { usize(2), usize(4) }));
    EXPECT_TRUE(consume_literal(cursor, suffix).is_none());
    EXPECT_TRUE(cursor.is_eof());

    TextCursor bytes(text_input("中"_str));
    EXPECT_FALSE(consume_ascii_literal(bytes, "中"_str));
    EXPECT_TRUE(consume_literal(bytes, "中"_str));
}

TEST(Parse, NestedAttemptsRestoreOnlyCursorState) {
    PositionedCursor cursor(text_input("\r\nab"_str));
    (void)cursor.take();
    int visits = 0;
    {
        auto outer = attempt(cursor);
        (void)cursor.take();
        {
            auto inner = attempt(cursor);
            ++visits;
            ASSERT_TRUE(consume_literal(cursor, "ab"_str));
            inner.commit();
        }
        EXPECT_TRUE(cursor.is_eof());
    }
    EXPECT_EQ(visits, 1);
    EXPECT_EQ(cursor.position(), usize(1));
    EXPECT_EQ(cursor.furthest_position(), cursor.len());
    {
        auto trial = attempt(cursor);
        (void)cursor.take();
        trial.commit();
    }
    EXPECT_EQ(cursor.position(), usize(2));
    EXPECT_EQ(cursor.source_position(), (SourcePosition { usize(2), usize(1) }));
}
