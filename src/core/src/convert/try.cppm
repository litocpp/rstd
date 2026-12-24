export module rstd.core:convert.try_;
import :error.trait;
import :fmt;
export import :convert.base;
export import :result;

namespace rstd::convert
{

export template<typename T>
concept DerivedEnumTryFrom =
    __is_enum(T) && requires { rstd_enum_try_from_definition(static_cast<T*>(nullptr)); };

/// Error type for conversions that cannot fail.
export class Infallible final {
public:
    Infallible()                  = delete;
    Infallible(const Infallible&) = default;
    Infallible(Infallible&&)      = default;
};

/// Trait for checked conversions from another type.
/// \tparam TF The source type to convert from.
export template<typename TF>
struct TryFrom {
    using from_t = TF;
    template<typename Self, typename Delegate = void>
    struct Api {
        using Trait                        = TryFrom;
        using Error                        = typename Impl<TryFrom, Self>::Error;
        static constexpr bool from_nothrow = [] {
            if constexpr (mtp::checking_trait_api<Delegate>)
                return false;
            else
                return noexcept(
                    mtp::trait_owner_t<TryFrom, Self>::try_from(mtp::declval<from_t>()));
        }();
        static auto try_from(from_t value) noexcept(from_nothrow) -> Result<Self, Error> {
            return trait_static_call<0, Api>(rstd::move(value));
        }
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::try_from>;
};

/// Trait for consuming self in a checked conversion to another type.
/// \tparam TF The target type to convert into.
export template<typename TF>
struct TryInto {
    using into_t = TF;
    template<typename Self, typename = void>
    struct Api {
        using Trait = TryInto;
        using Error = typename Impl<TryInto, Self>::Error;
        auto try_into() -> Result<into_t, Error> { return trait_call<0>(this); }
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::try_into>;
};

/// Attempts to construct T from value through TryFrom.
export template<typename T, typename F>
auto try_from(F&& value) noexcept(noexcept(
    TryFrom<mtp::rm_cvf<F>>::template Api<mtp::rm_cvf<T>>::try_from(rstd::forward<F>(value)))) {
    using Target = mtp::rm_cvf<T>;
    using Source = mtp::rm_cvf<F>;
    using Trait  = TryFrom<Source>;
    return Trait::template Api<Target>::try_from(rstd::forward<F>(value));
}

/// Attempts to convert value to T through TryInto.
export template<typename T, typename F>
auto try_into(F&& value) noexcept(
    into_copy_nothrow<F> &&
    noexcept(as<TryInto<mtp::rm_cvf<T>>>(mtp::declval<mtp::rm_cvf<F>&>()).try_into())) {
    using Target = mtp::rm_cvf<T>;
    if constexpr (mtp::is_const<mtp::rm_ref<F>>) {
        auto copy = value;
        return as<TryInto<Target>>(copy).try_into();
    } else {
        return as<TryInto<Target>>(value).try_into();
    }
}

template<typename T>
struct TryIntoWrapper {
    T self;

    template<typename U, typename E>
        requires Impled<T, convert::TryInto<U>> &&
                 mtp::same_as<E, typename convert::TryInto<U>::template Api<mtp::rm_cvf<T>>::Error>
    operator Result<U, E>() {
        using Source = mtp::rm_ref<T>;
        if constexpr (Impled<U, convert::TryFrom<Source>>) {
            return Impl<convert::TryFrom<Source>, U>::try_from(rstd::move(self));
        } else {
            using Trait = convert::TryInto<U>;
            if constexpr (mtp::is_const<Source>) {
                if constexpr (Impled<T, Copy>) {
                    auto tmp = self;
                    return as<Trait>(tmp).try_into();
                } else if constexpr (Impled<T, clone::Clone>) {
                    auto tmp = as<clone::Clone>(self).clone();
                    return as<Trait>(tmp).try_into();
                } else {
                    auto tmp = self;
                    return as<Trait>(tmp).try_into();
                }
            } else {
                return as<Trait>(self).try_into();
            }
        }
    }

    TryIntoWrapper(T&& value): self(rstd::forward<T>(value)) {}
    TryIntoWrapper(const TryIntoWrapper&)            = delete;
    TryIntoWrapper& operator=(const TryIntoWrapper&) = delete;
    TryIntoWrapper(TryIntoWrapper&&)                 = default;
    TryIntoWrapper& operator=(TryIntoWrapper&&)      = default;
};

/// Defers conversion to the target Result, owning rvalues or borrowing lvalues.
export template<typename... Targets, typename T>
    requires(sizeof...(Targets) == 0)
auto try_into(T&& value) -> TryIntoWrapper<T> {
    return { rstd::forward<T>(value) };
}
} // namespace rstd::convert

namespace rstd
{

template<>
struct Impl<fmt::Display, convert::Infallible> : ImplBase<convert::Infallible> {
    auto fmt(fmt::Formatter&) const -> bool { rstd::unreachable(); }
};

template<>
struct Impl<fmt::Debug, convert::Infallible> : ImplBase<convert::Infallible> {
    auto fmt(fmt::Formatter&) const -> bool { rstd::unreachable(); }
};

template<>
struct Impl<error::Error, convert::Infallible> : ImplBase<convert::Infallible> {
    auto source() const noexcept -> Option<error::ErrorRef> { rstd::unreachable(); }
};

template<typename T, typename Self>
    requires mtp::same_as<T, convert::TryInto<typename T::into_t>> &&
             Impled<typename T::into_t, typename convert::TryFrom<Self>>
struct Impl<T, Self> : ImplBase<Self> {
    using into_t = typename T::into_t;
    using Error  = typename Impl<convert::TryFrom<Self>, into_t>::Error;

    auto try_into() noexcept(noexcept(convert::try_from<into_t>(mtp::declval<Self>())))
        -> Result<into_t, Error> {
        return convert::try_from<into_t>(rstd::move(this->self()));
    }
};

template<typename T, typename Self>
    requires mtp::same_as<T, convert::TryFrom<typename T::from_t>> &&
             (mtp::same_as<typename T::from_t, Self> ||
              (! convert::DerivedEnumTryFrom<Self> &&
               Impled<typename T::from_t, convert::Into<Self>>))
struct Impl<T, Self> {
    using from_t = typename T::from_t;
    using Error  = convert::Infallible;

    static constexpr bool from_nothrow = [] {
        if constexpr (mtp::same_as<from_t, Self>)
            return mtp::noex_move_v<Self>;
        else
            return noexcept(Ok(convert::into<Self>(mtp::declval<from_t>())));
    }();
    static auto try_from(from_t value) noexcept(from_nothrow) -> Result<Self, Error> {
        if constexpr (mtp::same_as<from_t, Self>) {
            return Ok(rstd::move(value));
        } else {
            return Ok(convert::into<Self>(rstd::move(value)));
        }
    }
};

export using convert::try_from;
export using convert::try_into;

} // namespace rstd
