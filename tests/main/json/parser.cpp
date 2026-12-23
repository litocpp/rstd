#include <rstd/test/gtest.hpp>

import rstd.json;
import rstd.parse.core;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::json::Category;
using rstd::json::Value;
using ::alloc::string::String;
using ::alloc::vec::Vec;

namespace
{

auto parse(ref<str> input) {
    return rstd::json::from_str(input);
}

void expect_syntax_error(ref<str> input) {
    auto result = parse(input);
    ASSERT_TRUE(result.is_err());
    auto error = result.unwrap_err();
    EXPECT_EQ(error.classify(), Category::Syntax);
}

void expect_eof_error(ref<str> input) {
    auto result = parse(input);
    ASSERT_TRUE(result.is_err());
    auto error = result.unwrap_err();
    EXPECT_EQ(error.classify(), Category::Eof);
}

} // namespace

TEST(JsonParser, ParsesScalarsAndNumberKinds) {
    EXPECT_TRUE(parse("null"_str).unwrap().is_null());
    EXPECT_EQ(parse(" true "_str).unwrap().as_bool(), Some(true));
    EXPECT_EQ(parse("false"_str).unwrap().as_bool(), Some(false));
    EXPECT_EQ(parse("-7"_str).unwrap().as_i64(), Some(i64(-7)));
    EXPECT_EQ(parse("18446744073709551615"_str).unwrap().as_u64(), Some(u64::MAX));
    EXPECT_TRUE(parse("18446744073709551616"_str).unwrap().is_f64());
    EXPECT_TRUE(parse("-0"_str).unwrap().is_f64());
    EXPECT_TRUE(parse("1.0"_str).unwrap().is_f64());
    EXPECT_TRUE(parse("1e0"_str).unwrap().is_f64());
    EXPECT_EQ(parse("1e-400"_str).unwrap().as_f64(), Some(f64()));
}

TEST(JsonParser, RoundsDecimalFloatsLikeSerdeJson) {
    EXPECT_EQ(parse("2.638344616030823e-256"_str).unwrap().as_f64(),
              Some(f64(2.638344616030823e-256)));
    EXPECT_EQ(parse("1009e-31"_str).unwrap().as_f64(), Some(f64(1.009e-28)));
    EXPECT_EQ(parse("1.7976931348623157e308"_str).unwrap().as_f64(), Some(f64::MAX));
    EXPECT_TRUE(parse("1.7976931348623159e308"_str).is_err());

    EXPECT_EQ(parse("2.4703282292062327e-324"_str).unwrap().as_f64(), Some(f64()));
    EXPECT_EQ(parse("2.4703282292062328e-324"_str).unwrap().as_f64(),
              Some(rstd::bit_cast<f64>(u64(1))));

    auto negative_zero = parse("-1e-400000000000000000000"_str).unwrap().as_f64().unwrap();
    EXPECT_EQ(rstd::bit_cast<u64>(negative_zero), u64(1) << u64(63));
}

TEST(JsonParser, ParsesNestedContainersAndReplacesDuplicateKeys) {
    auto result = parse(R"({"b":null,"a":[true,{"x":1}],"a":2})"_str);
    ASSERT_TRUE(result.is_ok());
    auto value = result.unwrap();

    ASSERT_TRUE(value.is_object());
    EXPECT_EQ((**value.get("a"_str)).as_u64(), Some(u64(2)));
    EXPECT_TRUE((**value.get("b"_str)).is_null());

    auto keys  = (**value.as_object()).keys();
    auto first = keys.next();
    ASSERT_TRUE(first.is_some());
    EXPECT_EQ(**first, "a"_str);
}

TEST(JsonParser, RejectsDuplicateKeysWhenRequested) {
    auto result = rstd::json::from_str(R"({"a":1,"a":2})"_str,
                                       rstd::json::ParseOptions { .reject_duplicate_keys = true });
    ASSERT_TRUE(result.is_err());
    EXPECT_EQ(result.unwrap_err().classify(), Category::Syntax);
}

TEST(JsonParser, DecodesStringEscapesAndUnicode) {
    auto value = parse(R"("quote:\" slash:\/ line:\n bmp:\u00e9 pair:\ud83d\ude00")"_str).unwrap();
    ASSERT_TRUE(value.as_str().is_some());
    EXPECT_EQ(*value.as_str(), "quote:\" slash:/ line:\n bmp:é pair:😀"_str);
}

