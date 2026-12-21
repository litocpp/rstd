#pragma once

#if defined(__wasm__)
#define RSTD_ARCH_WASM 1
#endif

#if defined(__wasm32__)
#define RSTD_ARCH_WASM32 1
#endif

#if defined(__wasi__)
#define RSTD_OS_WASI 1
#endif

#if defined(__EMSCRIPTEN__)
#define RSTD_OS_EMSCRIPTEN 1
#endif

#if defined(_WIN32)
#define RSTD_OS_WINDOWS 1
#endif

#if defined(__linux__)
#define RSTD_OS_LINUX 1
#endif

#if __is_target_vendor(apple)
#define RSTD_VENDOR_APPLE 1
#endif

#if __is_target_os(macos)
#define RSTD_OS_MACOS 1
#endif

#if defined(__unix__) || defined(RSTD_VENDOR_APPLE)
#define RSTD_OS_UNIX 1
#endif

#if ! defined(RSTD_OS_WINDOWS) && ! defined(RSTD_OS_LINUX) && ! defined(RSTD_OS_MACOS) && \
    ! defined(RSTD_OS_WASI) && ! defined(RSTD_OS_EMSCRIPTEN) && ! defined(RSTD_OS_UNIX)
#define RSTD_OS_UNKNOWN 1
#endif

#if RSTD_ARCH_WASM32 && RSTD_OS_UNKNOWN && ! defined(__wasm_atomics__)
#define RSTD_WASM_SINGLE_THREAD 1
#endif

#if defined(_MSC_VER)
#define RSTD_ATTR_NO_UNIQUE_ADDRESS [[msvc::no_unique_address]]
#else
#define RSTD_ATTR_NO_UNIQUE_ADDRESS [[no_unique_address]]
#endif

// Use named selectors so a method table has the same identity across module partitions.
#define RSTD_DETAIL_TRAIT_SLOT(name)                                               \
    template<class T>                                                              \
    static consteval auto name##_slot() {                                          \
        if constexpr (requires { { &T::name } -> ::rstd::mtp::trait_override; })   \
            return &T::name;                                                       \
        else                                                                       \
            return ::rstd::TraitDefault {};                                        \
    }

// Opt in separately so USE_TRAIT does not suppress implicit equality for a defaulted <=>.
#define RSTD_PARTIAL_EQ()                                                        \
    template<typename RstdRhs>                                                   \
        requires ::rstd::Impled<Self, ::rstd::cmp::PartialEq<RstdRhs>>           \
    friend constexpr bool operator==(const Self& a, const RstdRhs& b) noexcept { \
        return ::rstd::as<::rstd::cmp::PartialEq<RstdRhs>>(a).eq(b);             \
    }

#define RSTD_PARTIAL_ORD()                                                        \
    template<typename RstdRhs>                                                    \
        requires ::rstd::Impled<Self, ::rstd::cmp::PartialOrd<RstdRhs>>           \
    friend constexpr auto operator<=>(const Self& a, const RstdRhs& b) noexcept { \
        return ::rstd::cmp::compare_three_way(a, b);                              \
    }

#define RSTD_DETAIL_DEREF_OPERATORS()                                              \
    template<typename _USE_TRAIT_SELF = Self>                                      \
        requires rstd::Impled<_USE_TRAIT_SELF, rstd::ops::Deref>                   \
    constexpr decltype(auto) operator*() const noexcept {                          \
        return rstd::ops::deref_value(static_cast<const _USE_TRAIT_SELF&>(*this)); \
    }                                                                              \
    template<typename _USE_TRAIT_SELF = Self>                                      \
        requires rstd::Impled<_USE_TRAIT_SELF, rstd::ops::DerefMut>                \
    constexpr decltype(auto) operator*() noexcept {                                \
        return rstd::ops::deref_value(static_cast<_USE_TRAIT_SELF&>(*this));       \
    }                                                                              \
    template<typename _USE_TRAIT_SELF = Self>                                      \
        requires rstd::Impled<_USE_TRAIT_SELF, rstd::ops::Deref>                   \
    constexpr auto operator->() const noexcept {                                   \
        return rstd::ops::deref_arrow(static_cast<const _USE_TRAIT_SELF&>(*this)); \
    }                                                                              \
    template<typename _USE_TRAIT_SELF = Self>                                      \
        requires rstd::Impled<_USE_TRAIT_SELF, rstd::ops::DerefMut>                \
    constexpr auto operator->() noexcept {                                         \
        return rstd::ops::deref_arrow(static_cast<_USE_TRAIT_SELF&>(*this));       \
    }

