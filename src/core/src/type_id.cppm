export module rstd.core:type_id;
import :num.types;
import :cmp;
import :hash;

export namespace rstd::any
{

class TypeId {
    template<typename T>
    struct Token {
        static inline constexpr char value {};
    };

    friend struct rstd::Impl<rstd::hash::Hash, TypeId>;
    const void* value_;

    explicit constexpr TypeId(const void* value) noexcept: value_(value) {}

public:
    template<typename T>
    static constexpr auto of() noexcept -> TypeId {
        using U = mtp::rm_cvf<T>;
        return TypeId { &Token<U>::value };
    }

    friend constexpr auto operator==(TypeId, TypeId) noexcept -> bool = default;
};

} // namespace rstd::any

namespace rstd
{
template<>
struct Impl<cmp::PartialEq<any::TypeId>, any::TypeId> : cmp::PartialEqFromOperator<any::TypeId> {};

template<>
struct Impl<cmp::Eq, any::TypeId> {};

template<>
struct Impl<hash::Hash, any::TypeId> : ImplBase<any::TypeId> {
    template<typename H>
        requires Impled<H, hash::Hasher>
    void hash(H& state) const noexcept {
        hash::hash_into(this->self().value_, state);
    }
};
} // namespace rstd
