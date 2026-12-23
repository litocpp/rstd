#include <rstd/test/gtest.hpp>

#ifndef RSTD_TEST_CHECK_INTEGER_OVERFLOW
#ifdef NDEBUG
#define RSTD_TEST_CHECK_INTEGER_OVERFLOW 0
#else
#define RSTD_TEST_CHECK_INTEGER_OVERFLOW 1
#endif
#endif
#include <type_traits>
import rstd;

using namespace rstd;
using namespace rstd::literals;

static_assert(Impled<u16, str_::FromStr>);
static_assert(Impled<i128, str_::FromStr>);
static_assert(! Impled<bool, str_::FromStr>);
static_assert(! Impled<char, str_::FromStr>);

using WideningResult = decltype(try_from<u16>(u8 {}));
static_assert(mtp::same_as<WideningResult, Result<u16, convert::Infallible>>);

using NarrowingResult = decltype(try_from<u8>(u16 {}));
static_assert(mtp::same_as<NarrowingResult, Result<u8, num::TryFromIntError>>);

template<typename Wrapper, typename Primitive>
inline constexpr bool has_wrapper_layout =
    sizeof(Wrapper) == sizeof(Primitive) && alignof(Wrapper) == alignof(Primitive) &&
    std::is_standard_layout_v<Wrapper> && std::is_trivially_copyable_v<Wrapper> &&
    std::is_trivially_destructible_v<Wrapper>;

static_assert(has_wrapper_layout<u8, rstd::uint8_t>);
static_assert(u8::from_byte(rstd::byte { 0xff }).to_primitive() == rstd::uint8_t(0xff));
static_assert(u8::from_byte(rstd::byte { 0x80 }).to_byte() == rstd::byte { 0x80 });

template<typename T>
concept exposes_primitive_pointer = requires(T& value) {
    value.as_ptr();
    value.as_mut_ptr();
};

static_assert(! exposes_primitive_pointer<u8>);
static_assert(exposes_primitive_pointer<u16>);
static_assert(has_wrapper_layout<u16, rstd::uint16_t>);
static_assert(has_wrapper_layout<u32, rstd::uint32_t>);
static_assert(has_wrapper_layout<u64, rstd::uint64_t>);
static_assert(has_wrapper_layout<u128, unsigned __int128>);
static_assert(has_wrapper_layout<usize, rstd::size_t>);
static_assert(has_wrapper_layout<i8, rstd::int8_t>);
static_assert(has_wrapper_layout<i16, rstd::int16_t>);
static_assert(has_wrapper_layout<i32, rstd::int32_t>);
static_assert(has_wrapper_layout<i64, rstd::int64_t>);
static_assert(has_wrapper_layout<i128, __int128>);
static_assert(has_wrapper_layout<isize, rstd::ptrdiff_t>);
static_assert(has_wrapper_layout<f32, float>);
static_assert(has_wrapper_layout<f64, double>);
static_assert(mtp::is_int<u32>);
static_assert(mtp::is_int<const u32&>);
static_assert(! mtp::is_int<rstd::uint32_t>);
static_assert(! mtp::is_int<bool>);
static_assert(rstd::is_raw_int<rstd::uint32_t>);
static_assert(rstd::is_raw_int<rstd::uint64_t>);
static_assert(rstd::is_raw_int<bool>);
static_assert(! rstd::is_raw_int<u32>);
static_assert(! rstd::is_raw_int<double>);
static_assert(mtp::is_arithmetic<u32>);
static_assert(mtp::is_arithmetic<rstd::uint32_t>);
static_assert(num::Integer<u32>);
static_assert(! num::Integer<rstd::uint32_t>);
static_assert(mtp::is_float<double>);
static_assert(! mtp::is_float<f64>);
static_assert(num::Float<f64>);
static_assert(! num::Float<double>);

template<typename... Types>
struct NumericTypes {};

template<typename From, typename... To>
consteval auto supports_fallible_and_lossy_row(NumericTypes<To...>) -> bool {
    return ((Impled<To, convert::TryFrom<From>> && Impled<From, convert::TryInto<To>> &&
             requires(From value) { AsCast<To, From>::cast(value); }) &&
            ...);
}

template<typename... Types>
consteval auto supports_fallible_and_lossy_matrix(NumericTypes<Types...> types) -> bool {
    return (supports_fallible_and_lossy_row<Types>(types) && ...);
}

