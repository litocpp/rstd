module;
#include <rstd/macro.hpp>

export module rstd.core:error.trait;
export import :trait;
export import :ptr.dyn;

export namespace rstd
{

namespace option
{
template<typename T>
class Option;
}

using option::Option;

namespace fmt
{
struct Debug;
struct Display;
} // namespace fmt

namespace error
{

struct Error;
using ErrorRef = ref<dyn<Error>>;

struct Error {
    static constexpr bool use_trait_view = true;
    using SuperTraits                    = TraitList<fmt::Debug, fmt::Display>;

    template<typename Self, typename Delegate = void>
    struct Api {
        using Trait = Error;

        auto source() const noexcept [[clang::lifetimebound]] -> Option<ErrorRef>;
    };

private:
    RSTD_DETAIL_TRAIT_SLOT(source)

public:
    template<typename T>
        requires(requires { &T::source; } ||
                 mtp::same_as<T, Impl<Error, typename mtp::trait_subject<Error, T>::type>>)
    using Funcs = TraitFuncs<source_slot<T>()>;
};

} // namespace error
} // namespace rstd
