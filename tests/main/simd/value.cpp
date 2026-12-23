#include <rstd/test/gtest.hpp>
#if defined(__unix__)
#include <sys/mman.h>
#include <unistd.h>
#endif

import rstd.core;

using namespace rstd;
using simd::Simd;
using simd::Mask;

static_assert(simd::Element<u8> && simd::Element<f64>);
static_assert(! simd::Element<float> && ! simd::Element<u128>);
static_assert(simd::LaneCount<1> && simd::LaneCount<64>);
static_assert(! simd::LaneCount<0> && ! simd::LaneCount<3> && ! simd::LaneCount<128>);
static_assert(Simd<u8, 16>::LANES == usize(16));

template<typename I>
concept GatherIndices =
    requires(slice<f32> source, I indices) { Simd<f32, 4>::gather_or_default(source, indices); };

static_assert(GatherIndices<Simd<usize, 4>> && GatherIndices<Simd<u32, 4>>);
static_assert(! GatherIndices<Simd<i32, 4>> && ! GatherIndices<Simd<f32, 4>>);
static_assert(! GatherIndices<Simd<u32, 8>>);

template<typename T, size_t N>
void unaligned_memory() {
    SCOPED_TRACE(__PRETTY_FUNCTION__);
    alignas(64) array<T, N + 2> input {}, output {};
    [[unsafe]] {
        auto* source      = input.as_mut_slice().as_raw_ptr() + 1;
        auto* destination = output.as_mut_slice().as_raw_ptr() + 1;
        for (size_t i = 0; i < N + 2; ++i) output[usize(i)] = T(55);
        for (size_t i = 0; i < N; ++i) {
            if constexpr (simd::FloatElement<T>) {
                using Bits = typename T::Bits;
                if constexpr (sizeof(T) == 4) {
                    const uint32_t bits[] { 0x80000000, 0x7f800000, 0x7fc01234, 0x00000001 };
                    input[usize(i + 1)] = T::from_bits(Bits(bits[i % 4]));
                } else {
                    const uint64_t bits[] {
                        0x8000000000000000ULL, 0x7ff0000000000000ULL, 0x7ff8000000001234ULL, 1
                    };
                    input[usize(i + 1)] = T::from_bits(Bits(bits[i % 4]));
                }
            } else {
                input[usize(i + 1)] = i % 2 == 0 ? T::MIN : T::MAX;
            }
        }
        auto loaded = Simd<T, N>::load_unaligned(source);
        loaded.store_unaligned(destination);
        auto checked = Simd<T, N>::from_slice(slice<T>::from_raw_parts(source, usize(N + 1)));
        for (size_t i = 0; i < N; ++i) {
            if constexpr (simd::FloatElement<T>) {
                EXPECT_EQ(output[usize(i + 1)].to_bits(), input[usize(i + 1)].to_bits());
                EXPECT_EQ(checked[usize(i)].to_bits(), input[usize(i + 1)].to_bits());
            } else {
                T expected = input[usize(i + 1)];
                EXPECT_EQ(output[usize(i + 1)], expected);
                EXPECT_EQ(checked[usize(i)], expected);
            }
        }
        EXPECT_EQ(output[usize()], T(55));
        EXPECT_EQ(output[usize(N + 1)], T(55));
    }
}

template<typename T>
void unaligned_lanes() {
    unaligned_memory<T, 1>();
    unaligned_memory<T, 2>();
    unaligned_memory<T, 4>();
    unaligned_memory<T, 8>();
    unaligned_memory<T, 16>();
    unaligned_memory<T, 32>();
    unaligned_memory<T, 64>();
}

TEST(Simd, UnalignedMemoryPreservesBitsAndSentinels) {
    unaligned_lanes<u8>();
    unaligned_lanes<i8>();
    unaligned_lanes<u16>();
    unaligned_lanes<i16>();
    unaligned_lanes<u32>();
    unaligned_lanes<i32>();
    unaligned_lanes<u64>();
    unaligned_lanes<i64>();
    unaligned_lanes<usize>();
    unaligned_lanes<isize>();
    unaligned_lanes<f32>();
    unaligned_lanes<f64>();
}