TEST(JsonParser, AcceptsJsonWhitespaceRawUtf8AndAllSimpleEscapes) {
    auto empty = parse("\t\r\n [ ] \r"_str).unwrap();
    EXPECT_TRUE(empty.is_array());

    auto escaped = parse(R"("\"\\\/\b\f\n\r\t")"_str).unwrap();
    EXPECT_EQ(*escaped.as_str(), "\"\\/\b\f\n\r\t"_str);

    auto raw = parse("\"你好，JSON\""_str).unwrap();
    EXPECT_EQ(*raw.as_str(), "你好，JSON"_str);

    auto empty_string = parse("\"\""_str).unwrap();
    ASSERT_TRUE(empty_string.as_str().is_some());
    EXPECT_EQ((*empty_string.as_str()).size(), usize());
}

TEST(JsonParser, LongRawChunksPreserveEscapesAndErrorOffsets) {
    auto raw = String::make();
    for (usize index {}; index < usize(2048); ++index) raw.push_ascii('x');
    raw.push_str("你好"_str);
    auto input = String::make("\""_str);
    input.push_str(raw.as_str());
    input.push_str(R"(\n\"tail")"_str);
    auto expected = raw.clone();
    expected.push(U'\n');
    expected.push_str("\"tail"_str);
    EXPECT_EQ(*parse(input.as_str()).unwrap().as_str(), expected.as_str());

    input = String::make("\n\""_str);
    input.push_str(raw.as_str());
    auto truncated = parse(input.as_str()).unwrap_err();
    EXPECT_TRUE(truncated.is_eof());
    EXPECT_EQ(truncated.offset(), raw.len() + usize(2));
    input.push_ascii('\t');
    auto control = parse(input.as_str()).unwrap_err();
    EXPECT_EQ(control.code(), rstd::json::ErrorCode::ControlCharacterWhileParsingString);
    EXPECT_EQ(control.offset(), raw.len() + usize(2));
    EXPECT_EQ(control.line(), usize(2));
    EXPECT_EQ(control.column(), raw.len() + usize(2));
}

TEST(JsonReader, LongUtf16ChunksPreserveSplitSurrogatePairs) {
    Vec<u16> input;
    input.push(u16('"'));
    auto expected = String::make();
    for (usize index {}; index < usize(2048); ++index) {
        input.push(u16('x'));
        expected.push_ascii('x');
    }
    input.push(u16(0xd83d));
    for (auto value : "\\ude00\""_str.as_bytes()) input.push(rstd::as_cast<u16>(value));
    expected.push(U'😀');
    rstd::json::Reader reader(input.as_slice());
    EXPECT_EQ(reader.parse_string().unwrap().as_str(), expected.as_str());
    EXPECT_TRUE(reader.finish().is_ok());
}

TEST(JsonParser, RejectsInvalidGrammar) {
    expect_syntax_error("+1"_str);
    expect_syntax_error("01"_str);
    expect_eof_error("1."_str);
    expect_syntax_error("1.x"_str);
    expect_eof_error("1e"_str);
    expect_eof_error("1e+"_str);
    expect_syntax_error("[1,]"_str);
    expect_syntax_error("{\"a\":1,}"_str);
    expect_syntax_error("{a:1}"_str);
    expect_syntax_error("null true"_str);
    expect_syntax_error("/* comment */ null"_str);
    expect_syntax_error(R"("\q")"_str);
    expect_syntax_error(R"("\udc00")"_str);
    expect_syntax_error(R"("\ud800x")"_str);
    expect_syntax_error(R"("\ud800\ud800")"_str);
    expect_syntax_error(R"("\uZZZZ")"_str);
    expect_syntax_error("1e400"_str);

    auto control_result = rstd::json::from_slice("\"\x1f\""_bytes);
    EXPECT_TRUE(control_result.is_err());
    EXPECT_TRUE(control_result.unwrap_err().is_syntax());
}

