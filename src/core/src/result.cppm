module;
#include <rstd/macro.hpp>
#include <rstd/enum.hpp>
export module rstd.core:result;
import :num.types;
import :forward;
import :enum_;
export import :clone;
export import :fmt;
export import :ops.function;
export import :option;

namespace rstd::result
{

struct UnknownOk {
    constexpr bool operator==(const UnknownOk&) const noexcept { return true; }
};
struct UnknownErr {
    constexpr bool operator==(const UnknownErr&) const noexcept { return true; }
};

} // namespace rstd::result

using namespace rstd::prelude;
using rstd::Impled;
using rstd::ref;
using rstd::str;
using rstd::result::Err;
using rstd::result::Ok;
using rstd::result::Result;
namespace clone  = rstd::clone;
namespace mtp    = rstd::mtp;
namespace result = rstd::result;

template<typename T>
struct result_traits {};

template<typename T, typename E>
struct result_traits<Result<T, E>> {
    using value_type = T;
    using error_type = E;

    using ret_value_t = T;
    using ret_error_t = E;

    using union_value_t = mtp::cond<mtp::is_ref<T>, mtp::add_ptr<mtp::rm_ref<T>>, mtp::rm_cv<T>>;
    using union_error_t = mtp::cond<mtp::is_ref<E>, mtp::add_ptr<mtp::rm_ref<E>>, E>;
};

template<typename T, typename E>
struct result_traits<Result<T, E>&&> : result_traits<Result<T, E>> {
    using ret_value_t = T&&;
    using ret_error_t = E&&;
};

template<typename T, typename E>
struct result_traits<Result<T, E>&> : result_traits<Result<T, E>> {
    using ret_value_t = T&;
    using ret_error_t = E&;
};

template<typename T, typename E>
struct result_traits<const Result<T, E>&> : result_traits<Result<T, E>> {
    using ret_value_t = mtp::add_const<T>&;
    using ret_error_t = mtp::add_const<E>&;
};

template<typename T, typename E>
struct result_traits<const Result<T, E>&&> : result_traits<Result<T, E>> {
    using ret_value_t = mtp::add_const<T>&&;
    using ret_error_t = mtp::add_const<E>&&;
};

namespace rstd
{
export using result::Result;
export using result::Ok;
export using result::Err;

} // namespace rstd

[[gnu::cold]] [[noreturn]]
auto unwrap_failed(ref<str> msg, rstd::source_location loc) noexcept(! rstd::panic_::can_unwind)
    -> void {
    rstd::panic_message(msg, loc);
}

template<typename T, typename E>
inline constexpr bool matching_result = false;

template<typename T, typename E>
inline constexpr bool matching_result<Result<T, E>, E> = true;

struct ok_tag {};
struct err_tag {};

namespace rstd::result
{

inline constexpr auto ok_index  = choice_detail::in_place_index<0>;
inline constexpr auto err_index = choice_detail::in_place_index<1>;

/// A type that represents either success (`Ok`) or failure (`Err`).
/// \tparam T The type of the success value.
/// \tparam E The type of the error value.
export template<typename T, typename E>
class [[clang::annotate("safety::borrow_carrier", 0, 1)]] Result {
    template<typename, typename>
    friend struct rstd::Impl;
    template<typename, typename>
    friend class Result;

    using Self          = Result;
    using traits        = result_traits<Result<T, E>>;
    using union_value_t = typename traits::union_value_t;
    using union_error_t = typename traits::union_error_t;

    using storage_type = choice_detail::storage<union_value_t, union_error_t>;
    static constexpr bool trivial_move_assignment = mtp::triv_move<storage_type> &&
                                                    mtp::triv_assign_move<storage_type> &&
                                                    mtp::triv_drop<storage_type>;
    storage_type          storage_;

    template<rstd::int32_t I, typename U>
        requires mtp::same_as<mtp::rm_cvf<U>, Result<T, E>>
    static constexpr decltype(auto) _get(U&& self) noexcept {
        using traits = result_traits<decltype(self)>;
        if constexpr (I == 0) {
            if constexpr (mtp::is_ref<T>) {
                return static_cast<traits::ret_value_t>(*(*self._value_ptr()));
            } else {
                return static_cast<traits::ret_value_t>(*self._value_ptr());
            }
        } else {
            if constexpr (mtp::is_ref<E>) {
                return static_cast<traits::ret_error_t>(*(*self._error_ptr()));
            } else {
                return static_cast<traits::ret_error_t>(*self._error_ptr());
            }
        }
    }

