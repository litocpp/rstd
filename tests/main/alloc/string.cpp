#include <rstd/test/gtest.hpp>

import rstd;

using rstd::as;
using rstd::to_string;
using namespace rstd::prelude;
using namespace rstd::literals;

template<typename T>
concept HasArrowAsciiLowercase = requires(T& value) { value->make_ascii_lowercase(); };

template<typename T>
concept HasDirectAsciiLowercase = requires(T& value) { value.make_ascii_lowercase(); };

template<typename T>
concept HasDirectStrIterators = requires(const T& value) {
    value.bytes();
    value.chars();
};

static_assert(
    rstd::mtp::same_as<decltype(rstd::mtp::declval<String const&>().begin()), rstd::ptr<rstd::u8>>);
static_assert(rstd::mtp::same_as<rstd::ops::deref_target_t<String>, rstd::str>);
static_assert(rstd::Impled<String, rstd::ops::Deref>);
static_assert(rstd::Impled<String, rstd::ops::DerefMut>);
static_assert(HasArrowAsciiLowercase<String>);
static_assert(! HasArrowAsciiLowercase<String const>);
static_assert(! HasDirectAsciiLowercase<String>);
static_assert(! HasDirectStrIterators<String>);
static_assert(
    rstd::mtp::same_as<decltype(*rstd::mtp::declval<String&>()), rstd::mut_ref<rstd::str>>);
static_assert(
    rstd::mtp::same_as<decltype(*rstd::mtp::declval<String const&>()), rstd::ref<rstd::str>>);
static_assert(rstd::mtp::same_as<decltype(rstd::mtp::declval<String&>().as_mut_str()),
                                 rstd::mut_ref<rstd::str>>);
static_assert(requires(String const& value) {
    { value->size() } -> rstd::mtp::same_as<usize>;
    { value->contains("text"_str) } -> rstd::mtp::same_as<bool>;
    value->find("text"_str);
    value->get(usize(), usize());
    value->bytes();
    value->chars();
});
static_assert(requires(String& value) {
    { value->contains("text"_str) } -> rstd::mtp::same_as<bool>;
    value->find("text"_str);
    value->get(usize(), usize());
    value->bytes();
    value->chars();
});

TEST(String, CollectAndExtendChars) {
    auto value = rstd::iter::once(U'a').chain(rstd::iter::once(U'ß')).collect<String>();
    EXPECT_EQ(value.as_str(), "aß"_str);

    rstd::iter::extend(value, rstd::iter::once(U'界'));
    EXPECT_EQ(value.as_str(), "aß界"_str);
}

TEST(String, FallibleCapacityAndReservePreserveUtf8Contents) {
    using Error = ::alloc::collections::TryReserveError;
    auto text   = String::try_with_capacity(usize(8)).unwrap();
    EXPECT_TRUE(text.is_empty());
    EXPECT_GE(text.capacity(), usize(8));
    text.push_str("a右"_str);
    EXPECT_TRUE(text.try_reserve(usize(32)).is_ok());
    EXPECT_TRUE(text.try_reserve_exact(usize(64)).is_ok());
    text.reserve_exact(usize(128));
    auto pointer  = text.data();
    auto capacity = text.capacity();
    auto overflow = text.try_reserve(usize::MAX);
    ASSERT_TRUE(overflow.is_err());
    EXPECT_EQ(overflow.unwrap_err(), Error::CapacityOverflow);
    EXPECT_EQ(text.data(), pointer);
    EXPECT_EQ(text.capacity(), capacity);
    EXPECT_EQ(text, "a右"_str);
    EXPECT_EQ(String::try_with_capacity(usize::MAX).unwrap_err(), Error::CapacityOverflow);
}

TEST(String, ToString) {
    int a = 10;

    auto a_str = to_string(a);

    EXPECT_EQ("10"_str, as<ToString>(a).to_string());
    EXPECT_EQ(a_str, a_str);
    EXPECT_EQ(a_str, "10"_str);
    EXPECT_EQ("10"_str, a_str);
}

TEST(String, CloneCopiesBytes) {
    auto original = String::make("hello"_str);
    auto direct   = original.clone();
    auto abstract = rstd::as<rstd::clone::Clone>(original).clone();

    original.push_ascii(u8('!'));

    EXPECT_EQ(original, "hello!"_str);
    EXPECT_EQ(direct, "hello"_str);
    EXPECT_EQ(abstract, "hello"_str);
}

TEST(String, RangeForYieldsUtf8CodeUnits) {
    auto text  = String::make("A右"_str);
    auto bytes = rstd::vec::Vec<rstd::u8>::make();
    for (auto value : text) bytes.push(u8(value.to_primitive()));

    ASSERT_EQ(bytes.len(), usize(4));
    EXPECT_EQ(bytes[usize()], u8('A'));
    EXPECT_EQ(bytes[usize(1)], u8(0xe5));
}