TEST(JsonParser, CommentsRequireExplicitOption) {
    const auto comments = rstd::json::ParseOptions { .allow_comments = true };

    EXPECT_TRUE(parse("/* comment */ null"_str).is_err());
    EXPECT_TRUE(rstd::json::from_str("/* comment */ null"_str, comments).unwrap().is_null());
    EXPECT_EQ((*rstd::json::from_str("[1, // line\n 2, /* block */ 3]"_str, comments)
                    .unwrap()
                    .as_array()
                    .unwrap())
                  .len(),
              usize(3));
    EXPECT_TRUE(rstd::json::from_str("1 // trailing"_str, comments).is_ok());

    auto unterminated = rstd::json::from_str("/* unterminated"_str, comments);
    ASSERT_TRUE(unterminated.is_err());
    EXPECT_TRUE(unterminated.unwrap_err().is_eof());
}

TEST(JsonParser, ClassifiesTruncatedInputAsEof) {
    expect_eof_error(""_str);
    expect_eof_error("["_str);
    expect_eof_error("[0"_str);
    expect_eof_error("{\"k\""_str);
    expect_eof_error("{\"k\":"_str);
    expect_eof_error("\""_str);
    expect_eof_error(R"("\u00)"_str);
}

TEST(JsonReader, CommentMarkersMatchAsciiUnitsAndPreserveOffsets) {
    const auto comments = rstd::json::ParseOptions { .allow_comments = true };
    for (auto text : { "/*a**/0//x\n"_str, "/*/"_str, "/0"_str, "0/"_str }) {
        Vec<u16> units;
        for (auto byte : text.as_bytes()) units.push(rstd::as_cast<u16>(byte));
        rstd::json::Reader bytes(text, comments);
        rstd::json::Reader wide(units.as_slice(), comments);
        auto               left  = bytes.skip_value();
        auto               right = wide.skip_value();
        ASSERT_EQ(left.is_ok(), right.is_ok());
        EXPECT_EQ(bytes.position(), wide.position());
        if (left.is_err()) {
            auto a = left.unwrap_err();
            auto b = right.unwrap_err();
            EXPECT_EQ(a.code(), b.code());
            EXPECT_EQ(a.offset(), b.offset());
        } else {
            EXPECT_EQ(bytes.finish().is_ok(), wide.finish().is_ok());
            EXPECT_EQ(bytes.position(), wide.position());
        }
    }
}

TEST(JsonParser, EnforcesRecursionLimitAtContainerStart) {
    auto accepted = ::alloc::string::String::make();
    for (usize i {}; i < usize(127); ++i) accepted.push_ascii(u8('['));
    for (usize i {}; i < usize(127); ++i) accepted.push_ascii(u8(']'));
    EXPECT_TRUE(rstd::json::from_str(accepted.as_str()).is_ok());

    auto rejected = ::alloc::string::String::make();
    for (usize i {}; i < usize(129); ++i) rejected.push_ascii(u8('['));
    auto result = rstd::json::from_str(rejected.as_str());
    ASSERT_TRUE(result.is_err());
    auto error = result.unwrap_err();
    EXPECT_TRUE(error.is_syntax());
    EXPECT_EQ(error.line(), usize(1));
    EXPECT_EQ(error.column(), usize(128));
}

TEST(JsonParser, RejectsIntegerOverflowWhenRequested) {
    rstd::json::ParseOptions exact { .reject_integer_overflow = true };
    auto                     unsigned_max = rstd::json::from_str("18446744073709551615"_str, exact);
    auto                     signed_min   = rstd::json::from_str("-9223372036854775808"_str, exact);
    ASSERT_TRUE(unsigned_max.is_ok());
    ASSERT_TRUE(signed_min.is_ok());
    EXPECT_EQ(unsigned_max->as_u64(), Some(u64::MAX));
    EXPECT_EQ(signed_min->as_i64(), Some(i64::MIN));
    EXPECT_TRUE(rstd::json::from_str("18446744073709551616"_str, exact).is_err());
    EXPECT_TRUE(rstd::json::from_str("-9223372036854775809"_str, exact).is_err());
    EXPECT_TRUE(rstd::json::from_str("1e20"_str, exact).unwrap().is_f64());
    EXPECT_TRUE(rstd::json::from_str("-0"_str, exact).unwrap().is_f64());
    EXPECT_TRUE(parse("18446744073709551616"_str).unwrap().is_f64());
    EXPECT_TRUE(parse("-9223372036854775809"_str).unwrap().is_f64());
}