using NumericWrappers =
    NumericTypes<u8, u16, u32, u64, u128, usize, i8, i16, i32, i64, i128, isize, f32, f64>;

static_assert(supports_fallible_and_lossy_matrix(NumericWrappers {}));

enum class NumericCode : rstd::uint8_t
{
    Maximum = 255
};

static_assert(Impled<u8, convert::From<NumericCode>>);
static_assert(Impled<u8, convert::TryFrom<rstd::int16_t>>);
static_assert(Impled<rstd::uint16_t, convert::TryFrom<u8>>);
static_assert(Impled<NumericCode, convert::TryFrom<u16>>);

template<typename T>
concept has_native_add = requires(T value) { value + 1; };

template<typename T>
concept has_increment = requires(T value) { ++value; };

template<typename T>
concept has_decrement = requires(T value) { --value; };

template<typename T>
concept can_increment_temporary = requires { ++T(); };

template<typename T>
concept can_decrement_temporary = requires { --T(); };

static_assert(mtp::same_as<decltype(u8() + u8()), u8>);
static_assert(mtp::same_as<decltype(i16() * i16()), i16>);
static_assert(! has_native_add<u8>);
static_assert(has_increment<u8>);
static_assert(has_decrement<usize>);
static_assert(! has_increment<i8>);
static_assert(! has_decrement<isize>);
static_assert(! can_increment_temporary<u8>);
static_assert(! can_decrement_temporary<usize>);
static_assert(mtp::same_as<decltype(++*static_cast<u8*>(nullptr)), u8&>);
static_assert(mtp::same_as<decltype((*static_cast<u8*>(nullptr))++), u8>);
static_assert(mtp::same_as<decltype(--*static_cast<usize*>(nullptr)), usize&>);
static_assert(mtp::same_as<decltype((*static_cast<usize*>(nullptr))--), usize>);
static_assert(! std::is_convertible_v<int, usize>);
static_assert(mtp::same_as<decltype(u32().min(u32())), u32>);
static_assert(mtp::same_as<decltype(i64().max(i64())), i64>);
static_assert((7_u32).min(3_u32) == 3_u32);
static_assert((7_u32).max(3_u32) == 7_u32);
static_assert(i32(-7).min(i32(-3)) == i32(-7));
static_assert(i32(-7).max(i32(-3)) == i32(-3));

consteval auto accepts_usize(usize value) -> usize {
    return value;
}

static_assert(accepts_usize(usize(4)) == 4_usize);
static_assert(u8('x') == 120_u8);
static_assert(u64(4) == 4_u64);
static_assert([] {
    usize value {};
    value = usize(4);
    return value == 4_usize;
}());
static_assert([] {
    auto value = 1_u8;
    if (++value != 2_u8) return false;
    if (value++ != 2_u8 || value != 3_u8) return false;
    if (--value != 2_u8) return false;
    return value-- == 2_u8 && value == 1_u8;
}());

TEST(IntConstruction, ExplicitPrimitiveWidths) {
    rstd::ptrdiff_t value = 7;
    EXPECT_EQ(usize(value), 7_usize);
}

TEST(IntOrdering, MinMaxReturnOrderedOperand) {
    EXPECT_EQ(usize(240).min(usize(60)), usize(60));
    EXPECT_EQ(usize(60).max(usize(240)), usize(240));
    EXPECT_EQ(i16(-12).min(i16(5)), i16(-12));
    EXPECT_EQ(i16(-12).max(i16(5)), i16(5));
}

TEST(IntIncrement, PrefixAndPostfixPreserveCppValueCategories) {
    auto value = 1_u8;

    auto& incremented = ++value;
    EXPECT_EQ(&incremented, &value);
    EXPECT_EQ(value, 2_u8);
    EXPECT_EQ(value++, 2_u8);
    EXPECT_EQ(value, 3_u8);

    auto& decremented = --value;
    EXPECT_EQ(&decremented, &value);
    EXPECT_EQ(value, 2_u8);
    EXPECT_EQ(value--, 2_u8);
    EXPECT_EQ(value, 1_u8);
}

