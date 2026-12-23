    [[gnu::always_inline]]
    constexpr auto as_raw_ptr() const noexcept -> pointee_type* {
        return ptr_detail::element<T>(this->p);
    }

    [[gnu::always_inline]]
    constexpr auto as_byte_ptr() const noexcept -> mtp::cond<Mutable, byte, const byte>* {
        [[unsafe]] { return reinterpret_cast<mtp::cond<Mutable, byte, const byte>*>(this->p); }
    }

    template<typename U>
        requires Mutable
    constexpr auto cast() const noexcept -> mut_ptr<U> {
        using Storage = ptr_detail::storage_type_t<U>;
        [[unsafe]] { return mut_ptr<U>::from_raw_parts(reinterpret_cast<Storage*>(as_raw_ptr())); }
    }

    template<typename U>
        requires Mutable
    constexpr auto cast_array(usize len = usize()) const noexcept -> mut_ptr<U[]> {
        using Storage = ptr_detail::storage_type_t<U>;
        [[unsafe]] {
            return mut_ptr<U[]>::from_raw_parts(reinterpret_cast<Storage*>(as_raw_ptr()), len);
        }
    }