    template<rstd::int32_t I>
    constexpr decltype(auto) _get() & noexcept {
        return _get<I>(*this);
    }

    template<rstd::int32_t I>
    constexpr decltype(auto) _get() && noexcept {
        return _get<I>(rstd::move(*this));
    }

    template<rstd::int32_t I>
    constexpr decltype(auto) _get() const& noexcept {
        return _get<I>(*this);
    }
    template<rstd::int32_t I>
    constexpr decltype(auto) _get() const&& noexcept {
        return _get<I>(rstd::move(*this));
    }

    template<rstd::int32_t I>
    constexpr decltype(auto) _get_move() noexcept {
        return _get<I>(rstd::move(*this));
    }

    template<typename V>
    [[nodiscard]]
    static constexpr auto make_ok(V&& val) noexcept(mtp::noex_init_v<T, V>) -> storage_type {
        if constexpr (mtp::is_ref<T>) {
            return storage_type(ok_index, rstd::addressof(val));
        } else {
            return storage_type(ok_index, rstd::forward<V>(val));
        }
    }

    template<typename V>
    [[nodiscard]]
    static constexpr auto make_err(V&& err) noexcept(mtp::noex_init_v<E, V>) -> storage_type {
        if constexpr (mtp::is_ref<E>) {
            return storage_type(err_index, rstd::addressof(err));
        } else {
            return storage_type(err_index, rstd::forward<V>(err));
        }
    }

    static constexpr auto move_storage(Result&& other) noexcept(mtp::noex_move_v<union_value_t> &&
                                                                mtp::noex_move_v<union_error_t>)
        -> storage_type {
        if (other.is_ok()) {
            return make_ok(Result::template _get<0>(rstd::move(other)));
        }
        return make_err(Result::template _get<1>(rstd::move(other)));
    }

    [[nodiscard]]
    constexpr auto _value_ptr() noexcept -> union_value_t* {
        return rstd::addressof(choice_detail::get_checked(storage_, ok_index));
    }

    [[nodiscard]]
    constexpr auto _value_ptr() const noexcept -> union_value_t const* {
        return rstd::addressof(choice_detail::get_checked(storage_, ok_index));
    }

    [[nodiscard]]
    constexpr auto _error_ptr() noexcept -> union_error_t* {
        return rstd::addressof(choice_detail::get_checked(storage_, err_index));
    }

    [[nodiscard]]
    constexpr auto _error_ptr() const noexcept -> union_error_t const* {
        return rstd::addressof(choice_detail::get_checked(storage_, err_index));
    }

    template<typename V>
    constexpr void _replace_ok(V&& val) {
        if constexpr (mtp::is_ref<T>) {
            storage_.replace(ok_index, rstd::addressof(val));
        } else {
            storage_.replace(ok_index, rstd::forward<V>(val));
        }
    }

    template<typename V>
    constexpr void _replace_err(V&& err) {
        if constexpr (mtp::is_ref<E>) {
            storage_.replace(err_index, rstd::addressof(err));
        } else {
            storage_.replace(err_index, rstd::forward<V>(err));
        }
    }

    [[nodiscard]]
    constexpr auto _is_ok() const noexcept -> bool {
        return storage_.is(ok_index);
    }

public:
    using value_type = T;
    using error_type = E;

    template<typename U>
    using rebind = Result<U, error_type>;

    [[gnu::always_inline]]
    inline constexpr auto is_ok() const noexcept -> bool {
        return _is_ok();
    }
    [[gnu::always_inline]]
    inline constexpr auto is_err() const noexcept -> bool {
        return ! is_ok();
    }

    constexpr Result() noexcept(mtp::noex_init_v<T>)
        requires mtp::init<T>
        : storage_(ok_index) {}

    // Ok ctor
    constexpr Result(T&& val, ok_tag) noexcept(mtp::noex_init_v<T, T>)
        : storage_(make_ok(rstd::forward<T>(val))) {}

    // Err ctor
    constexpr Result(E&& err, err_tag) noexcept(mtp::noex_init_v<E, E>)
        : storage_(make_err(rstd::forward<E>(err))) {}

