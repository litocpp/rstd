export module rstd.core:simd;
export import :array;
import :num.types;
import :num.convert;
export import :arch;

export namespace rstd::simd
{

template<typename T>
concept IntegerElement =
    mtp::same_as<T, u8> || mtp::same_as<T, u16> || mtp::same_as<T, u32> || mtp::same_as<T, u64> ||
    mtp::same_as<T, usize> || mtp::same_as<T, i8> || mtp::same_as<T, i16> || mtp::same_as<T, i32> ||
    mtp::same_as<T, i64> || mtp::same_as<T, isize>;

template<typename T>
concept UnsignedElement = IntegerElement<T> && ! T::IS_SIGNED;

template<typename T>
concept FloatElement = mtp::same_as<T, f32> || mtp::same_as<T, f64>;

template<typename T>
concept Element = IntegerElement<T> || FloatElement<T>;

template<size_t N>
concept LaneCount = N > 0 && N <= 64 && (N & (N - 1)) == 0;

template<Element T, size_t N>
    requires LaneCount<N>
class Simd;

/// A lane predicate with an unspecified object representation.
template<size_t N>
    requires LaneCount<N>
class Mask {
    using Bits = bool __attribute__((ext_vector_type(N)));
    Bits bits_ {};

    explicit Mask(Bits bits) noexcept: bits_(bits) {}

    template<Element T, size_t M>
        requires LaneCount<M>
    friend class Simd;

public:
    Mask() noexcept = default;
    static constexpr usize LANES { N };

    static auto splat(bool value) noexcept -> Mask { return Mask(Bits(value)); }

    /// Selects the first min(count, N) lanes.
    static auto first_n(usize count) noexcept -> Mask {
        // Construct through integer lanes: Clang bool-vector element writes are unsupported.
        using Indices = uint8_t __attribute__((ext_vector_type(N)));
        Indices indices {};
        for (size_t i = 0; i < N; ++i) indices[i] = uint8_t(i);
        auto limit = count.to_primitive() < N ? count.to_primitive() : N;
        return Mask(__builtin_convertvector(indices < Indices(uint8_t(limit)), Bits));
    }

    auto operator[](usize index) const noexcept -> bool {
        if (index.to_primitive() >= N) [[unlikely]]
            panic { "SIMD mask index out of bounds" };
        using Lanes = uint8_t __attribute__((ext_vector_type(N)));
        return __builtin_convertvector(bits_, Lanes)[index.to_primitive()] != 0;
    }

    auto any() const noexcept -> bool { return __builtin_popcountg(bits_) != 0; }
    auto all() const noexcept -> bool { return __builtin_popcountg(bits_) == N; }
    auto count() const noexcept -> usize { return usize(__builtin_popcountg(bits_)); }
    auto first_set() const noexcept -> Option<usize> {
        auto index = __builtin_ctzg(bits_, int(N));
        if (index == N) return None();
        return Some(usize(index));
    }

    auto operator&(Mask rhs) const noexcept -> Mask { return Mask(bits_ & rhs.bits_); }
    auto operator|(Mask rhs) const noexcept -> Mask { return Mask(bits_ | rhs.bits_); }
    auto operator^(Mask rhs) const noexcept -> Mask { return Mask(bits_ ^ rhs.bits_); }
    auto operator~() const noexcept -> Mask { return Mask(~bits_); }
    auto operator==(Mask rhs) const noexcept -> bool { return ! (*this ^ rhs).any(); }

    /// Both arguments are evaluated before selection.
    template<Element T>
    auto select(Simd<T, N> yes, Simd<T, N> no) const noexcept -> Simd<T, N>;
};

/// A fixed lane count; integer arithmetic wraps in every build configuration.
template<Element T, size_t N>
    requires LaneCount<N>
class Simd {
    using Primitive   = typename T::primitive_type;
    using Raw         = Primitive __attribute__((ext_vector_type(N)));
    using Unsigned    = mtp::cond<sizeof(Primitive) == 1,
                                  uint8_t,
                                  mtp::cond<sizeof(Primitive) == 2,
                                            uint16_t,
                                            mtp::cond<sizeof(Primitive) == 4, uint32_t, uint64_t>>>;
    using UnsignedRaw = Unsigned __attribute__((ext_vector_type(N)));
    // Element is a closed set of transparent numeric wrappers.
    static_assert(mtp::transparent<T, Primitive> && mtp::triv_copyable<T>);
    static_assert(sizeof(Raw) == N * sizeof(Primitive));
    Raw values_ {};

