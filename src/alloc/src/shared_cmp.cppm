export module rstd.alloc:shared_cmp;
import rstd.core;

namespace rstd
{
template<typename T>
using SharedValue = mtp::cond<mtp::DST<T>, ref<T>, T>;

template<typename T>
concept SharedValueComparable =
    (! mtp::DST<T> || mtp::DSTArray<T> || Impled<ref<T>, cmp::PartialEq<ref<T>>>) &&
    cmp::NothrowEqualityComparable<SharedValue<T>>;

template<typename Owner, typename T>
struct SharedOwnerPartialEq : DefaultInImpl<cmp::PartialEq<Owner>, Owner> {
    auto eq(const Owner& other) const noexcept -> bool {
        const auto& left = this->self();
        if (! left || ! other) return ! left && ! other;
        if constexpr (Impled<SharedValue<T>, cmp::Eq>) {
            if (Owner::ptr_eq(left, other)) return true;
        }
        if constexpr (mtp::DST<T>) {
            return cmp::eq(left.deref(), other.deref());
        } else {
            return cmp::eq(left.deref().get(), other.deref().get());
        }
    }
};
} // namespace rstd