    // from Ok
    template<typename U>
    constexpr Result(U&& o) noexcept(mtp::noex_init_v<T, typename result_traits<U>::value_type>)
        requires mtp::init<UnknownErr, typename result_traits<U>::error_type> &&
                 mtp::init<T, typename result_traits<U>::value_type>
        : storage_(make_ok(mtp::rm_cvf<U>::template _get<0>(rstd::forward<U>(o)))) {}

    // from Err
    template<typename U>
    constexpr Result(U&& o) noexcept(mtp::noex_init_v<E, typename result_traits<U>::error_type>)
        requires mtp::init<UnknownOk, typename result_traits<U>::value_type> &&
                 mtp::init<E, typename result_traits<U>::error_type>
        : storage_(make_err(mtp::rm_cvf<U>::template _get<1>(rstd::forward<U>(o)))) {}

    constexpr inline Result(const Result&) = default;

    constexpr Result(Result&&)
        requires mtp::triv_move<storage_type>
    = default;

    constexpr Result(Result&& other) noexcept(mtp::noex_move_v<union_value_t> &&
                                              mtp::noex_move_v<union_error_t>)
        requires(! mtp::triv_move<storage_type>) && mtp::move<union_value_t> &&
                mtp::move<union_error_t>
        : storage_(move_storage(rstd::move(other))) {}

    constexpr ~Result()              = default;
    Result& operator=(const Result&) = delete;

    constexpr Result& operator=(Result&&)
        requires trivial_move_assignment
    = default;

    constexpr Result& operator=(Result&& other) noexcept(mtp::noex_move_v<union_value_t> &&
                                                         mtp::noex_move_v<union_error_t>)
        requires(! trivial_move_assignment) && mtp::move<union_value_t> &&
                mtp::move<union_error_t> && mtp::assign_move<union_value_t> &&
                mtp::assign_move<union_error_t>
    {
        if (this == rstd::addressof(other)) return *this;
        if (other.is_ok())
            _replace_ok(other.template _get_move<0>());
        else
            _replace_err(other.template _get_move<1>());
        return *this;
    }

    constexpr auto copied() -> Result<mtp::rm_cvf<T>, E>
        requires mtp::is_ref_lv<T> && mtp::init<mtp::rm_cvf<T>, T>
    {
        if (is_ok()) return Ok(mtp::rm_cvf<T>(_get<0>()));
        return Err(_get_move<1>());
    }

    auto cloned() -> Result<mtp::rm_cvf<T>, E>
        requires mtp::is_ref_lv<T> && Impled<mtp::rm_cvf<T>, clone::Clone>
    {
        if (is_ok()) return Ok(as<clone::Clone>(_get<0>()).clone());
        return Err(_get_move<1>());
    }

    constexpr auto flatten() -> T
        requires matching_result<T, E>
    {
        if (is_ok()) return _get_move<0>();
        return Err(_get_move<1>());
    }

    /// Returns `true` if the result is `Ok` and the predicate returns `true` for the contained value.
    /// \param f A predicate applied to the `Ok` value.
    /// \return `true` if `Ok` and `f` returns `true`, otherwise `false`.
    template<typename F>
    // requires ImpledT<FnOnce<F, bool(T)>>
    auto is_ok_and(F&& f) -> bool {
        if (is_ok()) {
            return rstd::move(f)(_get_move<0>());
        } else
            return false;
    }

    /// Returns `true` if the result is `Err` and the predicate returns `true` for the error value.
    /// \param f A predicate applied to the `Err` value.
    /// \return `true` if `Err` and `f` returns `true`, otherwise `false`.
    template<typename F>
    // requires ImpledT<FnOnce<F, bool(E)>>
    auto is_err_and(F&& f) -> bool {
        if (is_err()) {
            return rstd::move(f)(_get_move<1>());
        } else
            return false;
    }

    /// Converts from `Result<T, E>` to `Option<T>`, discarding the error if any.
    /// \return `Some(value)` if `Ok`, otherwise `None`.
    auto ok() noexcept(noexcept(rstd::Some<T>(_get_move<0>()))) -> Option<T> {
        if (is_ok()) {
            return rstd::Some<T>(_get_move<0>());
        } else
            return rstd::None<T>();
    }

    /// Converts from `Result<T, E>` to `Option<E>`, discarding the success value if any.
    /// \return `Some(error)` if `Err`, otherwise `None`.
    auto err() noexcept(noexcept(rstd::Some<E>(_get_move<1>()))) -> Option<E> {
        if (is_err()) {
            return rstd::Some<E>(_get_move<1>());
        } else
            return rstd::None<E>();
    }

