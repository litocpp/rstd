#include <rstd/test/gtest.hpp>

import rstd;

using rstd::as;
using rstd::to_string;
using rstd::string::SmallStr;
using rstd::string::SmallString;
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

static_assert(sizeof(void*) != 8 || sizeof(SmallStr) == 24);
static_assert(sizeof(void*) != 8 || SmallStr::inline_capacity == 23);
static_assert(rstd::Impled<SmallStr, rstd::clone::Clone, rstd::ops::Deref>);
static_assert(! rstd::Impled<SmallStr, rstd::ops::DerefMut>);

TEST(SmallString, SpillsIntoTheSelectedAllocatorAndAppendsItsOwnView) {
    using Allocator = rstd::alloc::SharedTrackingAllocator<>;
    auto tracker    = Allocator::make();
    {
        auto text = SmallString<8, Allocator>::make_in("你"_str, tracker.clone());
        text.push(U'好');
        EXPECT_EQ(text, "你好"_str);
        EXPECT_EQ(tracker.snapshot().allocations, 0_u64);

        auto part = text.as_str().get(0_usize, 3_usize).unwrap();
        EXPECT_TRUE(text.try_push_str(part).is_ok());
        EXPECT_EQ(text, "你好你"_str);
        EXPECT_EQ(tracker.snapshot().allocations, 1_u64);

        text.push(U'🙂');
        EXPECT_EQ(text.pop().unwrap(), rstd::Char::from_char32(U'🙂').unwrap());
        EXPECT_EQ(text, "你好你"_str);
        auto capacity = text.capacity();
        text.truncate(3_usize);
        EXPECT_EQ(text, "你"_str);
        EXPECT_EQ(text.capacity(), capacity);
        EXPECT_TRUE(as<rstd::fmt::Write>(text).write_str("a\0b"_str));
        EXPECT_EQ(text, "你a\0b"_str);
        EXPECT_EQ(text.len(), 6_usize);
    }
    EXPECT_EQ(tracker.snapshot().live_bytes, 0_u64);
}

TEST(SmallString, FailedConstructionAndAppendKeepUtf8AndCapacity) {
    using Allocator = rstd::alloc::BudgetAllocator<>;
    using Error     = ::alloc::collections::TryReserveError;
    auto budget     = Allocator::try_make(0_usize).unwrap();
    auto text       = SmallString<3, Allocator>::try_make_in("界"_str, budget.clone()).unwrap();
    auto blocked    = SmallString<3, Allocator>::try_make_in("世界"_str, budget.clone());
    ASSERT_TRUE(blocked.is_err());
    EXPECT_EQ(blocked.unwrap_err(), Error::AllocError);
    auto append = text.try_push_str("好"_str);
    ASSERT_TRUE(append.is_err());
    EXPECT_EQ(append.unwrap_err(), Error::AllocError);
    EXPECT_EQ(text, "界"_str);
    EXPECT_EQ(text.capacity(), 3_usize);
    EXPECT_EQ(budget.statistics().live_bytes, 0_usize);
}

TEST(SmallString, CloneUsesTheSourceAllocatorAndCloneFromKeepsTheDestination) {
    using Allocator            = rstd::alloc::SharedTrackingAllocator<>;
    auto source_allocator      = Allocator::make();
    auto destination_allocator = Allocator::make();
    auto source = SmallString<4, Allocator>::make_in("源字符串"_str, source_allocator.clone());
    auto copy   = as<rstd::clone::Clone>(source).clone();
    EXPECT_EQ(copy, source);
    EXPECT_NE(copy.as_bytes().as_raw_ptr(), source.as_bytes().as_raw_ptr());
    EXPECT_EQ(source_allocator.snapshot().allocations, 2_u64);

    auto destination = SmallString<4, Allocator>::make_in(destination_allocator.clone());
    destination.clone_from(source);
    EXPECT_EQ(destination, source);
    EXPECT_EQ(source_allocator.snapshot().allocations, 2_u64);
    EXPECT_EQ(destination_allocator.snapshot().allocations, 1_u64);
}