    explicit Simd(const Raw& values) noexcept: values_(values) {}
    friend class Mask<N>;
    template<Element U, size_t M>
        requires LaneCount<M>
    friend class Simd;

    template<typename F>
    auto classify_lanes(F predicate) const noexcept -> Mask<N> {
        using Lanes = uint8_t __attribute__((ext_vector_type(N)));
        Lanes result {};
        for (size_t i = 0; i < N; ++i) result[i] = predicate(T(values_[i]));
        return Mask<N>(__builtin_convertvector(result, typename Mask<N>::Bits));
    }

    template<bool SquareRoot>
    auto reciprocal_estimate() const noexcept -> Simd
        requires mtp::same_as<T, f32>
    {
        constexpr size_t width = arch::reciprocal_estimate_width<N>;
        if constexpr (N < width) {
            auto padded = Simd<T, width>::splat(T(1));
            for (size_t i = 0; i < N; ++i) padded.values_[i] = values_[i];
            auto estimate = padded.template reciprocal_estimate<SquareRoot>();
            Simd result;
            for (size_t i = 0; i < N; ++i) result.values_[i] = estimate.values_[i];
            return result;
        } else if constexpr (N > width) {
            auto [low, high] = split();
            return low.template reciprocal_estimate<SquareRoot>().concat(
                high.template reciprocal_estimate<SquareRoot>());
        } else {
            return Simd(arch::reciprocal_estimate<SquareRoot>(values_));
        }
    }

public:
    using value_type = T;
    using bits_type  = mtp::cond<sizeof(Primitive) == 4, u32, u64>;
    static constexpr usize LANES { N };
    Simd() noexcept = default;

    static auto splat(T value) noexcept -> Simd { return Simd(Raw(value.to_primitive())); }

    static auto from_array(const array<T, N>& values) noexcept -> Simd {
        return from_slice(values.as_slice());
    }
    auto to_array() const noexcept -> array<T, N> {
        array<T, N> result {};
        copy_to_slice(result.as_mut_slice());
        return result;
    }

    /// Reads N initialized elements; the caller guarantees readable storage.
    /// Element alignment is sufficient; SIMD alignment is not required.
    static auto load_unaligned(const typename slice<T>::storage_type* source) noexcept -> Simd {
        Raw values;
        __builtin_memcpy(&values, source, N * sizeof(Primitive));
        return Simd(values);
    }

    /// Writes N elements; the caller guarantees writable initialized storage.
    /// Element alignment is sufficient; SIMD alignment is not required.
    void store_unaligned(typename slice<T>::storage_type* destination) const noexcept {
        __builtin_memcpy(destination, &values_, N * sizeof(Primitive));
    }

    /// Loads N elements, panicking if the slice is too short.
    static auto from_slice(slice<T> values) noexcept -> Simd {
        if (values.len().to_primitive() < N) panic { "SIMD input slice too short" };
        return load_unaligned(values.as_raw_ptr());
    }

    /// Missing lanes retain the corresponding fallback value.
    static auto load_or(slice<T> values, Simd fallback) noexcept -> Simd {
        if (values.len().to_primitive() >= N) return from_slice(values);
        for (size_t i = 0; i < values.len().to_primitive(); ++i)
            fallback.values_[i] = values[usize(i)].to_primitive();
        return fallback;
    }