static_assert(Impled<u16, convert::From<u8>>);
static_assert(! Impled<u8, convert::From<u16>>);
static_assert(Impled<u8, convert::TryFrom<u16>>);
static_assert(Impled<i16, convert::From<u8>>);
static_assert(Impled<i16, convert::From<i8>>);
static_assert(! Impled<i8, convert::From<u8>>);
static_assert(! Impled<u8, convert::From<i8>>);
static_assert(Impled<f64, convert::From<u32>>);
static_assert(! Impled<f64, convert::From<u64>>);
static_assert(Impled<f64, convert::From<f32>>);
static_assert(Impled<f32, convert::TryFrom<f64>>);

TEST(U8, MinMax) {
    EXPECT_EQ(u8::MIN, 0_u8);
    EXPECT_EQ(u8::MAX, 255_u8);
    EXPECT_EQ(u8::BITS, 8_u32);
}

TEST(U16, MinMax) {
    EXPECT_EQ(u16::MIN, 0_u16);
    EXPECT_EQ(u16::MAX, 65535_u16);
    EXPECT_EQ(u16::BITS, 16_u32);
}

TEST(U32, MinMax) {
    EXPECT_EQ(u32::MIN, 0_u32);
    EXPECT_EQ(u32::MAX, 4294967295_u32);
    EXPECT_EQ(u32::BITS, 32_u32);
}

TEST(U64, MinMax) {
    EXPECT_EQ(u64::MIN, 0_u64);
    EXPECT_EQ(u64::MAX.to_primitive(), ~rstd::uint64_t(0));
    EXPECT_EQ(u64::BITS, 64_u32);
}

TEST(U128, MinMax) {
    EXPECT_EQ(u128::MIN, 0_u128);
    EXPECT_EQ(u128::MAX, ~u128());
    EXPECT_EQ(u128::BITS, 128_u32);
}

TEST(Usize, MinMax) {
    EXPECT_EQ(usize::MIN, 0_usize);
    EXPECT_EQ(usize::MAX.to_primitive(), ~rstd::size_t(0));
    EXPECT_EQ(usize::BITS.to_primitive(), 8u * sizeof(usize));
}

TEST(I8, MinMax) {
    EXPECT_EQ(i8::MIN, i8(-128));
    EXPECT_EQ(i8::MAX, 127_i8);
    EXPECT_EQ(i8::BITS, 8_u32);
}

TEST(I16, MinMax) {
    EXPECT_EQ(i16::MIN, i16(-32768));
    EXPECT_EQ(i16::MAX, 32767_i16);
    EXPECT_EQ(i16::BITS, 16_u32);
}

TEST(I32, MinMax) {
    EXPECT_EQ(i32::MIN, -2147483647_i32 - 1_i32);
    EXPECT_EQ(i32::MAX, 2147483647_i32);
    EXPECT_EQ(i32::BITS, 32_u32);
}

TEST(I64, MinMax) {
    EXPECT_EQ(i64::MIN, -9223372036854775807_i64 - 1_i64);
    EXPECT_EQ(i64::MAX, 9223372036854775807_i64);
    EXPECT_EQ(i64::BITS, 64_u32);
}

TEST(I128, MinMax) {
    EXPECT_EQ(i128::MIN + 1_i128, -i128::MAX);
    EXPECT_EQ(i128::MAX, as_cast<i128>(~u128() >> 1_u64));
    EXPECT_EQ(i128::BITS, 128_u32);
}

TEST(Isize, MinMax) {
    EXPECT_EQ(isize::MIN, -isize::MAX - 1_isize);
    EXPECT_EQ(isize::MAX.to_primitive(), static_cast<rstd::ptrdiff_t>(~rstd::uintptr_t(0) >> 1));
    EXPECT_EQ(isize::BITS.to_primitive(), 8u * sizeof(isize));
}

static_assert(u8::MAX == 255_u8);
static_assert(u16::MAX == 65535_u16);
static_assert(u32::MAX == 4294967295_u32);
static_assert(i32::MIN == -2147483647_i32 - 1_i32);
static_assert(i32::MAX == 2147483647_i32);
static_assert(u32::MIN.abs_diff(u32::MAX) == u32::MAX);
static_assert(i32::MAX.abs_diff(i32::MIN) == u32::MAX);
static_assert(u128::BITS == 128_u32);
static_assert(i128::MIN + 1_i128 == -i128::MAX);