TEST(JsonParser, SliceAndFromStrTraitReuseParser) {
    auto from_slice = rstd::json::from_slice("[1,2]"_bytes);
    auto from_trait = rstd::from_str<Value>("[1,2]"_str);

    ASSERT_TRUE(from_slice.is_ok());
    ASSERT_TRUE(from_trait.is_ok());
    EXPECT_EQ(*from_slice, *from_trait);

    rstd::byte invalid[] = { rstd::byte { 0xff } };
    [[unsafe]] {
        auto invalid_result =
            rstd::json::from_slice(rstd::slice<rstd::u8>::from_raw_parts(invalid, usize(1)));
        EXPECT_TRUE(invalid_result.is_err());
        EXPECT_TRUE(invalid_result.unwrap_err().is_syntax());

        auto empty = rstd::json::from_slice(rstd::slice<rstd::u8>());
        ASSERT_TRUE(empty.is_err());
        EXPECT_TRUE(empty.unwrap_err().is_eof());
    }
}

TEST(JsonParser, TracksOneBasedLineAndColumn) {
    auto result = parse("{\n  \"key\": [1,]\n}"_str);
    ASSERT_TRUE(result.is_err());
    auto error = result.unwrap_err();
    EXPECT_TRUE(error.is_syntax());
    EXPECT_EQ(error.line(), usize(2));
    EXPECT_EQ(error.column(), usize(13));

    auto message = rstd::format("{}", error);
    EXPECT_TRUE(message.as_str().contains("line 2 column 13"_str));
}

TEST(JsonParser, MatchesReferenceEofAndControlPositions) {
    auto list = parse("["_str).unwrap_err();
    EXPECT_EQ(list.line(), usize(1));
    EXPECT_EQ(list.column(), usize(1));

    auto number = parse("1."_str).unwrap_err();
    EXPECT_EQ(number.line(), usize(1));
    EXPECT_EQ(number.column(), usize(2));

    auto string = parse("\""_str).unwrap_err();
    EXPECT_EQ(string.line(), usize(1));
    EXPECT_EQ(string.column(), usize(1));

    auto newline = parse("\"\n\""_str).unwrap_err();
    EXPECT_EQ(newline.line(), usize(2));
    EXPECT_EQ(newline.column(), usize());

    auto surrogate = parse(R"("\uD83C\uFFFF")"_str).unwrap_err();
    EXPECT_EQ(surrogate.line(), usize(1));
    EXPECT_EQ(surrogate.column(), usize(13));

    auto truncated_surrogate = parse(R"("\uD800)"_str).unwrap_err();
    EXPECT_TRUE(truncated_surrogate.is_eof());
    EXPECT_EQ(truncated_surrogate.column(), usize(7));

    auto overflow = parse("1e400"_str).unwrap_err();
    EXPECT_EQ(overflow.column(), usize(5));
}

TEST(JsonReader, PreservesUtf16CodeUnitsAndTextualMemberOrder) {
    rstd::json::Reader reader(R"({"z":"\ud800x\udc00","a":"雪😀","z":-0})"_str);
    ASSERT_TRUE(reader.begin_object().is_ok());
    bool first = true;
    auto key   = reader.next_object_key_units(first).unwrap().unwrap();
    ASSERT_EQ(key.len(), usize(1));
    EXPECT_EQ(key[usize()], u16('z'));
    auto units = reader.parse_string_units().unwrap();
    ASSERT_EQ(units.len(), usize(3));
    EXPECT_EQ(units[usize()], u16(0xd800));
    EXPECT_EQ(units[usize(1)], u16('x'));
    EXPECT_EQ(units[usize(2)], u16(0xdc00));
    EXPECT_EQ(reader.next_object_key(first).unwrap().unwrap().as_str(), "a"_str);
    units = reader.parse_string_units().unwrap();
    ASSERT_EQ(units.len(), usize(3));
    EXPECT_EQ(units[usize()], u16(0x96ea));
    EXPECT_EQ(units[usize(1)], u16(0xd83d));
    EXPECT_EQ(units[usize(2)], u16(0xde00));
    EXPECT_EQ(reader.next_object_key(first).unwrap().unwrap().as_str(), "z"_str);
    EXPECT_TRUE(reader.parse_f64().unwrap().is_sign_negative());
    EXPECT_TRUE(reader.next_object_key(first).unwrap().is_none());
    EXPECT_TRUE(reader.finish().is_ok());
}

