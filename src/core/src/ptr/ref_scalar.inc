    constexpr bool operator==(const element_type& other) const noexcept
        requires (!mtp::DST<T>)
    {
        return this->get() == other;
    }

    /// The storage covers one live aligned slot.
    [[unsafe]]
    static constexpr auto from_bytes(mtp::cond<Mutable, byte, const byte>* storage
                                     [[clang::lifetimebound]]) noexcept -> Self
        requires(! mtp::DST<T>) && ptr_detail::byte_addressed<element_type>
    {
        Self result {};
        result.p = storage;
        return result;
    }

    /// \name Normal
    /// @{
    /// The pointee is live, initialized and suitably aligned for this borrow.
    [[unsafe]]
    static constexpr auto from_raw_parts(pointee_type* p [[clang::lifetimebound]]) noexcept -> Self
        requires(! mtp::DST<T>)
    {
        Self result {};
        result.p = ptr_detail::address<T>(p);
        return result;
    }

    static constexpr auto from_ref(pointee_type& value [[clang::lifetimebound]]) noexcept -> Self
        requires(! mtp::DST<T>)
    {
        [[unsafe]] { return Self::from_raw_parts(rstd::addressof(value)); }
    }

    static auto from_ref(pointee_type&&) -> Self = delete;
    /// @}