template<typename T>
constexpr auto arithmetic_result_boundaries() -> bool {
    using Primitive = typename T::primitive_type;
    static_assert(mtp::same_as<decltype(T().overflowing_add(T())), tuple<T, bool>>);
    const auto one                  = T(Primitive(1));
    const auto two                  = T(Primitive(2));
    const auto six                  = T(Primitive(6));
    const auto three                = T(Primitive(3));
    auto [sum, add_overflow]        = T::MAX.overflowing_add(one);
    auto [difference, sub_overflow] = T::MIN.overflowing_sub(one);
    auto [product, mul_overflow]    = T::MAX.overflowing_mul(two);
    if (sum != T::MIN || ! add_overflow || difference != T::MAX || ! sub_overflow ||
        product != T(Primitive(-2)) || ! mul_overflow)
        return false;
    if (T::MAX.wrapping_add(one) != T::MIN || T::MIN.wrapping_sub(one) != T::MAX ||
        T::MAX.wrapping_mul(two) != T(Primitive(-2)))
        return false;
    if (T::MAX.saturating_add(one) != T::MAX || T::MIN.saturating_sub(one) != T::MIN ||
        T::MAX.saturating_mul(two) != T::MAX)
        return false;
    if (T::MAX.checked_add(one).is_some() || T::MIN.checked_sub(one).is_some() ||
        T::MAX.checked_mul(two).is_some())
        return false;
    if (six + three != T(Primitive(9)) || six - three != three || six * three != T(Primitive(18)) ||
        -T() != T())
        return false;
    if (six.checked_add(three).unwrap() != T(Primitive(9)) ||
        six.checked_sub(three).unwrap() != three ||
        six.checked_mul(three).unwrap() != T(Primitive(18)))
        return false;
    auto [negative, neg_overflow] = T::MIN.overflowing_neg();
    if constexpr (T::IS_SIGNED) {
        return negative == T::MIN && neg_overflow && T::MIN.checked_neg().is_none() &&
               T::MIN.wrapping_neg() == T::MIN && T::MIN.saturating_neg() == T::MAX &&
               -three == T(Primitive(-3));
    } else {
        return negative == T() && ! neg_overflow && T::MIN.checked_neg().unwrap() == T() &&
               T::MIN.wrapping_neg() == T() && T::MIN.saturating_neg() == T();
    }
}

static_assert(arithmetic_result_boundaries<u8>());
static_assert(arithmetic_result_boundaries<u16>());
static_assert(arithmetic_result_boundaries<u32>());
static_assert(arithmetic_result_boundaries<u64>());
static_assert(arithmetic_result_boundaries<u128>());
static_assert(arithmetic_result_boundaries<usize>());
static_assert(arithmetic_result_boundaries<i8>());
static_assert(arithmetic_result_boundaries<i16>());
static_assert(arithmetic_result_boundaries<i32>());
static_assert(arithmetic_result_boundaries<i64>());
static_assert(arithmetic_result_boundaries<i128>());
static_assert(arithmetic_result_boundaries<isize>());

TEST(IntArithmetic, ResultBoundariesMatchConstantEvaluation) {
    EXPECT_TRUE(arithmetic_result_boundaries<u8>());
    EXPECT_TRUE(arithmetic_result_boundaries<u16>());
    EXPECT_TRUE(arithmetic_result_boundaries<u32>());
    EXPECT_TRUE(arithmetic_result_boundaries<u64>());
    EXPECT_TRUE(arithmetic_result_boundaries<u128>());
    EXPECT_TRUE(arithmetic_result_boundaries<usize>());
    EXPECT_TRUE(arithmetic_result_boundaries<i8>());
    EXPECT_TRUE(arithmetic_result_boundaries<i16>());
    EXPECT_TRUE(arithmetic_result_boundaries<i32>());
    EXPECT_TRUE(arithmetic_result_boundaries<i64>());
    EXPECT_TRUE(arithmetic_result_boundaries<i128>());
    EXPECT_TRUE(arithmetic_result_boundaries<isize>());
}

TEST(IntFromStr, ParsesPrimitiveIntegerBoundaries) {
    EXPECT_EQ(from_str<i8>("-128"_str).unwrap(), i8::MIN);
    EXPECT_EQ(from_str<i8>("+127"_str).unwrap(), i8::MAX);
    EXPECT_EQ(from_str<u8>("255"_str).unwrap(), u8::MAX);
    EXPECT_EQ(from_str<i32>("-0"_str).unwrap(), i32());
    EXPECT_EQ(from_str<i64>("-9223372036854775808"_str).unwrap(), i64::MIN);
    EXPECT_EQ(from_str<u64>("18446744073709551615"_str).unwrap(), u64::MAX);
    EXPECT_EQ(from_str<i128>("-170141183460469231731687303715884105728"_str).unwrap(), i128::MIN);
    EXPECT_EQ(from_str<u128>("340282366920938463463374607431768211455"_str).unwrap(), u128::MAX);
}