TEST(String, DerefMutMakesAsciiLowercaseInPlace) {
    auto text     = String::make("GRÜßE, JÜRGEN ❤\0Z"_str);
    auto data     = text.data();
    auto length   = text.len();
    auto capacity = text.capacity();

    text->make_ascii_lowercase();

    EXPECT_EQ(text, "grÜße, jÜrgen ❤\0z"_str);
    EXPECT_EQ(text.data(), data);
    EXPECT_EQ(text.len(), length);
    EXPECT_EQ(text.capacity(), capacity);
    EXPECT_TRUE(rstd::str_::validate_utf8(text.as_str().as_bytes()).is_ok());

    text->make_ascii_lowercase();
    EXPECT_EQ(text, "grÜße, jÜrgen ❤\0z"_str);

    auto view = text.as_mut_str();
    view.make_ascii_lowercase();
    EXPECT_EQ(view.as_ref(), text.as_str());

    auto empty = String::make();
    empty->make_ascii_lowercase();
    EXPECT_TRUE(empty.is_empty());
}

TEST(String, DerefSharesStrQueriesWithoutChangingStorage) {
    auto        text      = String::make("  left::右  "_str);
    auto        data      = text.data();
    auto        length    = text.len();
    auto        capacity  = text.capacity();
    const auto& immutable = text;

    EXPECT_TRUE(text->contains("::"_str));
    EXPECT_EQ(*text->find("右"_str), usize(8));
    EXPECT_EQ(text->trim_ascii(), "left::右"_str);
    EXPECT_TRUE(immutable->contains("left"_str));
    EXPECT_EQ(*immutable->get(usize(2), usize(8)), "left::"_str);

    EXPECT_EQ(text.data(), data);
    EXPECT_EQ(text.len(), length);
    EXPECT_EQ(text.capacity(), capacity);
    EXPECT_EQ(text, "  left::右  "_str);
}

TEST(String, RangeIndexingBorrowsUtf8Substrings) {
    auto        text      = String::make("AéZ"_str);
    auto        data      = text.data();
    const auto& immutable = text;

    auto prefix = text[RangeToInclusive { 0_usize }];
    static_assert(rstd::mtp::same_as<decltype(prefix), mut_ref<str>>);
    auto middle = immutable[range(1_usize, 3_usize)];
    static_assert(rstd::mtp::same_as<decltype(middle), ref<str>>);
    prefix.make_ascii_lowercase();
    EXPECT_EQ(middle, "é"_str);
    EXPECT_EQ(immutable.get(RangeFrom { 1_usize }).unwrap(), "éZ"_str);
    EXPECT_TRUE(immutable.get(RangeFrom { 2_usize }).is_none());
    EXPECT_TRUE(text.get_mut(RangeToInclusive { 1_usize }).is_none());
    auto tail = text.get_mut(RangeFrom { 3_usize }).unwrap();
    EXPECT_EQ(tail.as_ref(), "Z"_str);

    [[unsafe]] {
        EXPECT_EQ(immutable.get_unchecked(RangeInclusive { 1_usize, 2_usize }), "é"_str);
        text.get_unchecked_mut(RangeFrom { 3_usize }).make_ascii_lowercase();
    }
    EXPECT_EQ(text.data(), data);
    EXPECT_EQ(text.as_str(), "aéz"_str);
}

TEST(String, BorrowedComparisonUsesAllBytes) {
    auto text = String::make("alpha"_str);

    EXPECT_LT(String::make(""_str), String::make("alpha"_str));
    EXPECT_LT(String::make("a"_str), String::make("alpha"_str));
    EXPECT_GT(String::make("alpha"_str), String::make("a"_str));
    EXPECT_EQ(text, "alpha"_str);
    EXPECT_EQ("alpha"_str, text);
    EXPECT_LT(text, "beta"_str);
    EXPECT_GT("beta"_str, text);

    auto owned = String::make("a\0b"_str);
    EXPECT_EQ(owned, "a\0b"_str);
    EXPECT_NE(owned, "a\0"_str);
}

TEST(String, PushStrAppendsCompleteSlice) {
    auto text = String::make("left"_str);
    text.push_str("-右"_str);
    EXPECT_EQ(text, "left-右"_str);
}

TEST(String, PushAsciiAcceptsCharacterLiterals) {
    auto text = String::make();
    text.push_ascii('A');
    text.push_ascii('\n');

    EXPECT_EQ(text, "A\n"_str);
}