TEST(JsonReader, BorrowsUtf16AndEscapesWithoutNormalizingSurrogates) {
    rstd::array<u16, 5> input { u16('"'), u16(0xd800), u16('x'), u16(0xdc00), u16('"') };
    rstd::json::Reader  reader(input.as_slice());
    auto                decoded = reader.parse_string_units().unwrap();
    ASSERT_EQ(decoded.len(), usize(3));
    EXPECT_EQ(decoded[usize()], u16(0xd800));
    EXPECT_EQ(decoded[usize(1)], u16('x'));
    EXPECT_EQ(decoded[usize(2)], u16(0xdc00));
    EXPECT_TRUE(reader.finish().is_ok());
    rstd::json::Reader strict(input.as_slice());
    EXPECT_EQ(strict.parse_string().unwrap_err().code(),
              rstd::json::ErrorCode::InvalidUnicodeCodePoint);
}

TEST(JsonReader, FloatOverflowIsExplicitAndGrammarRemainsStrict) {
    using rstd::json::FloatOverflow;
    rstd::json::Reader finite("1e400"_str);
    EXPECT_EQ(finite.parse_f64().unwrap_err().code(), rstd::json::ErrorCode::NumberOutOfRange);
    rstd::json::Reader positive("1e400"_str);
    EXPECT_EQ(positive.parse_f64(FloatOverflow::Infinity).unwrap(), f64::INFINITY_);
    rstd::array<u16, 6> negative_input {
        u16('-'), u16('1'), u16('e'), u16('4'), u16('0'), u16('0')
    };
    rstd::json::Reader negative(negative_input.as_slice());
    EXPECT_EQ(negative.parse_f64(FloatOverflow::Infinity).unwrap(), f64::NEG_INFINITY);
    EXPECT_TRUE(negative.finish().is_ok());
    rstd::json::Reader invalid("01"_str);
    EXPECT_EQ(invalid.parse_f64(FloatOverflow::Infinity).unwrap_err().code(),
              rstd::json::ErrorCode::InvalidNumber);
    rstd::json::Reader rounded("9007199254740993"_str);
    EXPECT_EQ(rounded.parse_f64().unwrap(), f64(9007199254740992.0));
    rstd::json::Reader subnormal("2.4703282292062328e-324"_str);
    EXPECT_EQ(rstd::bit_cast<u64>(subnormal.parse_f64().unwrap()), u64(1));
}

TEST(JsonReader, UnsignedNumbersConvertWithoutFloatingPointRounding) {
    struct Sample {
        ref<str> text;
        u64      value;
    };
    Sample samples[] {
        { "0"_str, u64() },
        { "-0"_str, u64() },
        { "-0.0e999999999999999999"_str, u64() },
        { "0e-999999999999999999"_str, u64() },
        { "64"_str, u64(64) },
        { "64.0"_str, u64(64) },
        { "6.4e1"_str, u64(64) },
        { "0.64E+2"_str, u64(64) },
        { "6400e-2"_str, u64(64) },
        { "9007199254740993.0"_str, u64(9007199254740993ULL) },
        { "90071992547409930e-1"_str, u64(9007199254740993ULL) },
        { "1e19"_str, u64(10000000000000000000ULL) },
        { "18446744073709551615"_str, u64::MAX },
        { "18446744073709551615.0"_str, u64::MAX },
        { "184467440737095516150e-1"_str, u64::MAX },
        { "0.18446744073709551615e20"_str, u64::MAX },
    };
    for (const auto& sample : samples) {
        auto result = [&] {
            auto               source = ::alloc::string::String::make(sample.text);
            rstd::json::Reader reader(source.as_str());
            auto               converted = reader.parse_unsigned_number().unwrap();
            EXPECT_TRUE(reader.finish().is_ok());
            return converted;
        }();
        EXPECT_EQ(result.as_u64(), Some(sample.value));
        EXPECT_TRUE(result.error().is_none());
    }
    rstd::json::Reader original("64.0"_str);
    EXPECT_TRUE(original.parse_number().unwrap().is_f64());
}