TEST(IntFromStr, ReportsRustCompatibleErrorKinds) {
    auto empty = from_str<i32>(""_str).unwrap_err();
    EXPECT_TRUE(empty.kind()->is_Empty());
    EXPECT_EQ(rstd::format("{}", empty), "cannot parse integer from empty string"_str);
    EXPECT_EQ(rstd::format("{:?}", empty), "ParseIntError { kind: Empty }"_str);

    auto invalid = from_str<i32>(" 1"_str).unwrap_err();
    EXPECT_TRUE(invalid.kind()->is_InvalidDigit());
    EXPECT_EQ(rstd::format("{}", invalid), "invalid digit found in string"_str);

    EXPECT_TRUE(from_str<u32>("-1"_str).unwrap_err().kind()->is_InvalidDigit());
    EXPECT_TRUE(from_str<i32>("+"_str).unwrap_err().kind()->is_InvalidDigit());
    EXPECT_TRUE(from_str<i8>("128"_str).unwrap_err().kind()->is_PosOverflow());
    EXPECT_TRUE(from_str<i8>("-129"_str).unwrap_err().kind()->is_NegOverflow());
    EXPECT_TRUE(from_str<u128>("340282366920938463463374607431768211456"_str)
                    .unwrap_err()
                    .kind()
                    ->is_PosOverflow());
}

TEST(IntTryFrom, ChecksPrimitiveIntegerRanges) {
    EXPECT_EQ(try_from<u16>(u8::MAX).unwrap(), 255_u16);
    EXPECT_EQ(try_into<i16>(u8::MAX).unwrap(), 255_i16);
    EXPECT_EQ(try_from<u8>(u16(255)).unwrap(), 255_u8);

    EXPECT_TRUE(try_from<u8>(i16(-1)).is_err());
    EXPECT_TRUE(try_from<u8>(u16(256)).is_err());
    EXPECT_TRUE(try_from<i8>(i16(-129)).is_err());
    EXPECT_TRUE(try_from<i8>(i16(128)).is_err());
    EXPECT_TRUE(try_from<i64>(u64::MAX).is_err());
    EXPECT_TRUE(try_from<i128>(u128::MAX).is_err());
    EXPECT_EQ(try_from<u8>(NumericCode::Maximum).unwrap(), u8::MAX);
    EXPECT_EQ(try_from<rstd::uint16_t>(u8::MAX).unwrap(), rstd::uint16_t(255));
    EXPECT_EQ(try_from<NumericCode>(u16(255)).unwrap(), NumericCode::Maximum);
    EXPECT_TRUE(try_from<NumericCode>(u16(256)).is_err());
    EXPECT_TRUE(try_from<u8>(rstd::int16_t(-1)).is_err());
    EXPECT_EQ(as_cast<u8>(rstd::int16_t(-1)), u8::MAX);

    auto error = try_from<u8>(u16(256)).unwrap_err();
    EXPECT_EQ(format("{}", error), "out of range integral type conversion attempted"_str);
}

TEST(IntArithmetic, CheckedOverflowingSaturatingAndWrapping) {
    EXPECT_TRUE(u8::MAX.checked_add(1_u8).is_none());
    EXPECT_EQ((10_u8).checked_sub(3_u8), Some(7_u8));
    EXPECT_TRUE(i8::MIN.checked_neg().is_none());
    EXPECT_TRUE(i8::MIN.checked_div(-1_i8).is_none());

    auto [wrapped, overflow] = u8::MAX.overflowing_add(1_u8);
    EXPECT_EQ(wrapped, u8());
    EXPECT_TRUE(overflow);
    EXPECT_EQ(u8::MAX.wrapping_add(1_u8), u8());
    EXPECT_EQ(u8::MAX.saturating_add(1_u8), u8::MAX);
    EXPECT_EQ(i8::MIN.saturating_neg(), i8::MAX);

    EXPECT_EQ((3_u16).checked_pow(4_u32), Some(81_u16));
    EXPECT_TRUE(u8(16).checked_pow(2_u32).is_none());
    EXPECT_EQ(u8(16).wrapping_pow(2_u32), u8());
    EXPECT_EQ(u8(16).saturating_pow(2_u32), u8::MAX);
    EXPECT_EQ((3_u16).pow(4_u32), 81_u16);
}