#define USE_TRAIT(Class)         \
    using Self = Class;          \
    template<typename, typename> \
    friend struct rstd::Impl;    \
    RSTD_DETAIL_DEREF_OPERATORS()

#define RSTD_STR(a, ...)   #a
#define RSTD_FIRST(a, ...) a
#define RSTD_REST(a, ...)  __VA_ARGS__

#define RSTD_REST_ARGS(a, ...) __VA_OPT__(, ) __VA_ARGS__

#define RSTD_DETAIL_CONCAT_INNER(a, b) a##b
#define RSTD_DETAIL_CONCAT(a, b)       RSTD_DETAIL_CONCAT_INNER(a, b)

#define RSTD_DETAIL_HAS_ARGS(...)         RSTD_FIRST(__VA_OPT__(1, ) 0)
#define RSTD_DETAIL_IF_0(then, otherwise) otherwise
#define RSTD_DETAIL_IF_1(then, otherwise) then
#define RSTD_DETAIL_IF_ARGS(...) \
    RSTD_DETAIL_CONCAT(RSTD_DETAIL_IF_, RSTD_DETAIL_HAS_ARGS(__VA_ARGS__))

#define RSTD_DETAIL_UNPAREN(...)            __VA_ARGS__
#define RSTD_DETAIL_APPLY(macro, arguments) macro arguments

#define RSTD_DETAIL_FOR_EACH_SEPARATOR_COMMA() ,
#define RSTD_DETAIL_FOR_EACH_SEPARATOR_NONE()

#include <rstd/for_each.hpp>

#define RSTD_DETAIL_TRY_BODY_1(EXPR, RETURN)                                                      \
    __extension__({                                                                               \
        auto&& rstd_try_result_ = (EXPR);                                                         \
        static_assert(::rstd::try_::TrySource<decltype(rstd_try_result_)>,                        \
                      "rstd_try requires rstd::Result, rstd::Option, or rstd::ops::ControlFlow"); \
        if (! ::rstd::try_::is_success(rstd_try_result_)) {                                       \
            RETURN ::rstd::try_::take_residual(::rstd::move(rstd_try_result_));                   \
        }                                                                                         \
        ::rstd::try_::take_output(::rstd::move(rstd_try_result_));                                \
    })

#define RSTD_DETAIL_TRY_BODY_2(EXPR, FALLBACK, RETURN)                                            \
    __extension__({                                                                               \
        auto&& rstd_try_result_ = (EXPR);                                                         \
        static_assert(::rstd::try_::TrySource<decltype(rstd_try_result_)>,                        \
                      "rstd_try requires rstd::Result, rstd::Option, or rstd::ops::ControlFlow"); \
        if (! ::rstd::try_::is_success(rstd_try_result_)) {                                       \
            auto&& _e = ::rstd::try_::take_failure(::rstd::move(rstd_try_result_));               \
            RETURN ::rstd::try_::into_residual(                                                   \
                ::rstd::try_::resolve_fallback((FALLBACK), ::rstd::forward<decltype(_e)>(_e)));   \
        }                                                                                         \
        ::rstd::try_::take_output(::rstd::move(rstd_try_result_));                                \
    })

#define RSTD_DETAIL_TRY_1(EXPR) ::rstd::try_::finish(RSTD_DETAIL_TRY_BODY_1(EXPR, return))
#define RSTD_DETAIL_TRY_2(EXPR, FALLBACK) \
    ::rstd::try_::finish(RSTD_DETAIL_TRY_BODY_2(EXPR, FALLBACK, return))
#define RSTD_DETAIL_CO_TRY_1(EXPR) ::rstd::try_::finish(RSTD_DETAIL_TRY_BODY_1(EXPR, co_return))
#define RSTD_DETAIL_CO_TRY_2(EXPR, FALLBACK) \
    ::rstd::try_::finish(RSTD_DETAIL_TRY_BODY_2(EXPR, FALLBACK, co_return))

