export module rstd:async.task;
export import :async.awaitable;
import :async.frame_allocator;
import :async.runtime_core;

using namespace rstd;

struct AwaitingOperation {
    void* ptr { nullptr };
    async::AwaitTransition (*advance_fn)(void*, async::AwaitContext&) { nullptr };
    bool (*complete_facility_fn)(void*, FacilityEvent&) { nullptr };
    FacilityCompletionSubmitResult (*submit_completion_fn)(void*,
                                                           FacilityCompletionToken&&) { nullptr };

    template<typename Suspension>
    static auto make(Suspension* suspension) noexcept -> AwaitingOperation {
        auto operation = AwaitingOperation {
            suspension,
            [](void* ptr, async::AwaitContext& cx) -> async::AwaitTransition {
                [[unsafe]] { return static_cast<Suspension*>(ptr)->advance(cx); }
            },
            nullptr,
            nullptr,
        };
        if constexpr (requires(Suspension& value, FacilityEvent& event) {
                          { value.complete_facility(event) } -> mtp::same_as<bool>;
                      }) {
            operation.complete_facility_fn = [](void* ptr, FacilityEvent& event) -> bool {
                [[unsafe]] { return static_cast<Suspension*>(ptr)->complete_facility(event); }
            };
        }
        if constexpr (requires(Suspension& value, FacilityCompletionToken token) {
                          {
                              value.submit_completion(rstd::move(token))
                          } -> mtp::same_as<FacilityCompletionSubmitResult>;
                      }) {
            operation.submit_completion_fn =
                [](void* ptr, FacilityCompletionToken&& token) -> FacilityCompletionSubmitResult {
                [[unsafe]] {
                    return static_cast<Suspension*>(ptr)->submit_completion(rstd::move(token));
                }
            };
        }
        return operation;
    }

    constexpr explicit operator bool() const noexcept { return ptr != nullptr; }

    auto advance(async::AwaitContext& cx) const -> async::AwaitTransition {
        [[unsafe]] { return advance_fn(ptr, cx); }
    }

    auto complete_facility(FacilityEvent& event) const -> bool {
        if (complete_facility_fn == nullptr) return false;
        [[unsafe]] { return complete_facility_fn(ptr, event); }
    }

    auto submit_completion(FacilityCompletionToken&& token) const
        -> FacilityCompletionSubmitResult {
        if (submit_completion_fn == nullptr) {
            return FacilityCompletionSubmitResult::unsupported(rstd::move(token));
        }
        [[unsafe]] { return submit_completion_fn(ptr, rstd::move(token)); }
    }
};

using namespace rstd::literals;

namespace rstd::async
{

// Keep the terminate path for coroutine_handle::destroy in one place.
#if defined(__cpp_exceptions)
[[gnu::noinline]]
#endif
void destroy_coro_frame(std::coroutine_handle<> handle) noexcept {
    handle.destroy();
}

[[gnu::cold]] [[noreturn]]
void abort_unhandled_coroutine_exception() noexcept {
    constexpr char message[] = "unhandled exception in async coro";
    rstd::panic_fmt_nounwind({ message, sizeof(message) - 1, nullptr, 0 },
                             source_location::current());
}

#if defined(__clang__) && __has_cpp_attribute(clang::coro_await_elidable)
#define RSTD_CORO_AWAIT_ELIDABLE [[clang::coro_await_elidable]]
#else
#define RSTD_CORO_AWAIT_ELIDABLE
#endif

template<typename T>
struct CoroAccess;

#if ! LITO_FEAT_ASYNC_DEBUG
template<typename A>
inline constexpr bool transform_nothrow = [] {
    using Suspension = decltype(make_suspension(mtp::declval<A&&>()));
    if constexpr (mtp::is_ref<Suspension>)
        return false;
    else
        return noexcept(make_suspension(mtp::declval<A&&>()));
}();
#endif

export template<typename T>
class RSTD_CORO_AWAIT_ELIDABLE coro {
public:
    using Future = CoroFuture<T>;
    auto into_future() noexcept -> Future;
    struct promise_type : CoroFrameAllocation {
        AwaitingOperation awaiting {};
        Option<T>         result;

        auto get_return_object() noexcept -> coro {
            return coro { std::coroutine_handle<promise_type>::from_promise(*this) };
        }

        constexpr auto initial_suspend() const noexcept { return std::suspend_always {}; }
        constexpr auto final_suspend() const noexcept { return std::suspend_always {}; }

        template<typename U>
        void return_value(U&& value) noexcept(noexcept(result.insert(rstd::forward<U>(value)))) {
            result.insert(rstd::forward<U>(value));
        }

        void unhandled_exception() noexcept { abort_unhandled_coroutine_exception(); }