template<typename T, size_t N>
void gather_lanes() {
    SCOPED_TRACE(__PRETTY_FUNCTION__);
    using V = Simd<T, N>;
    using I = Simd<usize, N>;
    const array<T, 3> table { T(11), T(22), T(33) };
    const usize       offsets[] { usize(2), usize(3), usize(0), usize(2), usize::MAX, usize(1) };
    auto              indices  = I::from_array(array<usize, N>::from_fn([&](usize i) {
        return offsets[i.to_primitive() % 6];
    }));
    auto              fallback = V::from_array(array<T, N>::from_fn([](usize i) {
        return T(i.to_primitive() + 40);
    }));
    auto              enabled  = indices.simd_ne(I::splat(usize(0)));
    auto              zeroed   = V::gather_or_default(table.as_slice(), indices);
    auto              loaded   = V::gather_or(table.as_slice(), indices, fallback);
    auto              masked   = V::gather_select(table.as_slice(), enabled, indices, fallback);
    for (usize i; i < V::LANES; ++i) {
        auto index = indices[i];
        bool valid = index < table.len();
        EXPECT_EQ(zeroed[i], valid ? table[index] : T());
        EXPECT_EQ(loaded[i], valid ? table[index] : fallback[i]);
        EXPECT_EQ(masked[i], valid && index != usize() ? table[index] : fallback[i]);
    }
    EXPECT_TRUE(V::gather_or({}, indices, fallback) == fallback);
    EXPECT_TRUE(V::gather_select(table.as_slice(), Mask<N>::splat(false), indices, fallback) ==
                fallback);
}

TEST(Simd, GatherUsesOnlyEnabledInBoundsIndices) {
    gather_lanes<u8, 64>();
    gather_lanes<i8, 32>();
    gather_lanes<u16, 16>();
    gather_lanes<i16, 8>();
    gather_lanes<u32, 4>();
    gather_lanes<i32, 2>();
    gather_lanes<u64, 1>();
    gather_lanes<i64, 8>();
    gather_lanes<usize, 8>();
    gather_lanes<isize, 8>();
    gather_lanes<f32, 8>();
    gather_lanes<f64, 8>();
}

TEST(Simd, GatherPreservesIndexAndLengthWidths) {
    using V = Simd<u16, 4>;
    array<u16, 256> table {};
    table[usize(128)] = u16(7);
    table[usize(255)] = u16(9);
    auto narrow       = Simd<u8, 4>::from_array({ u8(255), u8(128), u8(0), u8(128) });
    auto expected     = V::from_array({ u16(9), u16(7), u16(0), u16(7) });
    EXPECT_TRUE(V::gather_or_default(table.as_slice(), narrow) == expected);
    auto words  = Simd<u16, 4>::from_array({ u16(255), u16(256), u16(32768), u16(128) });
    auto bounds = V::from_array({ u16(9), u16(42), u16(42), u16(7) });
    EXPECT_TRUE(V::gather_or(table.as_slice(), words, V::splat(u16(42))) == bounds);
    auto wide = Simd<u64, 4>::from_array({ u64(255), u64(0x100000080ULL), u64::MAX, u64(128) });
    EXPECT_TRUE(V::gather_or(table.as_slice(), wide, V::splat(u16(42))) == bounds);
}

TEST(Simd, GatherPreservesLoadedAndFallbackBits) {
    using V = Simd<f32, 4>;
    using I = Simd<u32, 4>;
    const array<f32, 2> table { f32::from_bits(u32(0x7fc01234)), f32(-0.0f) };
    auto                indices = I::from_array({ u32(1), u32(0), u32::MAX, u32(1) });
    auto fallback = V::from_bits(I::from_array({ u32(), u32(), u32(0x80000000), u32(0x7fc05678) }));
    auto result = V::gather_select(table.as_slice(), Mask<4>::first_n(usize(3)), indices, fallback);
    auto expected =
        I::from_array({ u32(0x80000000), u32(0x7fc01234), u32(0x80000000), u32(0x7fc05678) });
    EXPECT_TRUE(result.to_bits() == expected);
}