    /// Maps a `Result<T, E>` to `Result<U, E>` by applying a function to the `Ok` value.
    /// \param op A function that transforms the `Ok` value.
    /// \return `Ok(op(value))` if `Ok`, otherwise the original `Err`.
    template<typename F, typename U = mtp::invoke_result_t<F, T>>
    // requires ImpledT<FnOnce<F, U(T)>>
    auto map(F&& op) -> Result<U, E> {
        if (is_ok()) {
            return Ok(rstd::move(op)(_get_move<0>()));
        } else {
            return Err(_get_move<1>());
        }
    }

    /// Returns the provided default if `Err`, or applies a function to the `Ok` value.
    /// \param def The default value to return if `Err`.
    /// \param op A function that transforms the `Ok` value.
    /// \return `op(value)` if `Ok`, otherwise `def`.
    template<typename U, typename F>
    // requires ImpledT<FnOnce<F, U(T)>>
    auto map_or(U&& def, F&& op) -> U {
        if (is_ok()) {
            return rstd::move(op)(_get_move<0>());
        } else {
            return rstd::forward<U>(def);
        }
    }

    /// Maps a `Result<T, E>` to `U` by applying `f` to the `Ok` value or `def` to the `Err` value.
    /// \param def A closure applied to the `Err` value.
    /// \param f A closure applied to the `Ok` value.
    /// \return The result of `f` or `def`.
    template<typename U, typename D, typename F>
    // requires ImpledT<FnOnce<D, U(E)>, FnOnce<F, U(T)>>
    auto map_or_else(D&& def, F&& f) -> U {
        if (is_ok()) {
            return rstd::move(f)(_get_move<0>());
        } else {
            return rstd::move(def)(_get_move<1>());
        }
    }
    /// Maps a `Result<T, E>` to `Result<T, F>` by applying a function to the `Err` value.
    /// \param op A function that transforms the `Err` value.
    /// \return The original `Ok` value, or `Err(op(error))`.
    template<typename O, typename F = mtp::invoke_result_t<O, E>>
    // requires ImpledT<FnOnce<O, F(E)>>
    auto map_err(O&& op) -> Result<T, F> {
        if (is_ok()) {
            return Ok(_get_move<0>());
        } else {
            return Err(rstd::move(op)(_get_move<1>()));
        }
    }

    /// Calls the provided closure with a reference to the `Ok` value, then returns the result unchanged.
    /// \param f A closure to call with the `Ok` value.
    /// \return The original `Result`.
    template<typename F>
    // requires ImpledT<FnOnce<F, void(T&)>>
    auto inspect(F&& f) -> Result<T, E> {
        if (is_ok()) {
            rstd::move(f)(_get<0>());
        }
        return rstd::move(*this);
    }

    /// Calls the provided closure with a reference to the `Err` value, then returns the result unchanged.
    /// \param f A closure to call with the `Err` value.
    /// \return The original `Result`.
    template<typename F>
    // requires ImpledT<FnOnce<F, void(E&)>>
    auto inspect_err(F&& f) -> Result<T, E> {
        if (is_err()) {
            rstd::move(f)(_get<1>());
        }
        return rstd::move(*this);
    }

    /// Returns the contained `Ok` value. Panics with the given message if `Err`.
    /// \param msg The panic message to display on failure.
    /// \param loc The automatically captured caller location.
    /// \return The contained `Ok` value.
    [[clang::annotate("safety::borrow_transfer", -1, "Ok.value", "")]]
    auto
    expect(ref<str> msg, rstd::source_location loc = rstd::source_location::current()) noexcept(
        ! rstd::panic_::can_unwind && rstd::noex_return_v<T>) -> T {
        if (is_err()) [[unlikely]] {
            unwrap_failed(msg, loc);
        }
        return _get_move<0>();
    }

    /// Returns the contained `Ok` value. Panics if the result is `Err`.
    /// \param loc The automatically captured caller location.
    /// \return The contained `Ok` value.
    [[clang::annotate("safety::borrow_transfer", -1, "Ok.value", "")]]
    constexpr auto unwrap(rstd::source_location loc = rstd::source_location::current()) noexcept(
        ! rstd::panic_::can_unwind && rstd::noex_return_v<T>) -> T {
        if (is_err()) [[unlikely]] {
            using namespace rstd::literals;
            unwrap_failed("called `Result::unwrap()` on an `Err` value"_str, loc);
        }
        return _get_move<0>();
    }

