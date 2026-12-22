export module rstd.core:char_.utf16;
import :num.types;
import :char_.utf8;
import :slice;
import rstd.basic;

export namespace rstd::char_
{

/// A zero width indicates empty input or an unpaired surrogate.
constexpr auto try_decode_utf16(slice<u16> input) noexcept -> tuple<char32_t, usize> {
    if (input.is_empty()) return { REPLACEMENT, usize() };
    char32_t first = input[usize()].to_primitive();
    if (first < 0xd800 || first > 0xdfff) return { first, usize(1) };
    if (first < 0xdc00 && input.len() > usize(1)) {
        char32_t second = input[usize(1)].to_primitive();
        if (second >= 0xdc00 && second <= 0xdfff)
            return { 0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00), usize(2) };
    }
    return { REPLACEMENT, usize() };
}

/// Decodes one scalar, consuming a single invalid surrogate as U+FFFD.
constexpr auto decode_utf16(slice<u16> input) noexcept -> tuple<char32_t, usize> {
    auto [cp, width] = try_decode_utf16(input);
    return { cp, width == usize() && ! input.is_empty() ? usize(1) : width };
}

struct Utf8Progress {
    usize read {};
    usize written {};
};

/// Counts UTF-16 code units read and UTF-8 bytes written. Never splits a scalar.
constexpr auto utf16_to_utf8_lossy(slice<u16> input, mut_ref<u8[]> output) noexcept
    -> Utf8Progress {
    Utf8Progress progress;
    while (progress.read < input.len() && progress.written < output.len()) {
        const auto [scalar, units] =
            decode_utf16(input.subslice(progress.read, input.len() - progress.read));
        const auto width = len_utf8_scalar(scalar);
        if (width > output.len() - progress.written) break;
        encode_utf8_scalar(scalar, output.subslice(progress.written, width).as_raw_ptr());
        progress.read += units;
        progress.written += width;
    }
    return progress;
}
} // namespace rstd::char_
