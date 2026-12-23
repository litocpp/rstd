template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::iter() const -> iter::SliceIter<element_type>
{
    return iter::from_slice(this->deref());
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::iter_mut() -> iter::SliceIterMut<element_type>
    requires Mutable
{
    return iter::from_slice_mut(*this);
}
