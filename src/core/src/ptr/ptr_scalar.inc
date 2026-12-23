    /// Dereferences a live, initialized and suitably aligned pointee.
    [[unsafe]]
    constexpr decltype(auto) operator*() const noexcept
        requires (!mtp::DST<T>)
    {
        [[unsafe]] { return this->get(); }
    }

    /// Compares the value of a live, initialized and suitably aligned pointee.
    [[unsafe]]
    constexpr bool operator==(const element_type& other) const noexcept
        requires (!mtp::DST<T>)
    {
        [[unsafe]] { return this->get() == other; }
    }
    /// Offsets within the same array or to its one-past-the-end position.
    [[unsafe]]
    constexpr auto add(usize count) const noexcept -> Self
        requires(! mtp::DST<T>)
    {
        auto result = *this;
        if (count != usize()) {
            [[unsafe]] { result.p += count.to_primitive() * ptr_detail::stride<T>(); }
        }
        return result;
    }

    /// Offsets within the same array or to its one-past-the-end position.
    [[unsafe]]
    constexpr auto sub(usize count) const noexcept -> Self
        requires(! mtp::DST<T>)
    {
        auto result = *this;
        if (count != usize()) {
            [[unsafe]] { result.p -= count.to_primitive() * ptr_detail::stride<T>(); }
        }
        return result;
    }

    /// Offsets within the same array or to its one-past-the-end position.
    [[unsafe]]
    constexpr auto offset(isize count) const noexcept -> Self
        requires(! mtp::DST<T>)
    {
        auto result = *this;
        if (count != isize()) {
            [[unsafe]] {
                result.p += count.to_primitive() * static_cast<ptrdiff_t>(ptr_detail::stride<T>());
            }
        }
        return result;
    }

    /// Uses the same range precondition as add().
    [[unsafe]]
    constexpr auto operator+(usize count) const noexcept -> Self
        requires(! mtp::DST<T>)
    {
        [[unsafe]] { return add(count); }
    }

    /// Uses the same range precondition as sub().
    [[unsafe]]
    constexpr auto operator-(usize count) const noexcept -> Self
        requires(! mtp::DST<T>)
    {
        [[unsafe]] { return sub(count); }
    }

    /// Uses the same range precondition as add().
    [[unsafe]]
    constexpr auto operator++() noexcept -> Self&
        requires(! mtp::DST<T>)
    {
        [[unsafe]] { *this = add(usize(1)); }
        return *this;
    }

    /// Uses the same range precondition as sub().
    [[unsafe]]
    constexpr auto operator--() noexcept -> Self&
        requires(! mtp::DST<T>)
    {
        [[unsafe]] { *this = sub(usize(1)); }
        return *this;
    }

    /// Unequal pointers must address the same array, and their difference must fit ptrdiff_t.
    [[unsafe]]
    constexpr auto distance_to(Self other) const noexcept -> ptrdiff_t
        requires(! mtp::DST<T>)
    {
        if (other.p == this->p) return 0;
        [[unsafe]] {
            return (other.p - this->p) / static_cast<ptrdiff_t>(ptr_detail::stride<T>());
        }
    }

    /// Offsets within the same byte storage or to its one-past-the-end position.
    [[unsafe]]
    constexpr auto byte_add(usize bytes) const noexcept -> Self
        requires(! mtp::DST<T>)
    {
        auto result = *this;
        if (bytes != usize()) {
            using RawByte = mtp::cond<Mutable, byte, mtp::add_const<byte>>;
            [[unsafe]] {
                auto raw = reinterpret_cast<RawByte*>(result.p) + bytes.to_primitive();
                result.p = ptr_detail::address<T>(reinterpret_cast<pointee_type*>(raw));
            }
        }
        return result;
    }

    /// Offsets within the same byte storage or to its one-past-the-end position.
    [[unsafe]]
    constexpr auto byte_sub(usize bytes) const noexcept -> Self
        requires(! mtp::DST<T>)
    {
        auto result = *this;
        if (bytes != usize()) {
            using RawByte = mtp::cond<Mutable, byte, mtp::add_const<byte>>;
            [[unsafe]] {
                auto raw = reinterpret_cast<RawByte*>(result.p) - bytes.to_primitive();
                result.p = ptr_detail::address<T>(reinterpret_cast<pointee_type*>(raw));
            }
        }
        return result;
    }

    /// \name Normal
    /// @{
    static constexpr auto from_raw_parts(pointee_type* p [[clang::lifetimebound]]) noexcept -> Self
        requires(! mtp::DST<T>) && mtp::is_aggregate<Self>
    {
        return { .p = ptr_detail::address<T>(p) };
    }
    /// @}

    static constexpr auto from_bytes(mtp::cond<Mutable, byte, const byte>* storage
                                     [[clang::lifetimebound]]) noexcept -> Self
        requires(! mtp::DST<T>) && ptr_detail::byte_addressed<element_type>
    {
        return { .p = storage };
    }