template<typename T, size_t N>
void memory_and_masks() {
    using V = Simd<T, N>;
    array<T, N + 2> input {};
    array<T, N + 2> output {};
    for (size_t i = 0; i < N + 2; ++i) input[usize(i)] = T(i + 1);
    for (size_t len = 0; len <= N + 1; ++len) {
        [[unsafe]] {
            auto source = slice<T>::from_raw_parts(input.as_slice().as_raw_ptr() + 1, usize(len));
            auto v      = V::load_or(source, V::splat(T(99)));
            auto m      = Mask<N>::first_n(usize(len));
            ASSERT_TRUE((m.count() == usize(len < N ? len : N)));
            ASSERT_TRUE((m.any() == (len != 0)));
            ASSERT_TRUE((m.all() == (len >= N)));
            ASSERT_TRUE((m.first_set().is_some() == (len != 0)));
            if (len) {
                ASSERT_TRUE((m.first_set().unwrap() == usize(0)));
            }
            auto picked = m.select(v, V::splat(T(77)));
            for (size_t i = 0; i < N; ++i) {
                ASSERT_TRUE((v[usize(i)] == T(i < len ? i + 2 : 99)));
                ASSERT_TRUE((picked[usize(i)] == T(i < len ? i + 2 : 77)));
                ASSERT_TRUE((m[usize(i)] == (i < len)));
            }
            for (size_t i = 0; i < N + 2; ++i) output[usize(i)] = T(55);
            v.store_partial(
                mut_ref<T[]>::from_raw_parts(output.as_mut_slice().as_raw_ptr() + 1, usize(len)));
            ASSERT_TRUE((output[usize(0)] == T(55)));
            for (size_t i = 0; i < N + 1; ++i)
                ASSERT_TRUE((output[usize(i + 1)] == (i < len && i < N ? T(i + 2) : T(55))));
            ASSERT_TRUE(((m | ~m).all()));
            ASSERT_TRUE((! (m & ~m).any()));
            ASSERT_TRUE((m == ~~m));
        }
    }
    auto v = V::from_slice(input.as_slice());
    ASSERT_TRUE((V::from_array(v.to_array()) == v));
    ASSERT_TRUE((v.with_lane(usize(N - 1), T(42))[usize(N - 1)] == T(42)));
    for (size_t i = 0; i < N; ++i) {
        auto hit = V().with_lane(usize(i), T(1)).simd_eq(V::splat(T(1)));
        ASSERT_TRUE((hit.count() == usize(1)));
        ASSERT_TRUE((hit.first_set().unwrap() == usize(i)));
    }
    ASSERT_TRUE((v.simd_lt(V::splat(T(N + 1))).all()));
    ASSERT_TRUE((v.simd_le(v).all() && v.simd_ge(v).all()));
    ASSERT_TRUE((! v.simd_gt(v).any() && ! v.simd_ne(v).any()));
}

template<typename T, size_t N>
void integer_ops() {
    using V  = Simd<T, N>;
    auto max = V::splat(T::MAX);
    auto one = V::splat(T(1));
    ASSERT_TRUE(((max + one) == V::splat(T::MAX.wrapping_add(T(1)))));
    ASSERT_TRUE(((V::splat(T::MIN) - one) == V::splat(T::MIN.wrapping_sub(T(1)))));
    ASSERT_TRUE(((max * V::splat(T(3))) == V::splat(T::MAX.wrapping_mul(T(3)))));
    ASSERT_TRUE(((max & one) == one));
    ASSERT_TRUE((((max ^ one) | one) == max));
    ASSERT_TRUE(((~V()) == V::splat(~T())));
    T sum {};
    for (size_t i = 0; i < N; ++i) sum = sum.wrapping_add(T::MAX);
    ASSERT_TRUE((max.reduce_sum() == sum));
    memory_and_masks<T, N>();
}