TEST(JsonReader, UnsignedConversionErrorsDoNotBecomeSyntaxErrors) {
    using rstd::json::UnsignedNumberError;
    struct Sample {
        ref<str>            text;
        UnsignedNumberError error;
    };
    Sample samples[] {
        { "-1"_str, UnsignedNumberError::Negative },
        { "-0.001"_str, UnsignedNumberError::Negative },
        { "0.1"_str, UnsignedNumberError::Fractional },
        { "1.0000000000000000000001"_str, UnsignedNumberError::Fractional },
        { "1e-999999999999999999"_str, UnsignedNumberError::Fractional },
        { "18446744073709551615.0000000001"_str, UnsignedNumberError::Fractional },
        { "18446744073709551616"_str, UnsignedNumberError::OutOfRange },
        { "1e20"_str, UnsignedNumberError::OutOfRange },
        { "1e999999999999999999"_str, UnsignedNumberError::OutOfRange },
    };
    for (const auto& sample : samples) {
        rstd::json::Reader reader(sample.text);
        auto               parsed = reader.parse_unsigned_number();
        ASSERT_TRUE(parsed.is_ok());
        EXPECT_TRUE(parsed->as_u64().is_none());
        EXPECT_EQ(parsed->error(), Some(sample.error));
        EXPECT_TRUE(reader.finish().is_ok());
    }
    ref<str> invalid[] { ""_str,    "-"_str,  "01"_str, "1."_str,  "1e"_str,
                         "1e+"_str, "+1"_str, ".1"_str, "null"_str };
    for (auto input : invalid) {
        rstd::json::Reader reader(input);
        EXPECT_TRUE(reader.parse_unsigned_number().is_err());
    }
}

TEST(JsonReader, UnsignedConversionAllowsReadingFollowingMembers) {
    rstd::json::Reader reader(R"({"n":1e-9999,"n":6.4e1})"_str);
    ASSERT_TRUE(reader.begin_object().is_ok());
    bool first = true;
    EXPECT_EQ(reader.next_object_key(first).unwrap().unwrap().as_str(), "n"_str);
    auto invalid = reader.parse_unsigned_number().unwrap();
    EXPECT_EQ(invalid.error(), Some(rstd::json::UnsignedNumberError::Fractional));
    EXPECT_EQ(reader.next_object_key(first).unwrap().unwrap().as_str(), "n"_str);
    EXPECT_EQ(reader.parse_unsigned_number().unwrap().as_u64(), Some(u64(64)));
    EXPECT_TRUE(reader.next_object_key(first).unwrap().is_none());
    EXPECT_TRUE(reader.finish().is_ok());
}

TEST(JsonReader, UnsignedNumbersHandleLongSignificandsAndUtf16) {
    auto input = ::alloc::string::String::make("1"_str);
    for (usize index {}; index < usize(10001); ++index) input.push(U'0');
    input.push_str("e-10001"_str);
    rstd::json::Reader reader(input.as_str());
    EXPECT_EQ(reader.parse_unsigned_number().unwrap().as_u64(), Some(u64(1)));
    EXPECT_TRUE(reader.finish().is_ok());
    auto fraction = ::alloc::string::String::make("0."_str);
    for (usize index {}; index < usize(10001); ++index) fraction.push(U'0');
    fraction.push_str("1e10002"_str);
    rstd::json::Reader shifted(fraction.as_str());
    EXPECT_EQ(shifted.parse_unsigned_number().unwrap().as_u64(), Some(u64(1)));
    EXPECT_TRUE(shifted.finish().is_ok());
    rstd::array<u16, 5> units { u16('6'), u16('.'), u16('4'), u16('e'), u16('1') };
    rstd::json::Reader  utf16(units.as_slice());
    EXPECT_EQ(utf16.parse_unsigned_number().unwrap().as_u64(), Some(u64(64)));
    EXPECT_TRUE(utf16.finish().is_ok());
}

TEST(JsonReader, SyntaxOnlySkippingChecksGrammarWithoutNumericConversion) {
    using rstd::json::NumberValidation;
    rstd::json::Reader range("1e99999999999999999"_str);
    EXPECT_EQ(range.skip_value().unwrap_err().code(), rstd::json::ErrorCode::NumberOutOfRange);
    rstd::json::Reader reader(
        R"([1e99999999999999999,{"n":18446744073709551616,"v":1e-9999}])"_str);
    EXPECT_TRUE(reader.skip_value(NumberValidation::SyntaxOnly).is_ok());
    EXPECT_TRUE(reader.finish().is_ok());
    ref<str> invalid[] { "[1e9999,01]"_str, "{\"n\":1e+}"_str, "[1e9999,]"_str };
    for (auto text : invalid) {
        rstd::json::Reader bad(text);
        EXPECT_TRUE(bad.skip_value(NumberValidation::SyntaxOnly).is_err());
    }
}