    /// Returns the contained `Ok` value or a default-constructed `T`.
    /// \return The contained value if `Ok`, otherwise `T{}`.
    auto unwrap_or_default() -> T
        requires mtp::init<T>
    {
        if (is_ok()) {
            return _get_move<0>();
        } else {
            return {};
        }
    }

    /// Returns the contained `Err` value. Panics with the given message if `Ok`.
    /// \param msg The panic message to display on failure.
    /// \param loc The automatically captured caller location.
    /// \return The contained `Err` value.
    [[clang::annotate("safety::borrow_transfer", -1, "Err.error", "")]]
    auto
    expect_err(ref<str> msg, rstd::source_location loc = rstd::source_location::current()) noexcept(
        ! rstd::panic_::can_unwind && rstd::noex_return_v<E>) -> E {
        if (is_ok()) [[unlikely]] {
            unwrap_failed(msg, loc);
        }
        return _get_move<1>();
    }

    /// Returns the contained `Err` value. Panics if the result is `Ok`.
    /// \param loc The automatically captured caller location.
    /// \return The contained `Err` value.
    [[clang::annotate("safety::borrow_transfer", -1, "Err.error", "")]]
    constexpr auto
    unwrap_err(rstd::source_location loc = rstd::source_location::current()) noexcept(
        ! rstd::panic_::can_unwind && rstd::noex_return_v<E>) -> E {
        if (is_ok()) [[unlikely]] {
            using namespace rstd::literals;
            unwrap_failed("called `Result::unwrap_err()` on an `Ok` value"_str, loc);
        }
        return _get_move<1>();
    }

    /// Calls `op` with the `Ok` value and returns the result. Returns the `Err` value unchanged if `Err`.
    /// \param op A function that takes the `Ok` value and returns a `Result`.
    /// \return The result of `op(value)` if `Ok`, otherwise the original `Err`.
    template<typename U = void,
             typename F,
             typename U2 = typename mtp::invoke_result_t<F, T>::value_type>
    // requires ImpledT<FnOnce<F, Result<mtp::cond<mtp::is_void<U>, U2, U>, E>(T)>>
    auto and_then(F&& op) -> Result<mtp::cond<mtp::is_void<U>, U2, U>, E> {
        if (is_ok()) {
            return rstd::move(op)(_get_move<0>());
        } else {
            return Err(_get_move<1>());
        }
    }

    /// Returns the `Ok` value if `Ok`, otherwise returns `res`.
    /// \param res The alternative result to return if `Err`.
    /// \return The original `Ok` or the provided alternative.
    template<typename F>
    auto or_(Result<T, F>&& res) -> Result<T, F> {
        if (is_ok()) {
            return Ok(_get_move<0>());
        } else {
            return rstd::move(res);
        }
    }

    /// Calls `op` with the `Err` value if `Err`, otherwise returns the `Ok` value.
    /// \param op A function that takes the `Err` value and returns a `Result`.
    /// \return The original `Ok`, or the result of `op(error)`.
    template<typename F, typename O>
    // requires ImpledT<FnOnce<O, Result<T, F>(E)>>
    auto or_else(O&& op) -> Result<T, F> {
        if (is_ok()) {
            return Ok(_get_move<0>());
        } else {
            return rstd::move(op)(_get_move<1>());
        }
    }

    /// Returns the contained `Ok` value or the provided default.
    /// \param def The default value to return if `Err`.
    /// \return The contained value or `def`.
    auto unwrap_or(T&& def) -> T {
        if (is_ok()) {
            return _get_move<0>();
        } else {
            return rstd::move(def);
        }
    }

    /// Returns the contained `Ok` value or computes it from the `Err` value using the provided closure.
    /// \param op A closure that takes the `Err` value and returns a `T`.
    /// \return The contained value or the result of `op(error)`.
    template<typename F>
    // requires ImpledT<FnOnce<F, T(E)>>
    auto unwrap_or_else(F&& op) -> T {
        if (is_ok()) {
            return _get_move<0>();
        } else {
            return rstd::move(op)(_get_move<1>());
        }
    }

    /// Returns the contained `Ok` value without checking. Undefined behavior if `Err`.
    /// \return The contained `Ok` value.
    [[clang::annotate("safety::borrow_transfer", -1, "Ok.value", "")]]
    constexpr auto unwrap_unchecked() noexcept(rstd::noex_return_v<T>) -> T {
        if (is_ok()) {
            return _get_move<0>();
        } else {
            rstd::unreachable();
        }
    }

