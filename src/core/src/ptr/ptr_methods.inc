    /// Accesses a member of a live, initialized and suitably aligned pointee.
    [[unsafe]]
    constexpr pointee_type* operator->() const noexcept
        requires(! mtp::same_as<element_type, u8>)
    {
        return ptr_detail::element<T>(this->p);
    }
    constexpr auto operator<=>(const Self& other) const noexcept {
        return this->p <=> other.p;
    }

    constexpr bool operator==(const Self& other) const noexcept {
        return this->p == other.p;
    }

    constexpr bool operator==(std::nullptr_t) const noexcept { return this->p == nullptr; }

    constexpr auto as_ptr() const noexcept -> ptr<T>
        requires Mutable
    {
        return rstd::from_raw_parts<ptr<T>>(*this);
    }

    /// Borrows a live, initialized and suitably aligned pointee or range.
    [[unsafe]]
    constexpr auto as_ref() const noexcept -> ref<T> {
        return rstd::from_raw_parts<ref<T>>(*this);
    }

    /// Mutably borrows a live, initialized and suitably aligned pointee with exclusive access.
    [[unsafe]]
    constexpr auto as_mut_ref() const noexcept -> mut_ref<T>
        requires Mutable
    {
        return rstd::from_raw_parts<mut_ref<T>>(*this);
    }

    constexpr operator pointee_type*() const noexcept { return ptr_detail::element<T>(this->p); }

    constexpr void reset() noexcept { *this = {}; }