TEST(JsonReader, ReportsOffsetsAndConfigurableRecursionBudget) {
    rstd::array<u16, 6> input { u16('['), u16('\n'), u16(' '), u16('1'), u16(','), u16(']') };
    rstd::json::Reader  reader(input.as_slice());
    auto                error = reader.skip_value().unwrap_err();
    EXPECT_EQ(error.code(), rstd::json::ErrorCode::TrailingComma);
    EXPECT_EQ(error.offset(), usize(5));
    EXPECT_EQ(error.line(), usize(2));
    EXPECT_EQ(error.column(), usize(4));
    rstd::json::Reader limited("[[0]]"_str, { .max_depth = usize(2) });
    auto               limit = limited.skip_value().unwrap_err();
    EXPECT_TRUE(limit.is_limit());
    EXPECT_EQ(limit.offset(), usize(1));
    EXPECT_TRUE(rstd::json::from_str("[[0]]"_str, { .max_depth = usize(3) }).is_ok());
    rstd::json::Reader zero("[]"_str, { .max_depth = usize() });
    EXPECT_TRUE(zero.begin_array().unwrap_err().is_limit());
}

TEST(JsonReader, Utf16CursorTracksLineEndingsAndRewinds) {
    rstd::array<u16, 6> input { u16('a'), u16('\r'), u16('\n'), u16(0xd800), u16('\n'), u16('b') };
    rstd::parse::Cursor<u16, rstd::parse::LinePosition> cursor { rstd::parse::Input<u16>(
        input.as_slice()) };
    ASSERT_TRUE(cursor.advance(usize(3)));
    auto checkpoint = cursor.checkpoint();
    EXPECT_EQ(cursor.source_position(), (rstd::parse::SourcePosition { usize(2), usize(1) }));
    ASSERT_TRUE(cursor.advance(usize(2)));
    EXPECT_EQ(cursor.source_position(), (rstd::parse::SourcePosition { usize(3), usize(1) }));
    cursor.rewind(checkpoint);
    EXPECT_EQ(cursor.source_position(), (rstd::parse::SourcePosition { usize(2), usize(1) }));
    EXPECT_EQ(cursor.source_position(usize(6)),
              (rstd::parse::SourcePosition { usize(3), usize(2) }));
}

TEST(JsonReader, CombinesRawAndEscapedUtf16SurrogatesForScalarStrings) {
    rstd::array<u16, 9> input { u16('"'), u16(0xd83d), u16('\\'), u16('u'), u16('d'),
                                u16('e'), u16('0'),    u16('0'),  u16('"') };
    rstd::json::Reader  reader(input.as_slice());
    EXPECT_EQ(reader.parse_string().unwrap().as_str(), "😀"_str);
    EXPECT_TRUE(reader.finish().is_ok());
    rstd::array<u16, 13> object { u16('{'), u16('"'), u16(0xd83d), u16('\\'), u16('u'),
                                  u16('d'), u16('e'), u16('0'),    u16('0'),  u16('"'),
                                  u16(':'), u16('0'), u16('}') };
    rstd::json::Reader   map(object.as_slice());
    ASSERT_TRUE(map.begin_object().is_ok());
    bool first = true;
    EXPECT_EQ(map.next_object_key(first).unwrap().unwrap().as_str(), "😀"_str);
    EXPECT_TRUE(map.parse_f64().is_ok());
    EXPECT_TRUE(map.next_object_key(first).unwrap().is_none());
}

TEST(JsonReader, LongSignificandCanCancelLargeExponent) {
    auto input = ::alloc::string::String::make("1"_str);
    for (usize index {}; index < usize(10001); ++index) input.push(U'0');
    input.push_str("e-10001"_str);
    rstd::json::Reader reader(input.as_str());
    EXPECT_EQ(reader.parse_f64().unwrap(), f64(1.0));
    EXPECT_EQ(rstd::json::from_str(input.as_str()).unwrap().as_f64(), Some(f64(1.0)));
}

TEST(JsonParser, ReportsTheInvalidUtf8ByteOffset) {
    auto error = rstd::json::from_slice("null\n\xff"_bytes).unwrap_err();
    EXPECT_EQ(error.code(), rstd::json::ErrorCode::InvalidUnicodeCodePoint);
    EXPECT_EQ(error.offset(), usize(5));
    EXPECT_EQ(error.line(), usize(2));
    EXPECT_EQ(error.column(), usize(1));
}