#define RSTD_DETAIL_SELECT_TRY(_1, _2, NAME, ...) NAME
#define rstd_try(...) \
    RSTD_DETAIL_SELECT_TRY(__VA_ARGS__, RSTD_DETAIL_TRY_2, RSTD_DETAIL_TRY_1)(__VA_ARGS__)
#define rstd_co_try(...) \
    RSTD_DETAIL_SELECT_TRY(__VA_ARGS__, RSTD_DETAIL_CO_TRY_2, RSTD_DETAIL_CO_TRY_1)(__VA_ARGS__)

#ifdef NDEBUG
#define debug_assert(...)    ((void)0)
#define debug_assert_eq(...) ((void)0)
#else
#define debug_assert(EXP, ...) \
    if (! (EXP)) [[unlikely]]  \
    rstd::panic(#EXP RSTD_STR(__VA_ARGS__) RSTD_REST_ARGS(__VA_ARGS__))
#define debug_assert_eq(A, B) debug_assert((A) == (B))
#endif

#define rstd_assert(EXP, ...) \
    if (! (EXP)) [[unlikely]] \
    rstd::panic(#EXP RSTD_STR(__VA_ARGS__) RSTD_REST_ARGS(__VA_ARGS__))
#define rstd_assert_eq(A, B) rstd_assert((A) == (B))

#define rstd_error(...)                                                                \
    do {                                                                               \
        if (rstd::log::log_enabled(rstd::log::Level::Error, rstd::ref<rstd::str>())) { \
            rstd::log::error(__VA_ARGS__);                                             \
        }                                                                              \
    } while (0)

#define rstd_warn(...)                                                                \
    do {                                                                              \
        if (rstd::log::log_enabled(rstd::log::Level::Warn, rstd::ref<rstd::str>())) { \
            rstd::log::warn(__VA_ARGS__);                                             \
        }                                                                             \
    } while (0)

#define rstd_info(...)                                                                \
    do {                                                                              \
        if (rstd::log::log_enabled(rstd::log::Level::Info, rstd::ref<rstd::str>())) { \
            rstd::log::info(__VA_ARGS__);                                             \
        }                                                                             \
    } while (0)

#ifdef NDEBUG
#define rstd_debug(...) ((void)0)
#else
#define rstd_debug(...)                                                                \
    do {                                                                               \
        if (rstd::log::log_enabled(rstd::log::Level::Debug, rstd::ref<rstd::str>())) { \
            rstd::log::debug(__VA_ARGS__);                                             \
        }                                                                              \
    } while (0)
#endif

#define rstd_trace(...)                                                                \
    do {                                                                               \
        if (rstd::log::log_enabled(rstd::log::Level::Trace, rstd::ref<rstd::str>())) { \
            rstd::log::trace(__VA_ARGS__);                                             \
        }                                                                              \
    } while (0)

// Target-specific macros
#define rstd_error_t(TARGET, ...)                                      \
    do {                                                               \
        if (rstd::log::log_enabled(rstd::log::Level::Error, TARGET)) { \
            rstd::log::error(TARGET, __VA_ARGS__);                     \
        }                                                              \
    } while (0)

#define rstd_warn_t(TARGET, ...)                                      \
    do {                                                              \
        if (rstd::log::log_enabled(rstd::log::Level::Warn, TARGET)) { \
            rstd::log::warn(TARGET, __VA_ARGS__);                     \
        }                                                             \
    } while (0)

#define rstd_info_t(TARGET, ...)                                      \
    do {                                                              \
        if (rstd::log::log_enabled(rstd::log::Level::Info, TARGET)) { \
            rstd::log::info(TARGET, __VA_ARGS__);                     \
        }                                                             \
    } while (0)

#ifdef NDEBUG
#define rstd_debug_t(...) ((void)0)
#else
#define rstd_debug_t(TARGET, ...)                                      \
    do {                                                               \
        if (rstd::log::log_enabled(rstd::log::Level::Debug, TARGET)) { \
            rstd::log::debug(TARGET, __VA_ARGS__);                     \
        }                                                              \
    } while (0)
#endif

#define rstd_trace_t(TARGET, ...)                                      \
    do {                                                               \
        if (rstd::log::log_enabled(rstd::log::Level::Trace, TARGET)) { \
            rstd::log::trace(TARGET, __VA_ARGS__);                     \
        }                                                              \
    } while (0)
