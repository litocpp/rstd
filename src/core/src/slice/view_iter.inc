template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::windows(usize width) const
    -> slice_::Windows<element_type>
{
    return slice_::windows(this->deref(), width);
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::chunks(usize width) const -> slice_::Chunks<element_type>
{
    return slice_::chunks(this->deref(), width);
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::chunks_mut(usize width)
    -> slice_::ChunksMut<element_type>
    requires Mutable
{
    return { *this, width };
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::chunks_exact(usize width) const
    -> slice_::ChunksExact<element_type>
{
    return slice_::chunks_exact(this->deref(), width);
}

template<mtp::DSTArray T>
constexpr auto RSTD_VIEW<T>::chunks_exact_mut(usize width)
    -> slice_::ChunksExactMut<element_type>
    requires Mutable
{
    return { *this, width };
}

template<mtp::DSTArray T>
template<typename P>
constexpr auto RSTD_VIEW<T>::chunk_by(P predicate) const
    -> slice_::ChunkBy<element_type, P>
{
    return { this->deref(), rstd::move(predicate) };
}

template<mtp::DSTArray T>
template<typename P>
constexpr auto RSTD_VIEW<T>::chunk_by_mut(P predicate)
    -> slice_::ChunkByMut<element_type, P>
    requires Mutable
{
    return { *this, rstd::move(predicate) };
}
