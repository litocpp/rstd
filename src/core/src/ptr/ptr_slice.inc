    /// The storage covers count aligned slots; no MaybeUninit array lifetime is required.
    static constexpr auto from_bytes(mtp::cond<Mutable, byte, const byte>* storage
                                     [[clang::lifetimebound]],
                                     usize count) noexcept -> Self
        requires mtp::DSTArray<T> && ptr_detail::byte_addressed<element_type>
    {
        return { .p = storage, .length = count };
    }

    /// \name Requires: DSTArray
    /// @{
    /// The pointer must address a live range containing the indexed element.
    [[unsafe]]
    constexpr decltype(auto) operator[](usize i) const noexcept
        requires mtp::DSTArray<T>
    {
        [[unsafe]] { return this->element_at(i); }
    }

    constexpr auto len() const noexcept
        requires mtp::DSTArray<T>
    {
        return this->length;
    }

    static constexpr auto from_raw_parts(pointee_type* p [[clang::lifetimebound]],
                                         usize       length) noexcept -> Self
        requires mtp::DSTArray<T> && mtp::is_aggregate<Self>
    {
        return { .p = ptr_detail::address<T>(p), .length = length };
    }

    constexpr auto metadata() const noexcept
        requires mtp::DSTArray<T>
    {
        return len();
    }
    /// @}
