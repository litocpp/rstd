export module rstd.core:slice.index;
import :iter.range;
import :num.types;
import :option;
import :ptr.ptr;

export namespace rstd::slice_
{

/// Converts a valid index range to half-open bounds within the given length.
template<RangeIndex Index>
constexpr auto try_range(Index indices, usize length) noexcept -> Option<iter::Range<usize>> {
    usize start {};
    auto  end = length;
    if constexpr (mtp::same_as<Index, iter::Range<usize>>) {
        start = indices.start;
        end   = indices.fin;
    } else if constexpr (mtp::same_as<Index, iter::RangeFrom<usize>>) {
        start = indices.start;
    } else if constexpr (mtp::same_as<Index, iter::RangeTo<usize>>) {
        end = indices.fin;
    } else if constexpr (mtp::same_as<Index, iter::RangeInclusive<usize>>) {
        if (indices.fin >= length) return None();
        start = indices.start;
        end   = indices.fin + usize(1);
    } else if constexpr (mtp::same_as<Index, iter::RangeToInclusive<usize>>) {
        return try_range(iter::RangeInclusive { usize(), indices.fin }, length);
    }
    if (start > end || end > length) return None();
    return Some(iter::range(start, end));
}

} // namespace rstd::slice_