    /// Returns the contained `Err` value without checking. Undefined behavior if `Ok`.
    /// \return The contained `Err` value.
    [[clang::annotate("safety::borrow_transfer", -1, "Err.error", "")]]
    constexpr auto unwrap_err_unchecked() noexcept(rstd::noex_return_v<E>) -> E {
        if (is_err()) {
            return _get_move<1>();
        } else {
            rstd::unreachable();
        }
    }

    /// Converts from `Result<T, E>` to `Result<const T&, const E&>`.
    /// \return A `Result` containing const references to the inner values.
    constexpr auto as_ref() const
        -> Result<mtp::add_ref<mtp::add_const<T>>, mtp::add_ref<mtp::add_const<E>>> {
        if (is_ok()) {
            return Ok(_get<0>());
        } else {
            return Err(_get<1>());
        }
    }

    /// Accesses the contained `Ok` value via pointer. Asserts that the result is `Ok`.
    [[nodiscard]]
    constexpr const mtp::rm_ref<T>* operator->() const noexcept {
        rstd_assert(is_ok());
        return rstd::addressof(_get<0>());
    }

    /// Accesses the contained `Ok` value via pointer. Asserts that the result is `Ok`.
    [[nodiscard]]
    constexpr mtp::rm_ref<T>* operator->() noexcept {
        rstd_assert(is_ok());
        return rstd::addressof(_get<0>());
    }

    /// Dereferences the contained `Ok` value. Asserts that the result is `Ok`.
    [[nodiscard]]
    constexpr const T& operator*() const& noexcept {
        rstd_assert(is_ok());
        return _get<0>();
    }

    /// Dereferences the contained `Ok` value. Asserts that the result is `Ok`.
    [[nodiscard]]
    constexpr T& operator*() & noexcept {
        rstd_assert(is_ok());
        return _get<0>();
    }

    /// Dereferences the contained `Ok` value. Asserts that the result is `Ok`.
    [[nodiscard]]
    constexpr const T&& operator*() const&& noexcept {
        rstd_assert(is_ok());
        return rstd::move(*this).template _get<0>();
    }

    /// Dereferences the contained `Ok` value. Asserts that the result is `Ok`.
    [[nodiscard]]
    constexpr T&& operator*() && noexcept {
        rstd_assert(is_ok());
        return rstd::move(*this).template _get<0>();
    }

    /// Returns `true` if the result is `Ok`.
    [[nodiscard]]
    constexpr explicit operator bool() const noexcept {
        return is_ok();
    }

    /// Creates a deep copy of this result and its contained value.
    /// \return A new `Result` with a cloned value or error.
    auto clone() const -> Result
        requires Impled<union_value_t, clone::Clone> && Impled<union_error_t, clone::Clone>
    {
        if (this->is_ok()) {
            if constexpr (mtp::is_ref<T>) {
                return Ok(*as<clone::Clone>(*this->_value_ptr()).clone());
            } else {
                return Ok(as<clone::Clone>(*this->_value_ptr()).clone());
            }
        } else {
            if constexpr (mtp::is_ref<E>) {
                return Err(*as<clone::Clone>(*this->_error_ptr()).clone());
            } else {
                return Err(as<clone::Clone>(*this->_error_ptr()).clone());
            }
        }
    }

    /// Overwrites this result with a clone of the source.
    /// \param source The result to clone from.
    void clone_from(const Result& source)
        requires Impled<union_value_t, clone::Clone> && Impled<union_error_t, clone::Clone>
    {
        if (source.is_ok()) {
            if constexpr (mtp::is_ref<T>) {
                _replace_ok(source.template _get<0>());
            } else {
                _replace_ok(as<clone::Clone>(*source._value_ptr()).clone());
            }
        } else {
            if constexpr (mtp::is_ref<E>) {
                _replace_err(source.template _get<1>());
            } else {
                _replace_err(as<clone::Clone>(*source._error_ptr()).clone());
            }
        }
    }

    template<typename U, typename F>
        requires(! mtp::is_void<U>) && cmp::EqualityComparable<T, U> &&
                cmp::EqualityComparable<E, F>
    friend constexpr auto operator==(const Result& left, const Result<U, F>& right) noexcept(
        noexcept(cmp::eq(mtp::declval<const T&>(), mtp::declval<const U&>())) &&
        noexcept(cmp::eq(mtp::declval<const E&>(), mtp::declval<const F&>()))) -> bool {
        if (left.is_ok()) return right.is_ok() && cmp::eq(*left, *right);
        return right.is_err() && left.equal_error(right);
    }