template<typename T>
void floats() {
    using V = Simd<T, 4>;
    array<T, 4> values { T(1e20), T(1), T(-1e20), T(3) };
    auto        v = V::from_array(values);
    ASSERT_TRUE((v.reduce_sum_ordered() == T(3)));
    ASSERT_TRUE((V::splat(T(2)).reduce_sum_ordered(T(1)) == T(9)));
    ASSERT_TRUE(
        ((V::splat(T(2)) * V::splat(T(3)) + V::splat(T(1)) - V::splat(T(2))) == V::splat(T(5))));
    auto nan = V::splat(T(__builtin_nan("")));
    ASSERT_TRUE((! nan.simd_eq(nan).any()));
    ASSERT_TRUE((nan.simd_ne(nan).all()));
    ASSERT_TRUE((! nan.simd_lt(v).any() && ! nan.simd_le(v).any()));
    auto zero = V::splat(T(-0.0));
    ASSERT_TRUE((zero == V()));
    ASSERT_TRUE((Mask<4>::splat(true).select(zero, V())[usize(0)].is_sign_negative()));
    ASSERT_TRUE((V::splat(T(__builtin_inf())).simd_gt(v).all()));
    memory_and_masks<T, 4>();
}

void search_cases() {
    array<u8, 160> bytes {};
    for (size_t offset = 0; offset < 32; ++offset) {
        for (size_t n = 0; n <= 96; ++n) {
            [[unsafe]] {
                auto data =
                    slice<u8>::from_raw_parts(bytes.as_slice().as_raw_ptr() + offset, usize(n));
                for (size_t i = 0; i < 160; ++i) bytes[usize(i)] = u8(7);
                ASSERT_TRUE((memchr::memchr(u8(0), data).is_none()));
                ASSERT_TRUE((memchr::memchr(u8(7), data).is_some() == (n != 0)));
                for (size_t hit = 0; hit < n; ++hit) {
                    bytes[usize(offset + hit)] = u8(0);
                    ASSERT_TRUE((memchr::memchr(u8(0), data).unwrap() == usize(hit)));
                    bytes[usize(offset + hit)] = u8(7);
                }
                if (n > 1) {
                    bytes[usize(offset)]         = u8(0);
                    bytes[usize(offset + n - 1)] = u8(0);
                    ASSERT_TRUE((memchr::memchr(u8(0), data).unwrap() == usize(0)));
                }
            }
        }
    }
}