template<typename T>
constexpr auto unsigned_rounding_boundaries() -> bool {
    using Primitive  = typename T::primitive_type;
    const auto zero  = T();
    const auto one   = T(Primitive(1));
    const auto two   = T(Primitive(2));
    const auto three = T(Primitive(3));
    const auto six   = T(Primitive(6));
    const auto max   = T::MAX;

    return zero.div_ceil(three) == zero && six.div_ceil(three) == two && max.div_ceil(one) == max &&
           max.div_ceil(two) == max / two + one && max.checked_div_ceil(max).unwrap() == one &&
           max.checked_div_ceil(zero).is_none() &&
           zero.checked_next_multiple_of(three).unwrap() == zero &&
           six.checked_next_multiple_of(three).unwrap() == six &&
           (six - one).checked_next_multiple_of(three).unwrap() == six &&
           (max - one).checked_next_multiple_of(max).unwrap() == max &&
           max.checked_next_multiple_of(one).unwrap() == max &&
           max.checked_next_multiple_of(two).is_none() &&
           zero.checked_next_multiple_of(zero).is_none() && six.is_multiple_of(three) &&
           ! (six - one).is_multiple_of(three) && zero.is_multiple_of(three) &&
           zero.is_multiple_of(zero) && ! one.is_multiple_of(zero);
}

static_assert(unsigned_rounding_boundaries<u8>());
static_assert(unsigned_rounding_boundaries<u16>());
static_assert(unsigned_rounding_boundaries<u32>());
static_assert(unsigned_rounding_boundaries<u64>());
static_assert(unsigned_rounding_boundaries<u128>());
static_assert(unsigned_rounding_boundaries<usize>());

TEST(IntArithmetic, UnsignedRoundingAndMultiples) {
    EXPECT_TRUE(unsigned_rounding_boundaries<u8>());
    EXPECT_TRUE(unsigned_rounding_boundaries<u16>());
    EXPECT_TRUE(unsigned_rounding_boundaries<u32>());
    EXPECT_TRUE(unsigned_rounding_boundaries<u64>());
    EXPECT_TRUE(unsigned_rounding_boundaries<u128>());
    EXPECT_TRUE(unsigned_rounding_boundaries<usize>());
}

template<typename... Factors>
concept HasCheckedProduct = requires(Factors... factors) { num::checked_product(factors...); };

static_assert(HasCheckedProduct<u32, u32>);
static_assert(! HasCheckedProduct<u32, u64>);
static_assert(! HasCheckedProduct<u32, unsigned>);
static_assert(! HasCheckedProduct<f32, f32>);
static_assert(num::checked_product(slice<u64> {}).unwrap() == 1_u64);
static_assert(num::checked_product(2_u8, 3_u8, 4_u8).unwrap() == 24_u8);
static_assert(num::checked_product(i64(-2), 3_i64, 4_i64).unwrap() == i64(-24));

TEST(IntArithmetic, CheckedProduct) {
    const array<u64, 3> shape { 2_u64, 3_u64, 4_u64 };
    const array<u64, 3> overflow_before_zero { u64::MAX, 2_u64, 0_u64 };
    EXPECT_EQ(num::checked_product(shape.as_slice()), Some(24_u64));
    EXPECT_EQ(num::checked_product(u64::MAX), Some(u64::MAX));
    EXPECT_EQ(num::checked_product(0_u64, u64::MAX, 2_u64), Some(0_u64));
    EXPECT_TRUE(num::checked_product(overflow_before_zero.as_slice()).is_none());
    EXPECT_TRUE(num::checked_product(i64::MIN, i64(-1), i64(0)).is_none());
}