    /// Each enabled index must be in bounds. Disabled lanes never read memory.
    template<UnsignedElement I>
    [[unsafe]]
    static auto gather_select_unchecked(slice<T>   values,
                                        Mask<N>    enable,
                                        Simd<I, N> indices,
                                        Simd       fallback) noexcept -> Simd {
        if (values.is_empty()) return fallback;
        [[unsafe]] {
            const Primitive* base;
            if constexpr (mtp::same_as<T, u8>)
                base = reinterpret_cast<const uint8_t*>(values.as_raw_ptr());
            else
                base = values.as_raw_ptr()->as_ptr();
            // Clang sign-extends gather offsets. Only narrow when the range is known at compile time.
            if constexpr (sizeof(size_t) > 4 && sizeof(I) >= 4) {
                const auto len = values.len().to_primitive();
                if (! __builtin_constant_p(len) || len > (uint32_t(1) << 31)) {
                    using Wide   = size_t __attribute__((ext_vector_type(N)));
                    auto offsets = __builtin_convertvector(indices.values_, Wide);
                    return Simd(
                        __builtin_masked_gather(enable.bits_, offsets, base, fallback.values_));
                }
            }
            using Offsets = uint32_t __attribute__((ext_vector_type(N)));
            auto offsets  = __builtin_convertvector(indices.values_, Offsets);
            return Simd(__builtin_masked_gather(enable.bits_, offsets, base, fallback.values_));
        }
    }

    /// Reads enabled, in-bounds elements by index, retaining fallback in all other lanes.
    template<UnsignedElement I>
    static auto
    gather_select(slice<T> values, Mask<N> enable, Simd<I, N> indices, Simd fallback) noexcept
        -> Simd {
        if (values.len().to_primitive() <= I::MAX.to_primitive()) {
            auto limit = rstd::as_cast<I>(values.len());
            enable     = enable & indices.simd_lt(Simd<I, N>::splat(limit));
        }
        [[unsafe]] { return gather_select_unchecked(values, enable, indices, fallback); }
    }

    template<UnsignedElement I>
    static auto gather_or(slice<T> values, Simd<I, N> indices, Simd fallback) noexcept -> Simd {
        return gather_select(values, Mask<N>::splat(true), indices, fallback);
    }

    template<UnsignedElement I>
    static auto gather_or_default(slice<T> values, Simd<I, N> indices) noexcept -> Simd {
        return gather_or(values, indices, Simd {});
    }

    /// Writes N elements, panicking before writing if the slice is too short.
    void copy_to_slice(mut_ref<T[]> output) const noexcept {
        if (output.len().to_primitive() < N) panic { "SIMD output slice too short" };
        store_unaligned(output.as_raw_ptr());
    }

    /// Writes only min(output.len(), N) elements.
    void store_partial(mut_ref<T[]> output) const noexcept {
        if (output.len().to_primitive() >= N) {
            copy_to_slice(output);
            return;
        }
        for (size_t i = 0; i < output.len().to_primitive(); ++i) output[usize(i)] = T(values_[i]);
    }

    auto operator[](usize index) const noexcept -> T {
        if (index.to_primitive() >= N) [[unlikely]]
            panic { "SIMD lane index out of bounds" };
        return T(values_[index.to_primitive()]);
    }
    auto with_lane(usize index, T value) const noexcept -> Simd {
        if (index.to_primitive() >= N) [[unlikely]]
            panic { "SIMD lane index out of bounds" };
        auto result                          = *this;
        result.values_[index.to_primitive()] = value.to_primitive();
        return result;
    }

    auto simd_eq(Simd rhs) const noexcept -> Mask<N> {
        return Mask<N>(__builtin_convertvector(values_ == rhs.values_, typename Mask<N>::Bits));
    }
    auto simd_ne(Simd rhs) const noexcept -> Mask<N> { return ~simd_eq(rhs); }
    auto simd_lt(Simd rhs) const noexcept -> Mask<N> {
        return Mask<N>(__builtin_convertvector(values_ < rhs.values_, typename Mask<N>::Bits));
    }
    auto simd_le(Simd rhs) const noexcept -> Mask<N> {
        return Mask<N>(__builtin_convertvector(values_ <= rhs.values_, typename Mask<N>::Bits));
    }
    auto simd_gt(Simd rhs) const noexcept -> Mask<N> { return rhs.simd_lt(*this); }
    auto simd_ge(Simd rhs) const noexcept -> Mask<N> { return rhs.simd_le(*this); }
    auto operator==(Simd rhs) const noexcept -> bool { return simd_eq(rhs).all(); }

