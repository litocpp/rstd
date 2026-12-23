private:
    constexpr auto byte_view() const noexcept -> slice<byte> {
        [[unsafe]] { return slice<byte>::from_raw_parts(p, length); }
    }

public:
    using element_type = byte;
    using storage_type = byte;
    using value_type   = const byte;

    constexpr auto metadata() const noexcept -> usize { return length; }
    constexpr auto as_raw_ptr() const noexcept -> const byte* { return p; }
    constexpr auto as_byte_ptr() const noexcept -> const byte* { return p; }
    constexpr auto as_ptr() const noexcept -> ptr<byte[]> { return byte_view().as_ptr(); }

    constexpr auto first() const noexcept -> Option<ref<byte>> { return byte_view().first(); }
    constexpr auto last() const noexcept -> Option<ref<byte>> { return byte_view().last(); }
    constexpr auto get(usize index) const noexcept -> Option<ref<byte>> {
        return byte_view().get(index);
    }
    constexpr auto get(usize start, usize count) const noexcept -> Option<slice<byte>> {
        return byte_view().get(start, count);
    }
    template<slice_::RangeIndex Index = iter::Range<usize>>
    constexpr auto get(Index indices) const noexcept -> Option<slice<byte>> {
        return byte_view().get(indices);
    }

    [[unsafe]]
    constexpr auto get_unchecked(usize index) const noexcept -> ref<byte> {
        [[unsafe]] { return byte_view().get_unchecked(index); }
    }
    [[unsafe]]
    constexpr auto get_unchecked(usize start, usize count) const noexcept -> slice<byte> {
        [[unsafe]] { return byte_view().get_unchecked(start, count); }
    }
    template<slice_::RangeIndex Index = iter::Range<usize>>
    [[unsafe]]
    constexpr auto get_unchecked(Index indices) const noexcept -> slice<byte> {
        [[unsafe]] { return byte_view().get_unchecked(indices); }
    }
