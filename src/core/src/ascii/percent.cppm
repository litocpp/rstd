export module rstd.core:ascii.percent;
import :ascii;
import :char_.utf8;
import :array;
import :num.types;

namespace rstd::ascii
{
inline constexpr auto percent_digits = [] {
    array<rstd::uint8_t, 128> digits {};
    for (unsigned i = 0; i < 128; ++i) {
        auto value       = digit_value(u8(i), u8(16));
        digits[usize(i)] = value ? value->to_primitive() : 0xff;
    }
    return digits;
}();
} // namespace rstd::ascii

export namespace rstd::ascii
{
constexpr auto percent_encode(u8 octet) noexcept -> array<u8, 3> {
    auto hex = [](unsigned n) {
        return u8(n < 10 ? '0' + n : 'A' + n - 10);
    };
    return { u8('%'), hex(octet.to_primitive() >> 4), hex(octet.to_primitive() & 15) };
}

/// Reads a single %HH triplet from byte or UTF-16 input.
template<class Unit>
constexpr auto percent_decode(slice<Unit> input) noexcept -> Option<u8> {
    if (input.len() < usize(3) || input[usize()] != Unit('%')) return None();
    auto a = input[usize(1)].to_primitive();
    auto b = input[usize(2)].to_primitive();
    if ((a | b) >= 128) return None();
    auto high = percent_digits[usize(a)];
    auto low  = percent_digits[usize(b)];
    if ((high | low) >= 16) return None();
    return Some(u8((high << 4) | low));
}

/// Returns a scalar and the number of input code units occupied by its %HH triplets.
template<class Unit>
constexpr auto percent_decode_utf8(slice<Unit> input) noexcept -> Option<tuple<char32_t, usize>> {
    auto first = percent_decode(input);
    if (! first) return None();
    if (*first < u8(128)) return Some(tuple<char32_t, usize> { first->to_primitive(), usize(3) });
    usize pos(3);
    auto [cp, width] = char_::try_decode_utf8(*first, [&](u8& octet) {
        auto next = percent_decode(input.subslice(pos, input.len() - pos));
        if (! next) return false;
        octet = *next;
        pos += usize(3);
        return true;
    });
    if (width == usize()) return None();
    return Some(tuple<char32_t, usize> { cp, pos });
}
} // namespace rstd::ascii
