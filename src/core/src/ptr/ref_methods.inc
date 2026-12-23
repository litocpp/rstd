    constexpr auto operator<=>(const Self& other) const noexcept
        requires (!mtp::DSTArray<T> || Mutable)
    {
        return this->p <=> other.p;
    }

    constexpr bool operator==(const Self& other) const noexcept
        requires (!mtp::DSTArray<T> || Mutable)
    {
        return this->p == other.p;
    }

    constexpr auto as_ref() const noexcept -> ref<T>
        requires Mutable
    {
        return rstd::from_raw_parts<ref<T>>(*this);
    }

    constexpr auto as_ptr() const noexcept -> ptr<T> {
        return rstd::from_raw_parts<ptr<T>>(*this);
    }
    constexpr auto as_mut_ptr() const noexcept -> mut_ptr<T>
        requires Mutable
    {
        return rstd::from_raw_parts<mut_ptr<T>>(*this);
    }
