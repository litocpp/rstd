export module rstd.core:convert.base;
import :marker;
export import :trait;
export import :core;
export import :clone;

namespace rstd::convert
{

/// Trait for constructing a type from another type, analogous to Rust's `From`.
///
/// Implementors provide:
/// - `static from(from_t value) -> Self` : Creates Self from a value of type TF.
/// \tparam TF The source type to convert from.
export template<typename TF>
struct From {
    using from_t = TF;
    template<typename Self, typename Delegate = void>
    struct Api {
        using Trait                        = From;
        static constexpr bool from_nothrow = [] {
            if constexpr (mtp::checking_trait_api<Delegate>)
                return false;
            else
                return noexcept(mtp::trait_owner_t<From, Self>::from(mtp::declval<from_t>()));
        }();
        static auto from(from_t value) noexcept(from_nothrow) -> Self {
            return trait_static_call<0, Api>(rstd::move(value));
        }
    };
    template<typename T>
    using Funcs = TraitFuncs<&T::from>;
};

/// Trait for consuming self and producing a value of another type, analogous to Rust's `Into`.
///
/// Implementors provide:
/// - `into() -> into_t` : Converts self into the target type TF.
/// \tparam TF The target type to convert into.
export template<typename TF>
struct Into {
    using into_t = TF;
    template<typename Self, typename = void>
    struct Api {
        using Trait = Into;
        auto into() -> into_t { return trait_call<0>(this); }
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::into>;
};

/// Trait for cheaply borrowing data as an immutable reference to T.
///
/// Implementors provide:
/// - `as_ref() const noexcept -> ref<T>` : Returns a read-only reference to the inner T.
/// \tparam T The target reference type.
export template<typename T>
struct AsRef {
    template<typename Self, typename = void>
    struct Api {
        using Trait = AsRef;
        auto as_ref() const noexcept -> ref<T> { return trait_call<0>(this); }
    };

    template<typename F>
    using Funcs = TraitFuncs<&F::as_ref>;
};

/// Trait for cheaply borrowing data as a mutable reference to T.
///
/// Implementors provide:
/// - `as_mut() noexcept -> mut_ref<T>` : Returns a mutable reference to the inner T.
/// \tparam T The target reference type.
export template<typename T>
struct AsMut {
    template<typename Self, typename = void>
    struct Api {
        using Trait = AsMut;
        auto as_mut() noexcept -> mut_ref<T> { return trait_call<0>(this); }
    };

    template<typename F>
    using Funcs = TraitFuncs<&F::as_mut>;
};

template<typename F>
inline constexpr bool into_copy_nothrow = ! mtp::is_const<mtp::rm_ref<F>> || requires(F& source) {
    { mtp::declval<void (*)(mtp::rm_cvf<F>) noexcept>()(source) } noexcept;
    requires mtp::noex_drop_v<mtp::rm_cvf<F>>;
};

/// Converts a value of type F into type T using the Into trait.
/// \tparam T The target type.
/// \tparam F The source type (deduced).
/// \param val The value to convert.
/// \return The converted value of type T.
export template<typename T, typename F>
auto into(F&& val) noexcept(
    into_copy_nothrow<F> &&
    noexcept(as<Into<mtp::rm_cvf<T>>>(mtp::declval<mtp::rm_cvf<F>&>()).into())) -> T {
    using Target = mtp::rm_cvf<T>;
    if constexpr (mtp::is_const<mtp::rm_ref<F>>) {
        auto copy = val;
        return as<Into<Target>>(copy).into();
    } else {
        return as<Into<Target>>(val).into();
    }
}

template<typename T>
struct IntoWrapper {
    T self;
    template<typename U>
        requires Impled<T, convert::Into<mtp::rm_cv<U>>>
    operator U() {
        using Source = mtp::rm_ref<T>;
        if constexpr (Impled<mtp::rm_cv<U>, convert::From<Source>>) {
            return Impl<convert::From<Source>, mtp::rm_cv<U>>::from(rstd::move(self));
        } else {
            using Trait = convert::Into<mtp::rm_cv<U>>;
            if constexpr (mtp::is_const<Source>) {
                if constexpr (Impled<T, Copy>) {
                    auto tmp = self;
                    return as<Trait>(tmp).into();
                } else if constexpr (Impled<T, clone::Clone>) {
                    auto tmp = as<clone::Clone>(self).clone();
                    return as<Trait>(tmp).into();
                } else {
                    auto tmp = self;
                    return as<Trait>(tmp).into();
                }
            } else {
                return as<Trait>(self).into();
            }
        }
    }

    IntoWrapper(T&& t): self(rstd::forward<T>(t)) {}
    IntoWrapper(const IntoWrapper&)            = delete;
    IntoWrapper& operator=(const IntoWrapper&) = delete;
    IntoWrapper(IntoWrapper&&)                 = default;
    IntoWrapper& operator=(IntoWrapper&&)      = default;
};

/// Returns an IntoWrapper that defers conversion, enabling implicit conversion via operator U().
/// \tparam T The source type (deduced).
/// \param t The value to wrap for deferred conversion.
/// \return A wrapper owning rvalues or borrowing lvalues.
export template<typename T>
auto into(T&& t) -> IntoWrapper<T> {
    return { rstd::forward<T>(t) };
}

/// Borrows r as an immutable reference to T via the AsRef trait.
/// \tparam T The target reference type.
/// \tparam F The source type (deduced).
/// \param r The value to borrow from.
export template<typename T, typename F>
auto as_ref(F& r [[clang::lifetimebound]]) noexcept {
    return as<AsRef<T>>(r).as_ref();
}

/// Borrows r as a mutable reference to T via the AsMut trait.
/// \tparam T The target reference type.
/// \tparam F The source type (deduced).
/// \param r The value to borrow from.
export template<typename T, typename F>
auto as_mut(F& r [[clang::lifetimebound]]) noexcept {
    return as<AsMut<T>>(r).as_mut();
}
} // namespace rstd::convert

namespace rstd
{

template<typename T, typename Self>
    requires mtp::same_as<T, convert::Into<typename T::into_t>> &&
             Impled<typename T::into_t, typename convert::From<Self>>
struct Impl<T, Self> : ImplBase<Self> {
    using into_t = typename T::into_t;
    auto into() noexcept(noexcept(Impl<convert::From<Self>, into_t>::from(mtp::declval<Self>())))
        -> into_t {
        return Impl<convert::From<Self>, into_t>::from(rstd::move(this->self()));
    }
};

export using convert::as_ref;
export using convert::as_mut;
export using convert::into;

} // namespace rstd
