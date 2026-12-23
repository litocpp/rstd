template<mtp::DSTArray T>
template<slice_::RangeIndex Index>
constexpr auto RSTD_VIEW<T>::operator[](Index indices) const noexcept -> Self
{
    if constexpr (mtp::same_as<Index, iter::RangeFull>) {
        return *this;
    } else {
        auto bounds = slice_::try_range(indices, len());
        if (bounds.is_none()) [[unlikely]]
            ptr_detail::panic_slice_index();
        return subslice(bounds->start, bounds->fin - bounds->start);
    }
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::get(usize index) const noexcept
    -> Option<ref<element_type>>
{
    if (index >= len()) return None();
    [[unsafe]] { return Some(get_unchecked(index)); }
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::get(usize start, usize count) const noexcept
    -> Option<ref<T>>
{
    if (! contains_range(start, count)) return None();
    [[unsafe]] { return Some(get_unchecked(start, count)); }
}

template<mtp::DSTArray T>
template<slice_::RangeIndex Index>
constexpr auto RSTD_VIEW<T>::get(Index indices) const noexcept -> Option<ref<T>>
{
    auto bounds = slice_::try_range(indices, len());
    if (bounds.is_none()) return None();
    [[unsafe]] { return Some(get_unchecked(bounds->start, bounds->fin - bounds->start)); }
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::get_mut(usize index) const noexcept
    -> Option<mut_ref<element_type>>
    requires Mutable
{
    if (index >= len()) return None();
    [[unsafe]] { return Some(get_unchecked_mut(index)); }
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::get_mut(usize start, usize count) const noexcept
    -> Option<mut_ref<T>>
    requires Mutable
{
    if (! contains_range(start, count)) return None();
    [[unsafe]] { return Some(get_unchecked_mut(start, count)); }
}

template<mtp::DSTArray T>
template<slice_::RangeIndex Index>
constexpr auto RSTD_VIEW<T>::get_mut(Index indices) const noexcept
    -> Option<mut_ref<T>>
    requires Mutable
{
    auto bounds = slice_::try_range(indices, len());
    if (bounds.is_none()) return None();
    [[unsafe]] { return Some(get_unchecked_mut(bounds->start, bounds->fin - bounds->start)); }
}

template<mtp::DSTArray T>
template<slice_::RangeIndex Index>
constexpr auto RSTD_VIEW<T>::get_unchecked(Index indices) const noexcept -> ref<T>
{
    [[unsafe]] {
        auto bounds = slice_::try_range(indices, len()).unwrap_unchecked();
        return get_unchecked(bounds.start, bounds.fin.wrapping_sub(bounds.start));
    }
}

template<mtp::DSTArray T>
template<slice_::RangeIndex Index>
constexpr auto RSTD_VIEW<T>::get_unchecked_mut(Index indices) const noexcept
    -> mut_ref<T>
    requires Mutable
{
    [[unsafe]] {
        auto bounds = slice_::try_range(indices, len()).unwrap_unchecked();
        return get_unchecked_mut(bounds.start, bounds.fin.wrapping_sub(bounds.start));
    }
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::first() const noexcept -> Option<ref<element_type>>
{
    return get(usize());
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::last() const noexcept -> Option<ref<element_type>>
{
    if (is_empty()) return None();
    return get(len() - usize(1));
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::first_mut() const noexcept
    -> Option<mut_ref<element_type>>
    requires Mutable
{
    return get_mut(usize());
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::last_mut() const noexcept
    -> Option<mut_ref<element_type>>
    requires Mutable
{
    if (is_empty()) return None();
    return get_mut(len() - usize(1));
}