TEST(StringDeathTest, PushAsciiRejectsNonAsciiChar) {
    auto text = String::make();
    EXPECT_DEATH(text.push_ascii(static_cast<char>(0xff)), "String::push_ascii requires ASCII");
}

TEST(String, ReserveInsertAndReplaceRangeRespectUtf8Boundaries) {
    auto text = String::make("a右c"_str);
    text.reserve(usize(32));
    EXPECT_GE(text.capacity(), usize(32) + text.len());

    text.insert_str(usize(1), "中"_str);
    EXPECT_EQ(text, "a中右c"_str);

    text.insert(usize(4), U'!');
    EXPECT_EQ(text, "a中!右c"_str);

    text.replace_range(usize(1), usize(5), "文"_str);
    EXPECT_EQ(text, "a文右c"_str);
}

TEST(StringDeathTest, InsertRejectsNonBoundaryByteOffset) {
    auto text = String::make("a右c"_str);
    EXPECT_DEATH(text.insert_str(usize(2), "x"_str), "is_char_boundary");
}

TEST(String, FromUtf8OwnsValidatedBytes) {
    auto valid = rstd::vec::Vec<rstd::u8> {};
    valid.push(u8('a'));
    valid.push(u8(0xe5));
    valid.push(u8(0x8f));
    valid.push(u8(0xb3));
    valid.push(u8(0xef));
    valid.push(u8(0xbf));
    valid.push(u8(0xbd));

    auto text = String::from_utf8(rstd::move(valid));
    ASSERT_TRUE(text.is_ok());
    EXPECT_EQ(text.unwrap(), "a右�"_str);

    auto invalid = rstd::vec::Vec<rstd::u8> {};
    invalid.push(u8('a'));
    invalid.push(u8(0xff));
    auto error = String::from_utf8(rstd::move(invalid));
    ASSERT_TRUE(error.is_err());
    auto invalid_error = rstd::move(error).unwrap_err();
    EXPECT_EQ(invalid_error.utf8_error().valid_up_to(), usize(1));
    EXPECT_EQ(invalid_error.utf8_error().error_len(), Some(u8(1)));
    ASSERT_EQ(invalid_error.as_bytes().len(), usize(2));
    EXPECT_EQ(invalid_error.as_bytes()[usize()], u8('a'));
    EXPECT_EQ(invalid_error.as_bytes()[usize(1)], u8(0xff));

    auto incomplete = rstd::vec::Vec<rstd::u8> {};
    incomplete.push(u8('a'));
    incomplete.push(u8(0xe2));
    incomplete.push(u8(0x82));
    auto incomplete_error = String::from_utf8(rstd::move(incomplete));
    ASSERT_TRUE(incomplete_error.is_err());
    auto incomplete_utf8_error = incomplete_error.unwrap_err().utf8_error();
    EXPECT_EQ(incomplete_utf8_error.valid_up_to(), usize(1));
    EXPECT_TRUE(incomplete_utf8_error.error_len().is_none());

    auto overlong = rstd::vec::Vec<rstd::u8> {};
    overlong.push(u8('a'));
    overlong.push(u8(0xc0));
    overlong.push(u8(0xaf));
    auto overlong_error = String::from_utf8(rstd::move(overlong));
    ASSERT_TRUE(overlong_error.is_err());
    auto overlong_utf8_error = overlong_error.unwrap_err().utf8_error();
    EXPECT_EQ(overlong_utf8_error.valid_up_to(), usize(1));
    EXPECT_EQ(overlong_utf8_error.error_len(), Some(u8(1)));
}

TEST(String, ScalarWriteAndCollect) {
    auto text = String::make();
    text.push(rstd::Char::from_char32(U'中').unwrap());
    text.insert(usize(), rstd::Char::from_char32(U'a').unwrap());
    text.insert(text.len(), rstd::Char::from_char32(U'😀').unwrap());
    text.insert(usize(1), rstd::Char::MIN);
    EXPECT_EQ(text.as_str(), "a\0中😀"_str);
    auto copy = text.as_str().chars().collect<String>();
    EXPECT_EQ(copy, text.as_str());
    rstd::iter::extend(copy, "右"_str.chars());
    EXPECT_EQ(copy, "a\0中😀右"_str);
    auto empty = ""_str.chars().collect<String>();
    EXPECT_TRUE(empty.is_empty());
}

TEST(StringDeathTest, ScalarCompatibilityRejectsInvalidCodePoints) {
    auto text = String::make("中"_str);
    EXPECT_DEATH(text.push(char32_t(0xD800)), "value.is_some");
    EXPECT_DEATH(text.insert(usize(), char32_t(0x110000)), "value.is_some");
    EXPECT_DEATH(text.insert(usize(1), rstd::Char::MIN), "is_char_boundary");
}