    auto operator+(Simd rhs) const noexcept -> Simd {
        if constexpr (IntegerElement<T>) {
            auto result = __builtin_bit_cast(UnsignedRaw, values_) +
                          __builtin_bit_cast(UnsignedRaw, rhs.values_);
            return Simd(__builtin_bit_cast(Raw, result));
        } else {
            return Simd(values_ + rhs.values_);
        }
    }
    auto operator-(Simd rhs) const noexcept -> Simd {
        if constexpr (IntegerElement<T>) {
            auto result = __builtin_bit_cast(UnsignedRaw, values_) -
                          __builtin_bit_cast(UnsignedRaw, rhs.values_);
            return Simd(__builtin_bit_cast(Raw, result));
        } else {
            return Simd(values_ - rhs.values_);
        }
    }
    auto operator*(Simd rhs) const noexcept -> Simd {
        if constexpr (IntegerElement<T>) {
            auto result = __builtin_bit_cast(UnsignedRaw, values_) *
                          __builtin_bit_cast(UnsignedRaw, rhs.values_);
            return Simd(__builtin_bit_cast(Raw, result));
        } else {
            return Simd(values_ * rhs.values_);
        }
    }
    auto operator&(Simd rhs) const noexcept -> Simd
        requires IntegerElement<T>
    {
        return Simd(values_ & rhs.values_);
    }
    auto operator|(Simd rhs) const noexcept -> Simd
        requires IntegerElement<T>
    {
        return Simd(values_ | rhs.values_);
    }
    auto operator^(Simd rhs) const noexcept -> Simd
        requires IntegerElement<T>
    {
        return Simd(values_ ^ rhs.values_);
    }
    auto operator~() const noexcept -> Simd
        requires IntegerElement<T>
    {
        return Simd(~values_);
    }

    auto operator/(Simd rhs) const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(values_ / rhs.values_);
    }

