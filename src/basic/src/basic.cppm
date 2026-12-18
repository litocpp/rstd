export module rstd.basic:basic;
import :std;
export import :mtp;

namespace rstd
{

export template<typename T>
struct default_delete {
    constexpr default_delete() noexcept = default;

    template<typename U>
        requires mtp::convertible_to<U*, T*>
    constexpr default_delete(const default_delete<U>&) noexcept {}

    /// A non-null pointer must be valid for scalar delete and surrendered by its owner.
    [[unsafe]]
    constexpr void operator()(T* pointer) const noexcept {
        static_assert(sizeof(T) > 0, "cannot delete an incomplete type");
        [[unsafe]] { delete pointer; }
    }
};

export template<typename T>
struct default_delete<T[]> {
    constexpr default_delete() noexcept = default;

    template<typename U>
        requires mtp::convertible_to<U (*)[], T (*)[]>
    constexpr default_delete(const default_delete<U[]>&) noexcept {}

    /// A non-null pointer must be valid for array delete and surrendered by its owner.
    template<typename U>
        requires mtp::convertible_to<U (*)[], T (*)[]>
    [[unsafe]]
    constexpr void operator()(U* pointer) const noexcept {
        static_assert(sizeof(T) > 0, "cannot delete an incomplete type");
        [[unsafe]] { delete[] pointer; }
    }
};

/// Obtains the actual address of an object, even if `operator&` is overloaded.
/// \param val Reference to the object.
/// \return Pointer to the object.
export template<typename T>
[[gnu::always_inline]]
constexpr auto addressof(T& val) noexcept -> T* {
    return __builtin_addressof(val);
}

/// Replaces `obj` with `new_val`, returning the old value.
/// \param obj The object whose value is replaced.
/// \param new_val The new value to assign.
/// \return The previous value of `obj`.
export template<typename T, typename U = T>
constexpr inline T exchange(T&  obj,
                            U&& new_val) noexcept(noexcept(T(rstd::move(obj))) &&
                                                  noexcept(obj = rstd::forward<U>(new_val))) {
    T old = rstd::move(obj);
    obj   = rstd::forward<U>(new_val);
    return old;
}

/// Constructs an object of type `T` at the given memory location.
/// \param location Pointer to writable uninitialized storage large and aligned enough for `T`.
/// \param args Arguments forwarded to the constructor.
/// \return Pointer to the constructed object.
export template<typename T, typename... Args>
    requires(! mtp::is_array_dst<T>) &&
            requires { ::new (static_cast<void*>(nullptr)) T(mtp::declval<Args>()...); }
[[unsafe]]
constexpr T* construct_at(T* location,
                          Args&&... args) noexcept(noexcept(::new (static_cast<void*>(nullptr))
                                                                T(mtp::declval<Args>()...))) {
    void* loc = location;
    if constexpr (mtp::is_array<T>) {
        static_assert(sizeof...(Args) == 0,
                      "rstd::construct_at for array "
                      "types must not use any arguments to initialize the "
                      "array");
        [[unsafe]] { return new (loc) T[1](); }
    } else {
        return std::construct_at(location, rstd::forward<Args>(args)...);
    }
}
/// Destroys the object at the given location by calling its destructor.
/// \param location Pointer to a live object whose lifetime the caller may end.
export template<typename T>
[[gnu::always_inline, unsafe]]
constexpr inline void destroy_at(T* location) {
    if constexpr (__cplusplus > 201703L && mtp::is_array<T>) {
        [[unsafe]] {
            for (auto& x : *location) rstd::destroy_at(rstd::addressof(x));
        }
    } else {
        [[unsafe]] { location->~T(); }
    }
}

/// Obtains a pointer to an object created in storage occupied by another object of the same type.
/// \param __p Address of a live `T`; all bytes reachable through the result must already be
/// reachable through `__p`.
/// \return A pointer to the same memory with the correct type provenance.
export template<typename T>
[[nodiscard, unsafe]]
constexpr T* launder(T* __p) noexcept {
    if constexpr (__is_same(const volatile T, const volatile void))
        static_assert(! __is_same(const volatile T, const volatile void),
                      "std::launder argument must not be a void pointer");
    else if constexpr (__is_function(T))
        static_assert(! __is_function(T), "std::launder argument must not be a function pointer");
    else
        return __builtin_launder(__p);
    return nullptr;
}

/// Returns the length of a null-terminated byte string.
/// \param s Non-null pointer to a readable byte string, including its terminating null byte.
/// \return The number of characters before the null terminator.
export [[unsafe]]
constexpr auto strlen(char const* s) noexcept -> size_t {
    if (mtp::is_constant_evaluated()) {
        size_t i = 0;
        [[unsafe]] {
            while (s[i] != '\0') ++i;
        }
        return i;
    } else {
        return __builtin_strlen(s);
    }
}

/// Reinterprets the bits of `from` as a value of type `To`.
/// \tparam To A trivially-copyable destination type.
/// \tparam From A trivially-copyable source type with the same size as `To`.
/// \param from The source value.
/// \return An object of type `To` with the same bit representation.
export template<typename To, typename From>
[[nodiscard]]
constexpr To bit_cast(const From& from) noexcept
    requires(sizeof(To) == sizeof(From)) && mtp::triv_copy<To> && mtp::triv_copy<From>
{
    return __builtin_bit_cast(To, from);
}

/// Informs the compiler that this point in the code is unreachable.
export [[noreturn]]
inline void unreachable() {
    // Uses compiler specific extensions if possible.
    // Even if no extension is used, undefined behavior is still raised by
    // an empty function body and the noreturn attribute.
#if defined(_MSC_VER) && ! defined(__clang__) // MSVC
    __assume(false);
#else // GCC, Clang
    __builtin_unreachable();
#endif
}

namespace mem
{

/// Exchanges two objects. A potentially throwing move constructor requires move assignment.
/// Self-swap has no effect.
export template<typename T>
    requires mtp::same_as<T, mtp::rm_cvf<T>> && mtp::move<T> && mtp::noex_drop<T> &&
             (mtp::noex_move<T> || mtp::assign_move<T>)
constexpr void swap(T& a, T& b) noexcept(mtp::noex_move_v<T>) {
    auto* left  = rstd::addressof(a);
    auto* right = rstd::addressof(b);
    if (left == right) return;
    T value(rstd::move(a));
    if constexpr (mtp::noex_move<T>) {
        // Proxy assignment may write through instead of rebinding.
        [[unsafe]] {
            rstd::destroy_at(left);
            rstd::construct_at(left, rstd::move(b));
            rstd::destroy_at(right);
            rstd::construct_at(right, rstd::move(value));
        }
    } else {
        // Keep both objects alive if a move throws.
        a = rstd::move(b);
        b = rstd::move(value);
    }
}

} // namespace mem

export using mem::swap;

/// Returns the smaller of two values.
export template<typename T>
constexpr auto min(T a, T b) noexcept -> T {
    return a > b ? b : a;
}

template<typename InputIter1, typename InputIter2, typename Compare>
[[nodiscard]]
constexpr auto lexicographical_compare_three_way(InputIter1 first1,
                                                 InputIter1 last1,
                                                 InputIter2 first2,
                                                 InputIter2 last2,
                                                 Compare    comp) {
    if constexpr (mtp::is_ptr<InputIter1> && mtp::is_ptr<InputIter2>) {
        if (! mtp::is_constant_evaluated()) {
            using T1 = mtp::rm_cv<mtp::rm_ptr<InputIter1>>;
            using T2 = mtp::rm_cv<mtp::rm_ptr<InputIter2>>;

            if constexpr (mtp::same_as<T1, T2> && rstd::is_raw_int<T1> && sizeof(T1) == 1) {
                [[unsafe]] {
                    auto len1    = last1 - first1;
                    auto len2    = last2 - first2;
                    auto min_len = rstd::min(len1, len2);

                    if (min_len > 0) {
                        int result = __builtin_memcmp(first1, first2, min_len);
                        if (result != 0) {
                            return result <=> 0;
                        }
                    }
                    return len1 <=> len2;
                }
            }
        }
    }

    while (first1 != last1) {
        if (first2 == last2) {
            return std::strong_ordering::greater;
        }

        [[unsafe]] {
            if (auto cmp = comp(*first1, *first2); cmp != 0) {
                return cmp;
            }

            ++first1;
            ++first2;
        }
    }

    return (first1 != last1) <=> (first2 != last2);
}

/// Performs lexicographic three-way comparison of two ranges using `<=>`.
/// Both iterator pairs must denote valid readable ranges; each end must be reachable from its start.
/// \return The ordering result of the first differing element pair, or a length comparison.
export template<typename InputIter1, typename InputIter2>
[[unsafe]]
constexpr auto lexicographical_compare_three_way(InputIter1 first1,
                                                 InputIter1 last1,
                                                 InputIter2 first2,
                                                 InputIter2 last2) {
    return rstd::lexicographical_compare_three_way(
        first1, last1, first2, last2, std::compare_three_way {});
}

} // namespace rstd