TEST(SmallStringDeathTest, TruncateRejectsANonBoundaryByteOffset) {
    auto text = SmallString<>::make("a右"_str);
    EXPECT_DEATH(text.truncate(2_usize), "UTF-8 character boundary");
}

TEST(SmallStr, CopiesInlineBytesAndSharesLongBytes) {
    const auto sample     = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"_str;
    const auto boundary   = usize(SmallStr::inline_capacity);
    const auto short_text = sample.get(0_usize, boundary).unwrap();
    const auto long_text  = sample.get(0_usize, boundary + 1_usize).unwrap();
    auto       tracker    = rstd::alloc::SharedTrackingAllocator<>::make();
    {
        auto text         = SmallStr::make_in(short_text, tracker.clone());
        auto inline_clone = text.clone();
        EXPECT_EQ(inline_clone, short_text);
        EXPECT_NE(inline_clone.as_bytes().as_raw_ptr(), text.as_bytes().as_raw_ptr());
        EXPECT_EQ(tracker.snapshot().allocations, 0_u64);

        auto shared       = SmallStr::make_in(long_text, tracker.clone());
        auto shared_clone = shared.clone();
        EXPECT_EQ(shared_clone.as_bytes().as_raw_ptr(), shared.as_bytes().as_raw_ptr());
        EXPECT_EQ(tracker.snapshot().allocations, 1_u64);
        text = rstd::move(shared_clone);
        shared.clone_from(inline_clone);
        EXPECT_EQ(shared, short_text);
        EXPECT_EQ(text, long_text);
        EXPECT_EQ(rstd::format("{}", text), long_text);
        EXPECT_EQ(tracker.snapshot().deallocations, 0_u64);
    }
    EXPECT_EQ(tracker.snapshot().deallocations, 1_u64);
    EXPECT_EQ(tracker.snapshot().live_bytes, 0_u64);
}

TEST(SmallStr, AssignmentToEmptyReleasesSharedBytes) {
    auto tracker = rstd::alloc::SharedTrackingAllocator<>::make();
    auto text    = SmallStr::make_in("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"_str,
                                     tracker.clone());
    ASSERT_EQ(tracker.snapshot().allocations, 1_u64);
    text = SmallStr::make();
    EXPECT_EQ(tracker.snapshot().deallocations, 1_u64);
    EXPECT_EQ(tracker.snapshot().live_bytes, 0_u64);
}

TEST(SmallStr, ConvertsFromMutableTextUsingTheDestinationAllocator) {
    using Allocator  = rstd::alloc::SharedTrackingAllocator<>;
    auto source      = Allocator::make();
    auto destination = Allocator::make();
    auto text = SmallString<4, Allocator>::make_in("一首放在资料库里的歌 · a long song title"_str,
                                                   source.clone());
    auto snapshot = text.to_small_str_in(destination.clone());
    EXPECT_EQ(snapshot, text);
    EXPECT_EQ(snapshot, String::make(text.as_str()));
    EXPECT_NE(snapshot.as_bytes().as_raw_ptr(), text.as_bytes().as_raw_ptr());
    EXPECT_EQ(source.snapshot().allocations, 1_u64);
    EXPECT_EQ(destination.snapshot().allocations, 1_u64);
    text.clear();
    EXPECT_TRUE(text.is_empty());
    EXPECT_EQ(snapshot, "一首放在资料库里的歌 · a long song title"_str);
}

TEST(SmallStr, AllocationFailureOnlyAppliesToTheSharedRepresentation) {
    auto budget = rstd::alloc::BudgetAllocator<>::try_make(0_usize).unwrap();
    auto local  = SmallStr::try_make_in("短\0文"_str, budget.clone()).unwrap();
    EXPECT_EQ(local, "短\0文"_str);
    EXPECT_EQ(local.len(), 7_usize);
    auto blocked = SmallStr::try_make_in("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"_str,
                                         budget.clone());
    EXPECT_TRUE(blocked.is_err());
    EXPECT_EQ(budget.statistics().failures, 1_usize);
    EXPECT_EQ(budget.statistics().live_bytes, 0_usize);
}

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
    [[unsafe]] {
        for (auto value : text) bytes.push(u8(value.to_primitive()));
    }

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