    auto operator-() const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(-values_);
    }

    auto abs() const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(__builtin_elementwise_abs(values_));
    }

    auto copysign(Simd sign) const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(__builtin_elementwise_copysign(values_, sign.values_));
    }

    auto floor() const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(__builtin_elementwise_floor(values_));
    }

    auto sqrt() const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(__builtin_elementwise_sqrt(values_));
    }

    /// Exponentials, logarithms and floating powers may require the target math library.
    auto exp() const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(__builtin_elementwise_exp(values_));
    }

    auto exp2() const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(__builtin_elementwise_exp2(values_));
    }

    auto ln() const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(__builtin_elementwise_log(values_));
    }

    auto log2() const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(__builtin_elementwise_log2(values_));
    }

    auto log10() const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(__builtin_elementwise_log10(values_));
    }

    auto powf(Simd exponent) const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(__builtin_elementwise_pow(values_, exponent.values_));
    }

    auto powf(T exponent) const noexcept -> Simd
        requires FloatElement<T>
    {
        return powf(splat(exponent));
    }

    /// Uses the scalar powi multiplication order with one exponent for all lanes.
    auto powi(i32 exponent) const noexcept -> Simd
        requires FloatElement<T>
    {
        return float_powi(*this, exponent.to_primitive(), splat(T(1)));
    }

    /// Unrefined reciprocal estimate using SSE/AVX or NEON; other targets use division.
    /// Accuracy, subnormal handling and floating-point exceptions are target-dependent.
    /// SSE/AVX treats subnormal inputs as zero; NEON follows the target FP control state.
    auto recip_estimate() const noexcept -> Simd
        requires mtp::same_as<T, f32>
    {
        return reciprocal_estimate<false>();
    }

    /// Unrefined reciprocal square root using SSE/AVX or NEON; other targets use sqrt and division.
    /// Accuracy, subnormal handling and floating-point exceptions are target-dependent.
    /// SSE/AVX treats subnormal inputs as zero; NEON follows the target FP control state.
    auto rsqrt_estimate() const noexcept -> Simd
        requires mtp::same_as<T, f32>
    {
        return reciprocal_estimate<true>();
    }

    /// Fused multiplication and addition with a single rounding.
    auto mul_add(Simd multiplier, Simd addend) const noexcept -> Simd
        requires FloatElement<T>
    {
        return Simd(__builtin_elementwise_fma(values_, multiplier.values_, addend.values_));
    }

    auto min(Simd rhs) const noexcept -> Simd {
        return Simd(__builtin_elementwise_min(values_, rhs.values_));
    }
    auto max(Simd rhs) const noexcept -> Simd {
        return Simd(__builtin_elementwise_max(values_, rhs.values_));
    }

    auto is_nan() const noexcept -> Mask<N>
        requires FloatElement<T>
    {
        return classify_lanes([](T value) {
            return value.is_nan();
        });
    }

    auto is_infinite() const noexcept -> Mask<N>
        requires FloatElement<T>
    {
        return classify_lanes([](T value) {
            return value.is_infinite();
        });
    }

    auto is_finite() const noexcept -> Mask<N>
        requires FloatElement<T>
    {
        return classify_lanes([](T value) {
            return value.is_finite();
        });
    }

    auto is_normal() const noexcept -> Mask<N>
        requires FloatElement<T>
    {
        return classify_lanes([](T value) {
            return value.is_normal();
        });
    }

    auto is_subnormal() const noexcept -> Mask<N>
        requires FloatElement<T>
    {
        return classify_lanes([](T value) {
            return value.is_subnormal();
        });
    }

    auto is_sign_negative() const noexcept -> Mask<N>
        requires FloatElement<T>
    {
        return classify_lanes([](T value) {
            return value.is_sign_negative();
        });
    }

    auto is_sign_positive() const noexcept -> Mask<N>
        requires FloatElement<T>
    {
        return classify_lanes([](T value) {
            return value.is_sign_positive();
        });
    }

    auto wrapping_neg() const noexcept -> Simd
        requires IntegerElement<T>
    {
        return Simd() - *this;
    }

    auto wrapping_abs() const noexcept -> Simd
        requires(IntegerElement<T> && T::IS_SIGNED)
    {
        return Simd(__builtin_elementwise_abs(values_));
    }

    /// Returns the high half of each widened 16-bit product.
    [[gnu::always_inline]]
    auto mul_high(Simd rhs) const noexcept -> Simd
        requires(mtp::same_as<T, i16> || mtp::same_as<T, u16>)
    {
        using WideElement = mtp::cond<T::IS_SIGNED, int32_t, uint32_t>;
        using Wide        = WideElement __attribute__((ext_vector_type(N)));
        const auto a      = __builtin_convertvector(values_, Wide);
        const auto b      = __builtin_convertvector(rhs.values_, Wide);
        return Simd(__builtin_convertvector((a * b) >> Wide(16), Raw));
    }

    /// Adds adjacent widened signed products in lane order, wrapping the sum to 32 bits.
    [[gnu::always_inline]]
    auto widening_mul_pairwise_add(Simd rhs) const noexcept
        requires(mtp::same_as<T, i16> && N > 1)
    {
        using Wide          = int32_t __attribute__((ext_vector_type(N)));
        using WideBits      = uint32_t __attribute__((ext_vector_type(N)));
        using Result        = Simd<i32, N / 2>;
        const auto a        = __builtin_convertvector(values_, Wide);
        const auto b        = __builtin_convertvector(rhs.values_, Wide);
        const auto products = __builtin_bit_cast(WideBits, a * b);
        return [&]<size_t... I>(mtp::index_sequence<I...>) {
            const auto even = __builtin_shufflevector(products, products, (2 * I)...);
            const auto odd  = __builtin_shufflevector(products, products, (2 * I + 1)...);
            return Result(__builtin_bit_cast(typename Result::Raw, even + odd));
        }(mtp::make_index_sequence<N / 2> {});
    }

    auto saturating_add(Simd rhs) const noexcept -> Simd
        requires IntegerElement<T>
    {
        return Simd(__builtin_elementwise_add_sat(values_, rhs.values_));
    }

    auto saturating_sub(Simd rhs) const noexcept -> Simd
        requires IntegerElement<T>
    {
        return Simd(__builtin_elementwise_sub_sat(values_, rhs.values_));
    }

    template<UnsignedElement U>
    auto wrapping_shl(Simd<U, N> counts) const noexcept -> Simd
        requires IntegerElement<T>
    {
        using CountRaw  = typename Simd<U, N>::Raw;
        auto normalized = counts.values_ & CountRaw(sizeof(Primitive) * 8 - 1);
        auto shifts     = __builtin_convertvector(normalized, UnsignedRaw);
        return Simd(__builtin_bit_cast(Raw, __builtin_bit_cast(UnsignedRaw, values_) << shifts));
    }

    template<UnsignedElement U>
    auto wrapping_shr(Simd<U, N> counts) const noexcept -> Simd
        requires IntegerElement<T>
    {
        using CountRaw  = typename Simd<U, N>::Raw;
        auto normalized = counts.values_ & CountRaw(sizeof(Primitive) * 8 - 1);
        return Simd(values_ >> __builtin_convertvector(normalized, Raw));
    }

    auto wrapping_shl(u64 count) const noexcept -> Simd
        requires IntegerElement<T>
    {
        return wrapping_shl(Simd<u64, N>::splat(count));
    }

    auto wrapping_shr(u64 count) const noexcept -> Simd
        requires IntegerElement<T>
    {
        return wrapping_shr(Simd<u64, N>::splat(count));
    }

    template<Element U>
    auto cast() const noexcept -> Simd<U, N> {
        Simd<U, N> result;
        for (size_t i = 0; i < N; ++i)
            result.values_[i] = rstd::as_cast<U>(T(values_[i])).to_primitive();
        return result;
    }

    /// Clamps each integer lane to the destination type's range before converting.
    template<IntegerElement U>
    [[gnu::always_inline]]
    auto saturating_cast() const noexcept -> Simd<U, N>
        requires IntegerElement<T>
    {
        using To     = typename U::primitive_type;
        using Result = Simd<U, N>;
        auto clamped = values_;
        if constexpr (T::IS_SIGNED && ! U::IS_SIGNED) {
            clamped = __builtin_elementwise_max(clamped, Raw(0));
        } else if constexpr (T::IS_SIGNED && sizeof(To) < sizeof(Primitive)) {
            clamped = __builtin_elementwise_max(clamped, Raw(Primitive(U::MIN.to_primitive())));
        }
        if constexpr (sizeof(To) < sizeof(Primitive) ||
                      (sizeof(To) == sizeof(Primitive) && ! T::IS_SIGNED && U::IS_SIGNED)) {
            clamped = __builtin_elementwise_min(clamped, Raw(Primitive(U::MAX.to_primitive())));
        }
        return Result(__builtin_convertvector(clamped, typename Result::Raw));
    }

    template<Element U>
        requires(sizeof(typename U::primitive_type) == sizeof(Primitive))
    auto bit_cast() const noexcept -> Simd<U, N> {
        return Simd<U, N>(__builtin_bit_cast(typename Simd<U, N>::Raw, values_));
    }

    auto to_bits() const noexcept -> Simd<bits_type, N>
        requires FloatElement<T>
    {
        return bit_cast<bits_type>();
    }

    static auto from_bits(Simd<bits_type, N> bits) noexcept -> Simd
        requires FloatElement<T>
    {
        return bits.template bit_cast<T>();
    }

    template<size_t... Indices>
        requires(LaneCount<sizeof...(Indices)> && ((Indices < N) && ...))
    auto swizzle() const noexcept -> Simd<T, sizeof...(Indices)> {
        return Simd<T, sizeof...(Indices)>(__builtin_shufflevector(values_, values_, Indices...));
    }

    template<size_t... Indices>
        requires(LaneCount<sizeof...(Indices)> && ((Indices < 2 * N) && ...))
    auto swizzle(Simd other) const noexcept -> Simd<T, sizeof...(Indices)> {
        return Simd<T, sizeof...(Indices)>(
            __builtin_shufflevector(values_, other.values_, Indices...));
    }

    auto concat(Simd other) const noexcept
        requires(N <= 32)
    {
        return [&]<size_t... I>(mtp::index_sequence<I...>) {
            return swizzle<I...>(other);
        }(mtp::make_index_sequence<2 * N> {});
    }

    auto split() const noexcept
        requires(N > 1)
    {
        return [&]<size_t... I>(mtp::index_sequence<I...>) {
            return tuple { swizzle<I...>(), swizzle<(I + N / 2)...>() };
        }(mtp::make_index_sequence<N / 2> {});
    }

    /// Returns the low and high halves of a0,b0,a1,b1,... .
    auto interleave(Simd other) const noexcept {
        return [&]<size_t... I>(mtp::index_sequence<I...>) {
            return tuple { swizzle<(I / 2 + (I % 2) * N)...>(other),
                           swizzle<((I + N) / 2 + ((I + N) % 2) * N)...>(other) };
        }(mtp::make_index_sequence<N> {});
    }

    /// Inverse of interleave, with *this as the low half.
    auto deinterleave(Simd high) const noexcept {
        return [&]<size_t... I>(mtp::index_sequence<I...>) {
            return tuple { swizzle<(2 * I)...>(high), swizzle<(2 * I + 1)...>(high) };
        }(mtp::make_index_sequence<N> {});
    }

    auto reduce_min() const noexcept -> T {
        if constexpr (N == 1)
            return T(values_[0]);
        else {
            auto [low, high] = split();
            return low.reduce_min().min(high.reduce_min());
        }
    }
    auto reduce_max() const noexcept -> T {
        if constexpr (N == 1)
            return T(values_[0]);
        else {
            auto [low, high] = split();
            return low.reduce_max().max(high.reduce_max());
        }
    }
    auto reduce_and() const noexcept -> T
        requires IntegerElement<T>
    {
        return T(__builtin_reduce_and(values_));
    }
    auto reduce_or() const noexcept -> T
        requires IntegerElement<T>
    {
        return T(__builtin_reduce_or(values_));
    }
    auto reduce_xor() const noexcept -> T
        requires IntegerElement<T>
    {
        return T(__builtin_reduce_xor(values_));
    }

    /// Balanced pairwise addition; no initial +0 and no fast-math assumptions.
    auto reduce_sum_unordered() const noexcept -> T
        requires FloatElement<T>
    {
#pragma clang fp reassociate(off)
#pragma clang fp contract(off)
        if constexpr (N == 1)
            return T(values_[0]);
        else {
            auto [low, high] = split();
            return low.reduce_sum_unordered() + high.reduce_sum_unordered();
        }
    }

    auto reduce_sum() const noexcept -> T
        requires IntegerElement<T>
    {
        auto value = __builtin_reduce_add(__builtin_bit_cast(UnsignedRaw, values_));
        return T(__builtin_bit_cast(Primitive, value));
    }

    /// Adds lanes from index zero upwards to initial, without reassociation.
    auto reduce_sum_ordered(T initial = T()) const noexcept -> T
        requires FloatElement<T>
    {
#pragma clang fp reassociate(off)
#pragma clang fp contract(off)
        auto result = initial.to_primitive();
        for (size_t i = 0; i < N; ++i) result += values_[i];
        return T(result);
    }
};

template<size_t N>
    requires LaneCount<N>
template<Element T>
auto Mask<N>::select(Simd<T, N> yes, Simd<T, N> no) const noexcept -> Simd<T, N> {
    using S =
        mtp::cond<sizeof(typename T::primitive_type) == 1,
                  int8_t,
                  mtp::cond<sizeof(typename T::primitive_type) == 2,
                            int16_t,
                            mtp::cond<sizeof(typename T::primitive_type) == 4, int32_t, int64_t>>>;
    using Predicate = S __attribute__((ext_vector_type(N)));
    auto predicate  = -__builtin_convertvector(bits_, Predicate);
    return Simd<T, N>(predicate ? yes.values_ : no.values_);
}

} // namespace rstd::simd
