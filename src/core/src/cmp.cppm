export module rstd.core:cmp;
import :num.types;
export import :trait;

export namespace rstd::cmp
{

/// A directed equality relation. Implementations must agree with the reverse
/// comparison and be transitive wherever the corresponding comparisons exist.
template<typename Rhs>
struct PartialEq {
    template<typename Self, typename = void>
    struct Api {
        using Trait = PartialEq;
        auto eq(const Rhs& other) const noexcept -> bool { return trait_call<0>(this, other); }
        auto ne(const Rhs& other) const noexcept -> bool { return trait_call<1>(this, other); }
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::eq, &T::ne>;
};

/// Marks a reflexive PartialEq<Self>. Equal hash keys must also hash alike.
struct Eq {
    template<typename Self, typename = void>
        requires Impled<Self, PartialEq<Self>>
    struct Api {
        using Trait = Eq;
    };

    template<typename>
    using Funcs = TraitFuncs<>;
};

/// An unordered pair compares false in all four relational operators.
/// A result equivalent to zero must agree with PartialEq.
template<typename Rhs>
struct PartialOrd {
    using SuperTraits = TraitList<PartialEq<Rhs>>;

    template<typename Self, typename = void>
    struct Api {
        using Trait = PartialOrd;
        auto partial_cmp(const Rhs& other) const noexcept -> partial_ordering {
            return trait_call<0>(this, other);
        }
        auto lt(const Rhs& other) const noexcept -> bool { return trait_call<1>(this, other); }
        auto le(const Rhs& other) const noexcept -> bool { return trait_call<2>(this, other); }
        auto gt(const Rhs& other) const noexcept -> bool { return trait_call<3>(this, other); }
        auto ge(const Rhs& other) const noexcept -> bool { return trait_call<4>(this, other); }
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::partial_cmp, &T::lt, &T::le, &T::gt, &T::ge>;
};

/// A total order consistent with Eq and PartialOrd<Self>.
struct Ord {
    using SuperTraits = TraitList<Eq>;