TEST(IntArithmetic, SignedUnsignedMethodsCoverBoundaries) {
    EXPECT_TRUE(i8::MAX.checked_add_unsigned(1_u8).is_none());
    EXPECT_EQ(i8(-1).checked_add_unsigned(1_u8), Some(i8()));
    EXPECT_EQ(i8::MIN.checked_add_unsigned(u8::MAX), Some(i8::MAX));
    EXPECT_EQ(i8::MIN.saturating_sub_unsigned(1_u8), i8::MIN);

    EXPECT_TRUE(u8().checked_add_signed(-1_i8).is_none());
    EXPECT_EQ((1_u8).checked_add_signed(-1_i8), Some(u8()));
    EXPECT_EQ(u8::MAX.checked_add_signed(i8::MIN), Some(u8(127)));
    EXPECT_EQ(u8::MAX.saturating_add_signed(1_i8), u8::MAX);
    EXPECT_EQ(u8().wrapping_add_signed(-1_i8), u8::MAX);
}

TEST(IntBits, CountsRotatesPowersAndByteOrder) {
    auto value = u16(0x1234);
    EXPECT_EQ(value.count_ones(), u32(5));
    EXPECT_EQ(value.count_zeros(), u32(11));
    EXPECT_EQ(u8(0b11110000).leading_ones(), u32(4));
    EXPECT_EQ(u8(0b00001111).trailing_ones(), u32(4));
    EXPECT_EQ(u8(0b10000001).rotate_left(1_u64), u8(0b00000011));
    EXPECT_EQ(u8(0b10000001).rotate_right(1_u64), u8(0b11000000));
    EXPECT_EQ(u8(0b00010110).reverse_bits(), u8(0b01101000));
    EXPECT_EQ(value.swap_bytes(), u16(0x3412));
    EXPECT_TRUE(u16(1024).is_power_of_two());
    EXPECT_EQ(u16(1025).next_power_of_two(), u16(2048));
    EXPECT_TRUE(u8(129).checked_next_power_of_two().is_none());

    auto bytes = value.to_be_bytes();
    EXPECT_EQ(bytes[usize()], u8(0x12));
    EXPECT_EQ(bytes[usize(1)], u8(0x34));
    EXPECT_EQ(u16::from_be_bytes(bytes), value);
    EXPECT_EQ(u128::from_le_bytes(u128::MAX.to_le_bytes()), u128::MAX);
    EXPECT_EQ(i128::from_ne_bytes(i128::MIN.to_ne_bytes()), i128::MIN);
}

template<typename T>
concept HasBitWidth = requires(T value) { num::bit_width(value); };

static_assert(u8().leading_zeros() == 8_u32);
static_assert(u16().trailing_zeros() == 16_u32);
static_assert(i8::MIN.leading_zeros() == 0_u32);
static_assert(i8::MIN.trailing_zeros() == 7_u32);
static_assert(u128().leading_zeros() == 128_u32);
static_assert(u128().trailing_zeros() == 128_u32);

TEST(IntBits, ZeroCountsUseTheValueWidth) {
    const auto narrow = u8(0b00010000);
    EXPECT_EQ(narrow.leading_zeros(), 3_u32);
    EXPECT_EQ(narrow.trailing_zeros(), 4_u32);
    for (u32 bit; bit < 128_u32; ++bit) {
        const auto single = 1_u128 << u64(bit.to_primitive());
        EXPECT_EQ(single.leading_zeros(), 127_u32 - bit);
        EXPECT_EQ(single.trailing_zeros(), bit);
    }
}

static_assert(! HasBitWidth<i32>);
static_assert(! HasBitWidth<unsigned>);
static_assert(mtp::same_as<decltype(num::bit_width(0_u8)), u32>);
static_assert(num::bit_width(0_u8) == 0_u32);
static_assert(num::bit_width(1_u128 << 64_u64) == 65_u32);

TEST(IntBits, BitWidth) {
    EXPECT_EQ(num::bit_width(1_u8), 1_u32);
    EXPECT_EQ(num::bit_width(127_u8), 7_u32);
    EXPECT_EQ(num::bit_width(128_u8), 8_u32);
    EXPECT_EQ(num::bit_width(u16::MAX), 16_u32);
    EXPECT_EQ(num::bit_width(u32::MAX), 32_u32);
    EXPECT_EQ(num::bit_width(u64::MAX), 64_u32);
    EXPECT_EQ(num::bit_width((1_u128 << 127_u64) - 1_u128), 127_u32);
    EXPECT_EQ(num::bit_width(1_u128 << 127_u64), 128_u32);
    EXPECT_EQ(num::bit_width(usize::MAX), usize::BITS);
}

