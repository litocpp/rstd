    /// The storage covers count live aligned slots; no MaybeUninit array lifetime is required.
    [[unsafe]]
    static constexpr auto from_bytes(mtp::cond<Mutable, byte, const byte>* storage
                                     [[clang::lifetimebound]],
                                     usize count) noexcept -> Self
        requires mtp::DSTArray<T> && ptr_detail::byte_addressed<element_type>
    {
        Self result {};
        result.p      = storage;
        result.length = count;
        return result;
    }

    /// \name Requires: DSTArray
    /// @{
    constexpr decltype(auto) operator[](usize i) const noexcept
    {
        return this->element_at(i);
    }

    /// Borrows the indexed range, panicking if its bounds are invalid.
    template<slice_::RangeIndex Index = iter::Range<usize>>
    constexpr auto operator[](Index indices) const noexcept -> Self;

    constexpr auto len() const noexcept -> usize
    {
        return this->length;
    }

    constexpr auto is_empty() const noexcept -> bool
    {
        return len() == usize();
    }

    constexpr auto subslice(usize start, usize count) const noexcept -> Self
    {
        if (! contains_range(start, count)) [[unlikely]]
            ptr_detail::panic_slice_index();
        if (count == usize()) return {};
        [[unsafe]] {
            if constexpr (Mutable)
                return get_unchecked_mut(start, count);
            else
                return get_unchecked(start, count);
        }
    }

    constexpr auto get(usize index) const noexcept -> Option<ref<element_type>>;
    /// Borrows count elements starting at start, or returns None if out of bounds.
    constexpr auto get(usize start, usize count) const noexcept -> Option<ref<T>>;
    template<slice_::RangeIndex Index = iter::Range<usize>>
    constexpr auto get(Index indices) const noexcept -> Option<ref<T>>;
    constexpr auto get_mut(usize index) const noexcept -> Option<mut_ref<element_type>>
        requires Mutable;
    constexpr auto get_mut(usize start, usize count) const noexcept -> Option<mut_ref<T>>
        requires Mutable;
    template<slice_::RangeIndex Index = iter::Range<usize>>
    constexpr auto get_mut(Index indices) const noexcept -> Option<mut_ref<T>>
        requires Mutable;

    /// The index must be less than len().
    [[unsafe]]
    constexpr auto get_unchecked(usize index) const noexcept -> ref<element_type>
    {
        [[unsafe]] { return offset_ptr(index).as_ref(); }
    }

    /// The index must be less than len().
    [[unsafe]]
    constexpr auto get_unchecked_mut(usize index) const noexcept -> mut_ref<element_type>
        requires Mutable
    {
        [[unsafe]] { return offset_ptr(index).as_mut_ref(); }
    }

    /// Requires start <= len() and count <= len() - start.
    [[unsafe]]
    constexpr auto get_unchecked(usize start, usize count) const noexcept -> ref<T>
    {
        [[unsafe]] { return ref<T>::from_raw_parts(offset_ptr(start).as_raw_ptr(), count); }
    }

    /// Requires an in-bounds range. Half-open bounds satisfy start <= end <= len().
    /// Inclusive bounds satisfy end < len() and start <= end + 1.
    /// Missing bounds default to zero or len(). Out-of-bounds ranges cause undefined behavior.
    template<slice_::RangeIndex Index = iter::Range<usize>>
    [[unsafe]]
    constexpr auto get_unchecked(Index indices) const noexcept -> ref<T>;

    /// Requires start <= len() and count <= len() - start.
    [[unsafe]]
    constexpr auto get_unchecked_mut(usize start, usize count) const noexcept -> mut_ref<T>
        requires Mutable
    {
        [[unsafe]] { return mut_ref<T>::from_raw_parts(offset_ptr(start).as_raw_ptr(), count); }
    }

    /// Borrows a mutable subrange with the same bounds preconditions as get_unchecked.
    template<slice_::RangeIndex Index = iter::Range<usize>>
    [[unsafe]]
    constexpr auto get_unchecked_mut(Index indices) const noexcept -> mut_ref<T>
        requires Mutable;

    // Endpoints borrow the backing storage, not the view object; empty views return None.
    constexpr auto first() const noexcept -> Option<ref<element_type>>;
    constexpr auto last() const noexcept -> Option<ref<element_type>>;
    constexpr auto first_mut() const noexcept -> Option<mut_ref<element_type>>
        requires Mutable;
    constexpr auto last_mut() const noexcept -> Option<mut_ref<element_type>>
        requires Mutable;

    /// Iterates over shared borrows of the elements, including on mutable slices.
    constexpr auto iter() const -> iter::SliceIter<element_type>;
    constexpr auto iter_mut() -> iter::SliceIterMut<element_type>
        requires Mutable;

    /// Overlapping windows are always read-only.
    constexpr auto windows(usize width) const -> slice_::Windows<element_type>;
    constexpr auto chunks(usize width) const -> slice_::Chunks<element_type>;
    constexpr auto chunks_mut(usize width) -> slice_::ChunksMut<element_type>
        requires Mutable;
    constexpr auto chunks_exact(usize width) const -> slice_::ChunksExact<element_type>;
    constexpr auto chunks_exact_mut(usize width) -> slice_::ChunksExactMut<element_type>
        requires Mutable;
    template<typename P>
    constexpr auto chunk_by(P predicate) const -> slice_::ChunkBy<element_type, P>;
    template<typename P>
    constexpr auto chunk_by_mut(P predicate) -> slice_::ChunkByMut<element_type, P>
        requires Mutable;

    /// The address and length describe a live initialized range for this borrow.
    [[unsafe]]
    static constexpr auto from_raw_parts(pointee_type* p [[clang::lifetimebound]],
                                         usize       length) noexcept -> Self
    {
        Self result {};
        result.p      = ptr_detail::address<T>(p);
        result.length = length;
        return result;
    }

    constexpr auto metadata() const noexcept
    {
        return len();
    }
    /// @}

private:
    constexpr bool contains_range(usize start, usize count) const noexcept
    {
        return start <= len() && count <= len() - start;
    }

    [[unsafe]]
    constexpr auto offset_ptr(usize index) const noexcept
    {
        using Pointer = mtp::cond<Mutable, mut_ptr<element_type>, ptr<element_type>>;
        [[unsafe]] { return Pointer::from_raw_parts(as_raw_ptr()).add(index); }
    }