#if defined(__unix__)
void guard_pages() {
    auto page_size = sysconf(_SC_PAGESIZE);
    ASSERT_GT(page_size, 0);
    auto page = static_cast<size_t>(page_size);
    [[unsafe]] {
        auto* raw = static_cast<unsigned char*>(
            mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        ASSERT_TRUE((raw != MAP_FAILED));
        struct Mapping {
            void*  address;
            size_t length;
            ~Mapping() { EXPECT_EQ(munmap(address, length), 0); }
        } mapping { raw, page * 2 };
        ASSERT_EQ(mprotect(raw + page, page, PROT_NONE), 0);
        auto full_vector = [&]<typename T, size_t N>() {
            [[unsafe]] {
                auto* data = reinterpret_cast<T*>(raw + page - N * sizeof(T));
                for (size_t i = 0; i < N; ++i) rstd::construct_at(data + i, T(i));
                auto value = Simd<T, N>::load_unaligned(data);
                value.store_unaligned(data);
                EXPECT_EQ(data[N - 1], T(N - 1));
            }
        };
        full_vector.template operator()<f32, 1>();
        full_vector.template operator()<f32, 4>();
        full_vector.template operator()<f32, 64>();
        full_vector.template operator()<f64, 2>();
        full_vector.template operator()<f64, 64>();
        auto*                bytes = reinterpret_cast<byte*>(raw);
        for (size_t n = 0; n <= 64; ++n) {
            [[unsafe]] {
                for (size_t i = 0; i < n; ++i) raw[page - n + i] = 7;
                auto s = slice<u8>::from_raw_parts(bytes + page - n, usize(n));
                auto v = Simd<u8, 64>::load_or(s, Simd<u8, 64>::splat(u8(99)));
                ASSERT_TRUE((v[usize(63)] == u8(n == 64 ? 7 : 99)));
                ASSERT_TRUE((memchr::memchr(u8(0), s).is_none()));
                v.store_partial(mut_ref<u8[]>::from_raw_parts(bytes + page - n, usize(n)));
                if (n) {
                    [[unsafe]] { raw[page - 1] = 0; }
                    ASSERT_TRUE((memchr::memchr(u8(0), s).unwrap() == usize(n - 1)));
                }
            }
        }
        auto gather_tail = [&]<typename T>() {
            using V    = Simd<T, 4>;
            using I    = Simd<u32, 4>;
            using Tail = array<T, 1>;
            static_assert(sizeof(Tail) == sizeof(T));
            [[unsafe]] {
                auto* tail =
                    rstd::construct_at(reinterpret_cast<Tail*>(raw + page - sizeof(Tail)), T(7));
                volatile unsigned zero = 0;
                auto              indices =
                    I::from_array({ u32(zero), u32(zero + 1), u32(zero), u32(zero + 2) });
                auto expected = V::from_array({ T(7), T(99), T(7), T(99) });
                auto fallback = V::splat(T(99));
                EXPECT_TRUE(V::gather_or(tail->as_slice(), indices, fallback) == expected);
                auto enabled = indices.simd_eq(I());
                EXPECT_TRUE(V::gather_select_unchecked(
                                tail->as_slice(), enabled, indices, fallback) == expected);
            }
        };
        gather_tail.template operator()<u8>();
        gather_tail.template operator()<u16>();
        gather_tail.template operator()<f32>();
        gather_tail.template operator()<f64>();
    }
}

#endif

TEST(Simd, IntegerArithmeticAndMasks) {
    integer_ops<u8, 1>();
    integer_ops<u8, 2>();
    integer_ops<u8, 4>();
    integer_ops<u8, 8>();
    integer_ops<u8, 16>();
    integer_ops<u8, 32>();
    integer_ops<u8, 64>();
    integer_ops<i8, 16>();
    integer_ops<u16, 8>();
    integer_ops<i16, 8>();
    integer_ops<u32, 4>();
    integer_ops<i32, 4>();
    integer_ops<u64, 2>();
    integer_ops<i64, 2>();
    integer_ops<usize, 2>();
    integer_ops<isize, 2>();
    integer_ops<i64, 64>();
}

TEST(Simd, FloatingArithmeticAndMasks) {
    floats<f32>();
    floats<f64>();
    memory_and_masks<f64, 64>();
}

TEST(Simd, MemchrOffsetsAndFirstMatch) {
    search_cases();
}

TEST(Simd, GuardPageTailAccess) {
#if defined(__unix__)
    guard_pages();
#else
    GTEST_SKIP() << "guard pages require mmap";
#endif
}

TEST(Simd, RejectsShortInput) {
    EXPECT_DEATH(((void)Simd<u8, 16>::from_slice({})), "SIMD input slice too short");
}

TEST(Simd, RejectsShortOutput) {
    EXPECT_DEATH((Simd<u8, 16>().copy_to_slice({})), "SIMD output slice too short");
}

TEST(Simd, RejectsLaneIndex) {
    EXPECT_DEATH(((void)Simd<u8, 16>()[usize(16)]), "SIMD lane index out of bounds");
}

TEST(Simd, RejectsMaskIndex) {
    EXPECT_DEATH(((void)Mask<16>()[usize(16)]), "SIMD mask index out of bounds");
}

TEST(Simd, RejectsReplacementIndex) {
    EXPECT_DEATH(((void)Simd<u8, 16>().with_lane(usize(16), u8(0))),
                 "SIMD lane index out of bounds");
}
