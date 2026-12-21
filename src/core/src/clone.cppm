module;
#include <rstd/macro.hpp>

export module rstd.core:clone;
export import :trait;

export namespace rstd::derive
{
template<typename T>
concept DerivedClone = requires { rstd_clone_definition(static_cast<T*>(nullptr)); };
} // namespace rstd::derive

namespace rstd::clone
{

/// Trait for types that can explicitly duplicate themselves.
///
/// Implementors provide:
/// - `clone() const -> Self` : Creates and returns a duplicate of this value.
/// - `clone_from(const Self& source)` : Overwrites self with a clone of source (optional, has
/// default).
export struct Clone {
    static constexpr bool use_trait_view = true;

    template<typename Self, typename Delegate = void>
    struct Api {
        using Trait = Clone;
        constexpr auto clone() const -> Self
            requires(! mtp::member_api<Delegate>)
        {
            return trait_call<0>(this);
        }

        constexpr void clone_from(const Self& source)
            requires(! mtp::readonly_trait_view<Delegate>)
        {
            if constexpr (mtp::checking_trait_api<Delegate>)
                rstd::unreachable();
            else if constexpr (trait_uses_default<1, Api>())
                trait_self(this) = as<Clone>(source).clone();
            else
                trait_call<1>(this, source);
        }
    };

    template<class Self>
    using Members = Api<Self, mtp::member_delegate>;

private:
    RSTD_DETAIL_TRAIT_SLOT(clone_from)

public:
    template<class T>
        requires(! mtp::same_as<decltype(clone_from_slot<T>()), TraitDefault> ||
                 mtp::assign_move<typename mtp::trait_subject<Clone, T>::type>)
    using Funcs = TraitFuncs<&T::clone, clone_from_slot<T>()>;
};

} // namespace rstd::clone

namespace rstd
{
template<typename Self>
    requires(! derive::DerivedClone<Self>) &&
            (mtp::is_arithmetic<Self> || mtp::is_ptr<Self> || mtp::copy<Self>)
struct Impl<clone::Clone, Self> : ImplBase<Self> {
    constexpr auto clone() const -> Self { return this->self(); }
};

template<typename Self>
    requires(! derive::DerivedClone<Self>) && mtp::is_tuple<Self> && (! mtp::copy<Self>)
struct Impl<clone::Clone, Self> : ImplBase<Self> {
    constexpr auto clone() const -> Self {
        auto& self = this->self();
        return rstd::apply(
            [](const auto&... elements) -> Self {
                return { rstd::as<rstd::clone::Clone>(elements).clone()... };
            },
            self);
    }
};

} // namespace rstd