    template<typename Self, typename = void>
        requires Impled<Self, PartialOrd<Self>>
    struct Api {
        using Trait = Ord;
        auto cmp(const Self& other) const noexcept -> strong_ordering {
            return trait_call<0>(this, other);
        }
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::cmp>;
};

} // namespace rstd::cmp

namespace rstd
{
template<typename Rhs, typename Tag>
    requires mtp::trait_default_tag<Tag>
struct Impl<cmp::PartialEq<Rhs>, Tag> : ImplBase<Tag> {
    constexpr auto ne(const Rhs& other) const noexcept -> bool {
        return ! as_impl<cmp::PartialEq<Rhs>>(this->self()).eq(other);
    }
};

template<typename Rhs, typename Tag>
    requires mtp::trait_default_tag<Tag>
struct Impl<cmp::PartialOrd<Rhs>, Tag> : ImplBase<Tag> {
    constexpr auto lt(const Rhs& other) const noexcept -> bool { return order(other) < 0; }
    constexpr auto le(const Rhs& other) const noexcept -> bool { return order(other) <= 0; }
    constexpr auto gt(const Rhs& other) const noexcept -> bool { return order(other) > 0; }
    constexpr auto ge(const Rhs& other) const noexcept -> bool { return order(other) >= 0; }

private:
    constexpr auto order(const Rhs& other) const noexcept -> partial_ordering {
        return as_impl<cmp::PartialOrd<Rhs>>(this->self()).partial_cmp(other);
    }
};
} // namespace rstd

export namespace rstd::cmp
{

/// Explicit adapters for types whose native operators define their comparisons.
template<typename T, typename U = T>
struct PartialEqFromOperator : DefaultInImpl<PartialEq<U>, T> {
    constexpr auto eq(const U& other) const noexcept -> bool
        requires requires(const T& a) {
            { bool(a == other) } noexcept;
        }
    {
        return bool(this->self() == other);
    }
};

template<typename T, typename U = T>
struct PartialOrdFromOperator : DefaultInImpl<PartialOrd<U>, T> {
    constexpr auto partial_cmp(const U& other) const noexcept -> partial_ordering
        requires requires(const T& a) {
            { partial_ordering(a <=> other) } noexcept;
        }
    {
        return this->self() <=> other;
    }
};

template<typename T>
struct OrdFromOperator : ImplBase<T> {
    constexpr auto cmp(const T& other) const noexcept -> strong_ordering
        requires requires(const T& a) {
            { a <=> other } noexcept -> mtp::same_as<strong_ordering>;
        }
    {
        return this->self() <=> other;
    }
};

/// Native expressions are a fallback for generic algorithms, never a blanket Impl.
template<typename T, typename U = T>
concept EqualityComparable =
    Impled<T, PartialEq<mtp::rm_cvf<U>>> || requires(const T& a, const U& b) {
        { a == b } -> mtp::convertible_to<bool>;
    };

/// The expression fallback also accepts a handwritten <=> without ==.
/// Registering PartialOrd still requires the corresponding PartialEq.
template<typename T, typename U = T>
concept PartiallyOrdered =
    Impled<T, PartialOrd<mtp::rm_cvf<U>>> || requires(const T& a, const U& b) {
        { a <=> b } -> mtp::convertible_to<partial_ordering>;
    };

template<typename T, typename U>
    requires Impled<T, PartialEq<U>>
constexpr auto eq(const T& a, const U& b) noexcept -> bool {
    return rstd::as<PartialEq<U>>(a).eq(b);
}

template<typename T, typename U>
    requires(! Impled<T, PartialEq<U>>) && EqualityComparable<T, U>
constexpr auto eq(const T& a, const U& b) noexcept(noexcept(bool(a == b))) -> bool {
    return bool(a == b);
}

template<typename T, typename U>
    requires Impled<T, PartialOrd<U>>
constexpr auto partial_cmp(const T& a, const U& b) noexcept -> partial_ordering {
    return rstd::as<PartialOrd<U>>(a).partial_cmp(b);
}

template<typename T, typename U>
    requires(! Impled<T, PartialOrd<U>>) && PartiallyOrdered<T, U>
constexpr auto partial_cmp(const T& a, const U& b) noexcept(noexcept(partial_ordering(a <=> b)))
    -> partial_ordering {
    return a <=> b;
}

template<typename T, typename U = T>
concept NothrowEqualityComparable = requires(const T& a, const U& b) {
    { cmp::eq(a, b) } noexcept;
};

template<typename T, typename U = T>
concept NothrowPartiallyOrdered = requires(const T& a, const U& b) {
    { cmp::partial_cmp(a, b) } noexcept;
};

template<typename T>
    requires Impled<T, Ord>
constexpr auto compare(const T& a, const T& b) noexcept -> strong_ordering {
    return rstd::as<Ord>(a).cmp(b);
}

/// Select the comparison category for a C++ three-way operator. An explicit
/// PartialOrd without Ord keeps its partial category, even if a native operator exists.
template<typename T, typename U>
    requires Impled<T, PartialOrd<U>>
constexpr auto compare_three_way(const T& a, const U& b) noexcept {
    if constexpr (mtp::same_as<T, U> && Impled<T, Ord>)
        return cmp::compare(a, b);
    else
        return cmp::partial_cmp(a, b);
}

template<typename T, typename U>
    requires(! Impled<T, PartialOrd<U>>) && PartiallyOrdered<T, U>
constexpr auto compare_three_way(const T& a,
                                 const U& b) noexcept(noexcept(partial_ordering(a <=> b))) {
    if constexpr (mtp::any<decltype(a <=> b), strong_ordering, weak_ordering>)
        return a <=> b;
    else
        return partial_ordering(a <=> b);
}

} // namespace rstd::cmp

namespace rstd::cmp
{
template<typename T>
constexpr auto less(const T& a, const T& b) -> bool {
    if constexpr (Impled<T, PartialOrd<T>>)
        return rstd::as<PartialOrd<T>>(a).lt(b);
    else
        return a < b;
}

template<typename T>
constexpr auto less_equal(const T& a, const T& b) -> bool {
    if constexpr (Impled<T, PartialOrd<T>>)
        return rstd::as<PartialOrd<T>>(a).le(b);
    else if constexpr (requires { a <= b; })
        return a <= b;
    else
        return ! (b < a);
}

export template<typename T>
constexpr auto max(T v1, T v2) noexcept -> T {
    if constexpr (Impled<T, PartialOrd<T>>)
        return rstd::as<PartialOrd<T>>(v1).gt(v2) ? v1 : v2;
    else
        return v1 > v2 ? v1 : v2;
}

export template<typename T>
constexpr auto min(T v1, T v2) noexcept -> T {
    return cmp::less(v1, v2) ? v1 : v2;
}

} // namespace rstd::cmp

namespace rstd
{
template<typename T>
concept ScalarEq = num::Integer<T> || num::PrimitiveInteger<T> ||
                   mtp::any<T, bool, char, wchar_t, char8_t, char16_t, char32_t, byte>;

template<typename T>
concept ScalarPartialEq = ScalarEq<T> || num::Float<T> || num::PrimitiveFloat<T>;

template<ScalarPartialEq T>
struct Impl<cmp::PartialEq<T>, T> : cmp::PartialEqFromOperator<T> {};

template<ScalarEq T>
struct Impl<cmp::Eq, T> {};

template<ScalarPartialEq T>
struct Impl<cmp::PartialOrd<T>, T> : cmp::PartialOrdFromOperator<T> {};

template<ScalarEq T>
struct Impl<cmp::Ord, T> : cmp::OrdFromOperator<T> {};
} // namespace rstd