        template<typename Suspension>
        void set_awaiting(Suspension* suspension) noexcept {
            awaiting = AwaitingOperation::make(suspension);
        }

        template<AwaitableInput A>
        auto await_transform(A&& awaitable
#if LITO_FEAT_ASYNC_DEBUG
                             ,
                             source_location location = source_location::current()) {
            auto suspension = make_suspension(rstd::forward<A>(awaitable));
            if constexpr (requires { suspension.debug_location(location); })
                suspension.debug_location(location);
            return suspension;
#else
                             ) noexcept(transform_nothrow<A>) {
            return make_suspension(rstd::forward<A>(awaitable));
#endif
        }

        auto take_result() noexcept(! panic_::can_unwind &&
                                    noexcept(rstd::move(result).unwrap_unchecked())) -> T {
            if (result.is_none()) {
                rstd::panic { "async coro completed without a value" };
            }
            return rstd::move(result).unwrap_unchecked();
        }
    };

private:
    using Handle = std::coroutine_handle<promise_type>;

    Handle m_handle {};

    explicit coro(Handle handle) noexcept: m_handle(handle) {}

    friend struct CoroAccess<T>;

public:
    coro(const coro&)            = delete;
    coro& operator=(const coro&) = delete;

    coro(coro&& other) noexcept: m_handle(rstd::exchange(other.m_handle, {})) {}

    auto operator=(coro&& other) noexcept -> coro& {
        if (this != &other) {
            if (m_handle) {
                destroy_coro_frame(m_handle);
            }
            m_handle = rstd::exchange(other.m_handle, {});
        }
        return *this;
    }

    ~coro() {
        if (m_handle) {
            destroy_coro_frame(m_handle);
        }
    }
};

template<>
class RSTD_CORO_AWAIT_ELIDABLE coro<void> {
public:
    using Future = CoroFuture<void>;
    auto into_future() noexcept -> Future;
    struct promise_type : CoroFrameAllocation {
        AwaitingOperation awaiting {};

        auto get_return_object() noexcept -> coro {
            return coro { std::coroutine_handle<promise_type>::from_promise(*this) };
        }

        constexpr auto initial_suspend() const noexcept { return std::suspend_always {}; }
        constexpr auto final_suspend() const noexcept { return std::suspend_always {}; }

        constexpr void return_void() const noexcept {}

        void unhandled_exception() noexcept { abort_unhandled_coroutine_exception(); }

        template<typename Suspension>
        void set_awaiting(Suspension* suspension) noexcept {
            awaiting = AwaitingOperation::make(suspension);
        }

        template<AwaitableInput A>
        auto await_transform(A&& awaitable
#if LITO_FEAT_ASYNC_DEBUG
                             ,
                             source_location location = source_location::current()) {
            auto suspension = make_suspension(rstd::forward<A>(awaitable));
            if constexpr (requires { suspension.debug_location(location); })
                suspension.debug_location(location);
            return suspension;
#else
                             ) noexcept(transform_nothrow<A>) {
            return make_suspension(rstd::forward<A>(awaitable));
#endif
        }
    };

private:
    using Handle = std::coroutine_handle<promise_type>;

    Handle m_handle {};

    explicit coro(Handle handle) noexcept: m_handle(handle) {}

    friend struct CoroAccess<void>;

public:
    coro(const coro&)            = delete;
    coro& operator=(const coro&) = delete;

    coro(coro&& other) noexcept: m_handle(rstd::exchange(other.m_handle, {})) {}

    auto operator=(coro&& other) noexcept -> coro& {
        if (this != &other) {
            if (m_handle) {
                destroy_coro_frame(m_handle);
            }
            m_handle = rstd::exchange(other.m_handle, {});
        }
        return *this;
    }

    ~coro() {
        if (m_handle) {
            destroy_coro_frame(m_handle);
        }
    }
};

#undef RSTD_CORO_AWAIT_ELIDABLE

template<typename T>
struct CoroAccess {
    static auto handle(coro<T>& task) noexcept
        -> std::coroutine_handle<typename coro<T>::promise_type>& {
        return task.m_handle;
    }
};

export template<AwaitableInput A>
    requires(! mtp::spec_of<mtp::rm_cvf<A>, coro>)
auto into_coro(A awaitable) -> coro<await_output_t<A>> {
    if constexpr (mtp::is_void<await_output_t<A>>) {
        co_await rstd::move(awaitable);
        co_return;
    } else {
        co_return co_await rstd::move(awaitable);
    }
}

export template<typename T>
#if defined(__clang__) && __has_cpp_attribute(clang::coro_await_elidable_argument)
auto into_coro([[clang::coro_await_elidable_argument]] coro<T> task) noexcept -> coro<T> {
#else
auto into_coro(coro<T> task) noexcept -> coro<T> {
#endif
    return rstd::move(task);
}

} // namespace rstd::async