TEST(IntAsCast, UsesRustModuloSemantics) {
    EXPECT_EQ(as_cast<i8>(u8::MAX), i8(-1));
    EXPECT_EQ(as_cast<u8>(i16(-1)), u8::MAX);
    EXPECT_EQ(as_cast<u16>(u32(0x1'0001)), u16(1));
    EXPECT_EQ(as_cast<u8>(u16(300)), u8(44));
    EXPECT_EQ(as_cast<i64>(i8(-1)), i64(-1));
    EXPECT_EQ(as_cast<u64>(i8(-1)), u64::MAX);
    EXPECT_EQ(as_cast<i32>(u16::MAX), i32(65535));
    EXPECT_EQ(as_cast<u128>(i8(-1)), u128::MAX);
    EXPECT_EQ(as_cast<i128>(u64::MAX), (i128(1) << 64_u64) - i128(1));
    EXPECT_EQ(as_cast<rstd::uint8_t>(rstd::int16_t(-1)), 255);
    EXPECT_EQ(as_cast<u64>(u128::MAX), u64::MAX);
}

static_assert(as_cast<u8>(u16(300)) == u8(44));
static_assert(as_cast<u64>(i8(-1)) == u64::MAX);

TEST(IntArithmeticDeathTest, InvalidDivisionAndRemainderAlwaysPanic) {
    EXPECT_DEATH((void)(i8::MIN / -1_i8), "integer arithmetic with overflow");
    EXPECT_DEATH((void)(i8::MIN % -1_i8), "integer arithmetic with overflow");
    EXPECT_DEATH((void)(1_u8 / u8()), "divide by zero");
    EXPECT_DEATH((void)(1_u8).div_ceil(u8()), "divide by zero");
}

#if RSTD_TEST_CHECK_INTEGER_OVERFLOW
TEST(IntArithmeticDeathTest, CheckedProfilePanicsOnOrdinaryOverflow) {
    EXPECT_DEATH((void)(u8::MAX + 1_u8), "integer arithmetic with overflow");
    EXPECT_DEATH((void)(u8() - 1_u8), "integer arithmetic with overflow");
    EXPECT_DEATH((void)(i8::MAX * 2_i8), "integer arithmetic with overflow");
    EXPECT_DEATH((void)-i8::MIN, "integer arithmetic with overflow");
    EXPECT_DEATH((void)(1_u8 << 8_u64), "shift with overflow");
    EXPECT_DEATH((void)u8(16).pow(2_u32), "integer arithmetic with overflow");
    EXPECT_DEATH((void)i8::MIN.abs(), "integer arithmetic with overflow");
    EXPECT_DEATH((void)u8(129).next_power_of_two(), "integer arithmetic with overflow");
    EXPECT_DEATH(
        {
            auto value = u8::MAX;
            ++value;
        },
        "integer arithmetic with overflow");
    EXPECT_DEATH(
        {
            auto value = u8();
            --value;
        },
        "integer arithmetic with overflow");
}
#else
TEST(IntArithmetic, UncheckedProfileWrapsOrdinaryOverflow) {
    EXPECT_EQ(u8::MAX + 1_u8, u8());
    EXPECT_EQ(u8() - 1_u8, u8::MAX);
    EXPECT_EQ(i8::MAX * 2_i8, -2_i8);
    EXPECT_EQ(-i8::MIN, i8::MIN);
    EXPECT_EQ(1_u8 << 8_u64, 1_u8);
    EXPECT_EQ(u8(16).pow(2_u32), u8());
    EXPECT_EQ(i8::MIN.abs(), i8::MIN);
    EXPECT_EQ(u8(129).next_power_of_two(), u8());

    auto maximum = u8::MAX;
    EXPECT_EQ(++maximum, u8());
    auto zero = u8();
    EXPECT_EQ(--zero, u8::MAX);
}
#endif

template<typename T>
concept ByteMethods = requires(T v) {
    T::from_byte(v.to_byte());
    v.is_ascii();
};

template<typename T>
concept MixedSignedAddition = requires(T v) { v.checked_add_signed(i32()); };

static_assert(ByteMethods<u8> && ! ByteMethods<u16>);
static_assert(MixedSignedAddition<u32> && ! MixedSignedAddition<i32>);
static_assert(! mtp::same_as<u64, usize> && ! mtp::same_as<i64, isize>);
static_assert(usize::MAX.to_primitive() == rstd::size_t(-1));
static_assert(mtp::same_as<decltype(&u32::to_primitive), rstd::uint32_t (u32::*)() const noexcept>);