    RSTD_PARTIAL_ORD()

private:
    template<typename U, typename F>
    constexpr auto equal_error(const Result<U, F>& other) const -> bool {
        return cmp::eq(this->template _get<1>(), other.template _get<1>());
    }
};

/// Creates a `Result` in the `Ok` state containing the given value.
/// \tparam T The success value type.
/// \tparam TErr The error type (can be deduced later).
/// \param val The success value.
/// \return A `Result<T, TErr>` in the `Ok` state.
template<typename T, typename TErr>
[[clang::annotate("safety::borrow_transfer", 0, "", "Ok.value")]]
constexpr auto Ok(T&& val) noexcept(mtp::noex_init_v<T, T>) -> Result<T, TErr> {
    return { rstd::forward<T>(val), ok_tag {} };
}

/// Creates a `Result` in the `Err` state containing the given error.
/// \tparam TErr The error type.
/// \tparam T The success type (can be deduced later).
/// \param val The error value.
/// \return A `Result<T, TErr>` in the `Err` state.
template<typename TErr, typename T>
[[clang::annotate("safety::borrow_transfer", 0, "", "Err.error")]]
constexpr auto Err(TErr&& val) noexcept(mtp::noex_init_v<TErr, TErr>) -> Result<T, TErr> {
    return { rstd::forward<TErr>(val), err_tag {} };
}
} // namespace rstd::result

namespace rstd
{

template<typename T, typename E, typename U, typename F>
    requires cmp::NothrowEqualityComparable<T, U> && cmp::NothrowEqualityComparable<E, F>
struct Impl<cmp::PartialEq<Result<U, F>>, Result<T, E>>
    : cmp::PartialEqFromOperator<Result<T, E>, Result<U, F>> {};

template<typename T, typename E>
    requires Impled<T, cmp::Eq> && Impled<E, cmp::Eq>
struct Impl<cmp::Eq, Result<T, E>> {};

template<typename T, typename E, typename U, typename F>
    requires cmp::NothrowPartiallyOrdered<T, U> && cmp::NothrowPartiallyOrdered<E, F>
struct Impl<cmp::PartialOrd<Result<U, F>>, Result<T, E>> : ImplBase<Result<T, E>> {
    constexpr auto partial_cmp(const Result<U, F>& other) const noexcept -> partial_ordering {
        auto& self = this->self();
        if (self.is_ok() != other.is_ok()) return self.is_err() <=> other.is_err();
        if (self.is_ok()) return cmp::partial_cmp(*self, *other);
        return cmp::partial_cmp(self.template _get<1>(), other.template _get<1>());
    }
};

template<typename T, typename E>
    requires Impled<T, cmp::Ord> && Impled<E, cmp::Ord>
struct Impl<cmp::Ord, Result<T, E>> : ImplBase<Result<T, E>> {
    constexpr auto cmp(const Result<T, E>& other) const noexcept -> strong_ordering {
        auto& self = this->self();
        if (self.is_ok() != other.is_ok()) return self.is_err() <=> other.is_err();
        if (self.is_ok()) return cmp::compare(*self, *other);
        return cmp::compare(self.template _get<1>(), other.template _get<1>());
    }
};

} // namespace rstd

namespace rstd::option
{

template<typename T>
template<typename E>
auto Option<T>::ok_or(E err) -> result::Result<T, E> {
    if (is_some()) return Ok(_get_move(*this));
    return Err(rstd::forward<E>(err));
}

template<typename T>
template<typename F, typename E>
auto Option<T>::ok_or_else(F&& err) -> result::Result<T, E> {
    if (is_some()) return Ok(_get_move(*this));
    return Err(rstd::forward<F>(err)());
}

template<typename T>
constexpr auto Option<T>::transpose()
    requires is_result_payload<T>
{
    using Value  = typename T::value_type;
    using Output = Result<Option<Value>, typename T::error_type>;
    if (is_none()) return Output(Ok(None<Value>()));
    auto&& inner = _get_move(*this);
    if (inner.is_err()) return Output(Err(inner.unwrap_err_unchecked()));
    return Output(Ok(Some<Value>(inner.unwrap_unchecked())));
}

} // namespace rstd::option
