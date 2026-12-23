export module rstd.core:slice.ops;
import :iter.range;
import :num.types;
export import :slice.index;
export import :slice;
export import :clone;
export import :marker;
import :panicking;
import :ptr;
import :option;

namespace rstd
{

#define RSTD_VIEW ref
#include "view_ops.inc"
#undef RSTD_VIEW
#define RSTD_VIEW mut_ref
#include "view_ops.inc"
#undef RSTD_VIEW

} // namespace rstd

namespace rstd::slice_::detail
{

[[gnu::cold]] [[noreturn]]
inline void
split_index_out_of_bounds(rstd::source_location loc = rstd::source_location::current()) {
    rstd::panic_message("slice split index out of bounds", loc);
}

[[gnu::cold]] [[noreturn]]
inline void length_mismatch(rstd::source_location loc = rstd::source_location::current()) {
    rstd::panic_message("source and destination slices have different lengths", loc);
}

} // namespace rstd::slice_::detail

namespace rstd::slice_
{

template<typename View, OneSidedRange Index>
constexpr auto split_views(View values, Index indices) noexcept -> Option<tuple<View, View>> {
    auto bounds = try_range(indices, values.len());
    if (! bounds) return None();
    const auto mid  = mtp::same_as<Index, iter::RangeFrom<usize>> ? bounds->start : bounds->fin;
    const auto rest = values.len() - mid;
    // Both ranges are in bounds. Keep the split address even for an empty tail.
    [[unsafe]] {
        if constexpr (requires { values.get_mut(mid, rest); }) {
            return Some(tuple<View, View> { values.get_unchecked_mut(usize(), mid),
                                            values.get_unchecked_mut(mid, rest) });
        } else {
            return Some(tuple<View, View> { values.get_unchecked(usize(), mid),
                                            values.get_unchecked(mid, rest) });
        }
    }
}

template<typename View, OneSidedRange Index>
constexpr auto take_range(View& values, Index indices) noexcept -> Option<View> {
    auto parts = split_views(values, indices);
    if (! parts) return None();
    auto [front, back] = parts.unwrap();
    if constexpr (mtp::same_as<Index, iter::RangeFrom<usize>>) {
        values = front;
        return Some(back);
    } else {
        values = back;
        return Some(front);
    }
}

} // namespace rstd::slice_

export namespace rstd::slice_
{

template<typename T>
    requires requires(T& a, T& b) { rstd::mem::swap(a, b); }
constexpr void swap(mut_ref<T[]> values, usize a, usize b) {
    if (a >= values.len() || b >= values.len()) [[unlikely]]
        rstd::panic("slice swap index out of bounds");
    auto pointer = mut_ptr<T>::from_raw_parts(values.as_raw_ptr());
    [[unsafe]] { ptr_::swap(pointer.add(a), pointer.add(b)); }
}

/// Borrows the two halves, or returns None if mid exceeds the length.
template<typename T>
constexpr auto split_at_checked(slice<T> values [[clang::lifetimebound]], usize mid) noexcept
    -> Option<tuple<slice<T>, slice<T>>> {
    return split_views(values, iter::RangeTo { mid });
}

/// Borrows two disjoint mutable halves, including empty endpoint slices.
template<typename T>
constexpr auto split_at_mut_checked(mut_ref<T[]> values [[clang::lifetimebound]],
                                    usize        mid) noexcept
    -> Option<tuple<mut_ref<T[]>, mut_ref<T[]>>> {
    return split_views(values, iter::RangeTo { mid });
}

template<typename T>
constexpr auto split_at_mut(mut_ref<T[]> values [[clang::lifetimebound]], usize mid)
    -> tuple<mut_ref<T[]>, mut_ref<T[]>> {
    auto parts = split_at_mut_checked(values, mid);
    if (! parts) [[unlikely]]
        detail::split_index_out_of_bounds();
    return parts.unwrap();
}

/// Takes a prefix or suffix and leaves the rest in values. Failure leaves values unchanged.
template<typename T, OneSidedRange Index>
constexpr auto split_off(slice<T>& values [[clang::lifetimebound]], Index indices) noexcept
    -> Option<slice<T>> {
    return take_range(values, indices);
}

/// Takes a mutable prefix or suffix, leaving the disjoint remainder in values.
template<typename T, OneSidedRange Index>
constexpr auto split_off_mut(mut_ref<T[]>& values [[clang::lifetimebound]], Index indices) noexcept
    -> Option<mut_ref<T[]>> {
    return take_range(values, indices);
}

template<typename T>
void copy_from_slice(mut_ref<T[]> destination, slice<T> source)
    requires Impled<T, Copy>
{
    if (destination.len() != source.len()) [[unlikely]]
        detail::length_mismatch();
    const auto from = ptr<T>::from_raw_parts(source.as_raw_ptr());
    const auto to   = mut_ptr<T>::from_raw_parts(destination.as_raw_ptr());
    [[unsafe]] { ptr_::copy(from, to, source.len()); }
}

template<typename T>
void clone_from_slice(mut_ref<T[]> destination, slice<T> source)
    requires Impled<T, clone::Clone>
{
    if (destination.len() != source.len()) [[unlikely]]
        detail::length_mismatch();

    if constexpr (Impled<T, Copy>) {
        copy_from_slice(destination, source);
    } else {
        for (rstd::size_t index = 0; index < source.len().to_primitive(); ++index) {
            as<clone::Clone>(destination[usize(index)]).clone_from(source[usize(index)]);
        }
    }
}

} // namespace rstd::slice_
