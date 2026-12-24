export module rstd:async.awaitable;
export import :async.forward;
import :async.facility;
#if LITO_FEAT_ASYNC_DEBUG
import :async.debug;
#endif

using namespace rstd;

using namespace rstd::literals;

namespace rstd::async
{

enum class ExecutionDomainKind
{
    RuntimeWorker,
    ExternalExecutor,
};

enum class AwaitMode
{
    Native,
    FuturePoll,
};

class AwaitContext {
    task::Context*      m_poll_context;
    ExecutionDomainKind m_execution_domain;
    AwaitMode           m_mode;

public:
    explicit constexpr AwaitContext(
        task::Context&      cx,
        ExecutionDomainKind execution_domain = ExecutionDomainKind::RuntimeWorker,
        AwaitMode           mode             = AwaitMode::Native) noexcept
        : m_poll_context(rstd::addressof(cx)), m_execution_domain(execution_domain), m_mode(mode) {}

    constexpr auto poll_context() const noexcept -> task::Context& {
        [[unsafe]] { return *m_poll_context; }
    }
    constexpr auto execution_domain() const noexcept -> ExecutionDomainKind {
        return m_execution_domain;
    }
    constexpr auto waker() const noexcept -> const task::Waker& { return poll_context().waker(); }
    constexpr auto mode() const noexcept -> AwaitMode { return m_mode; }
};

/// Resolves the future type produced by an `IntoFuture` implementation.
export template<typename A>
using into_future_t = typename mtp::rm_cvf<A>::Future;

enum class AwaitTransitionKind
{
    Continue,
    Suspend,
    SubmitCompletion,
    SubmitFacility,
    ReturnToOwner,
};

class AwaitTransition {
    AwaitTransitionKind m_kind { AwaitTransitionKind::Suspend };
    FacilityEndpoint    m_endpoint;
    rstd::uintptr_t     m_facility_id {};

    explicit AwaitTransition(AwaitTransitionKind kind) noexcept: m_kind(kind) {}

    explicit AwaitTransition(rstd::uintptr_t facility_id) noexcept
        : m_kind(AwaitTransitionKind::SubmitCompletion), m_facility_id(facility_id) {}

    explicit AwaitTransition(FacilityEndpoint endpoint) noexcept
        : m_kind(AwaitTransitionKind::SubmitFacility), m_endpoint(rstd::move(endpoint)) {}

public:
    static auto continue_() noexcept -> AwaitTransition {
        return AwaitTransition { AwaitTransitionKind::Continue };
    }

    static auto suspend() noexcept -> AwaitTransition {
        return AwaitTransition { AwaitTransitionKind::Suspend };
    }

    static auto submit_facility(FacilityEndpoint endpoint) noexcept -> AwaitTransition {
        return AwaitTransition { rstd::move(endpoint) };
    }

    static auto submit_completion(rstd::uintptr_t facility_id) noexcept -> AwaitTransition {
        return AwaitTransition { facility_id };
    }

    static auto return_to_owner() noexcept -> AwaitTransition {
        return AwaitTransition { AwaitTransitionKind::ReturnToOwner };
    }

    auto kind() const noexcept -> AwaitTransitionKind { return m_kind; }
    auto take_endpoint() noexcept -> FacilityEndpoint { return rstd::move(m_endpoint); }
    auto facility_id() const noexcept -> rstd::uintptr_t { return m_facility_id; }
};

template<typename A>
struct AwaitableTraits;

template<typename A>
concept InternalAwaitable = requires { typename AwaitableTraits<mtp::rm_cvf<A>>::Output; };

/// A trait for values that can be converted into a pollable future.
export struct IntoFuture {
    template<class Self, class Delegate = void>
    struct Api {
        using Trait  = IntoFuture;
        using Future = typename Self::Future;

        auto into_future() -> Future { return trait_call<0>(this); }
    };

    template<typename F>
        requires requires { typename F::Future; }
    using Funcs = TraitFuncs<&F::into_future>;
};

template<typename A>
concept FutureInput = requires { typename future::future_output_t<A>; } &&
                      Impled<mtp::rm_cvf<A>, future::Future<future::future_output_t<A>>>;

template<typename A>
concept IntoFutureInput = (! InternalAwaitable<A>) && (! FutureInput<A>) && requires {
    typename into_future_t<A>;
} && Impled<mtp::rm_cvf<A>, IntoFuture> && FutureInput<into_future_t<A>>;

} // namespace rstd::async

namespace rstd::async
{

template<typename A>
struct AwaitOutput {
    using type = future::future_output_t<A>;
};

template<InternalAwaitable A>
struct AwaitOutput<A> {
    using type = typename AwaitableTraits<mtp::rm_cvf<A>>::Output;
};

template<IntoFutureInput A>
struct AwaitOutput<A> {
    using type = future::future_output_t<into_future_t<A>>;
};

/// Resolves the value produced by awaiting an awaitable input.
export template<typename A>
using await_output_t = typename AwaitOutput<A>::type;

/// Accepts native awaitables, futures, and values implementing `IntoFuture`.
export template<typename A>
concept AwaitableInput = InternalAwaitable<A> || FutureInput<A> || IntoFutureInput<A>;

template<typename T>
struct AwaitPollResult {
    Option<T> value;

    template<typename Poll>
    void store(Poll ready) {
        value.insert(rstd::move(ready).take());
    }

    template<typename Operation>
    auto take(Operation& operation) -> T {
        if (value.is_some()) return value.take().unwrap_unchecked();
        return operation.take_output();
    }
};

template<>
struct AwaitPollResult<void> {
    bool ready { false };

    template<typename Poll>
    void store(Poll value) {
        rstd::move(value).take();
        ready = true;
    }

    template<typename Operation>
    void take(Operation& operation) {
        if (! ready) operation.take_output();
    }
};

template<typename Operation, typename Output = typename mtp::rm_cvf<Operation>::Output>
class AwaitSuspension {
    Operation m_operation;
#if LITO_FEAT_ASYNC_DEBUG
    debug::WaitGuard debug_wait_;
    source_location  debug_location_;
#endif
    [[no_unique_address]]
    mtp::cond<FutureInput<Operation>, AwaitPollResult<Output>, empty> m_polled;

public:
    explicit AwaitSuspension(Operation&& operation)
#if ! LITO_FEAT_ASYNC_DEBUG
        noexcept(mtp::noex_init_v<Operation, Operation&&> && mtp::noex_init_v<decltype(m_polled)>)
#endif
        : m_operation(rstd::forward<Operation>(operation)) {
    }

#if LITO_FEAT_ASYNC_DEBUG
    void debug_location(source_location location) { debug_location_ = location; }
#endif

    constexpr auto await_ready() const noexcept -> bool { return false; }

    template<typename Promise>
    void await_suspend(std::coroutine_handle<Promise> handle) noexcept {
        handle.promise().set_awaiting(this);
    }

    static constexpr bool resume_nothrow = [] {
#if ! LITO_FEAT_ASYNC_DEBUG
        if constexpr (! FutureInput<Operation>) {
            return requires(Operation& operation) {
                { operation.take_output() } noexcept -> mtp::same_as<Output>;
            };
        }
#endif
        return false;
    }();

    auto await_resume() noexcept(resume_nothrow) -> Output {
#if LITO_FEAT_ASYNC_DEBUG
        debug_wait_.reset();
#endif
        if constexpr (FutureInput<Operation>) {
            return m_polled.take(m_operation);
        } else {
            return m_operation.take_output();
        }
    }

    auto advance(AwaitContext& cx) -> AwaitTransition {
#if LITO_FEAT_ASYNC_DEBUG
        debug_wait_.begin("await"_str, 0, debug_location_);
#endif
        if constexpr (FutureInput<Operation>) {
            if (cx.mode() == AwaitMode::FuturePoll &&
                cx.execution_domain() == ExecutionDomainKind::RuntimeWorker) {
                auto out = future::poll(m_operation, cx.poll_context());
                if (out.is_pending()) return AwaitTransition::suspend();
                m_polled.store(rstd::move(out));
                return AwaitTransition::continue_();
            }
        }
        return m_operation.advance(cx);
    }

    template<typename Event>
        requires requires(Operation& operation, Event& event) {
            { operation.complete_facility(event) } -> mtp::same_as<bool>;
        }
    auto complete_facility(Event& event) -> bool {
        return m_operation.complete_facility(event);
    }

    template<typename Token>
        requires requires(Operation& operation, Token&& token) {
            { operation.submit_completion(rstd::forward<Token>(token)) };
        }
    auto submit_completion(Token&& token) {
        return m_operation.submit_completion(rstd::forward<Token>(token));
    }
};

template<typename F, typename T = future::future_output_t<F>>
class FuturePollOperation {
    F         m_future;
    Option<T> m_result;

public:
    using Output = T;

    explicit FuturePollOperation(F&& future) noexcept(mtp::noex_init_v<F, F&&> &&
                                                      mtp::noex_init_v<Option<T>>)
        : m_future(rstd::forward<F>(future)) {}

    auto take_output() noexcept(noexcept(rstd::move(m_result).unwrap_unchecked())) -> Output {
        return rstd::move(m_result).unwrap_unchecked();
    }

    auto advance(AwaitContext& cx) -> AwaitTransition {
        if (cx.execution_domain() == ExecutionDomainKind::ExternalExecutor) {
            return AwaitTransition::return_to_owner();
        }
        auto out = future::poll(m_future, cx.poll_context());
        if (out.is_pending()) {
            return AwaitTransition::suspend();
        }
        m_result.insert(rstd::move(out).take());
        return AwaitTransition::continue_();
    }
};

template<typename F>
class FuturePollOperation<F, void> {
    F m_future;

public:
    using Output = void;

    explicit FuturePollOperation(F&& future) noexcept(mtp::noex_init_v<F, F&&>)
        : m_future(rstd::forward<F>(future)) {}

    void take_output() const noexcept {}

    auto advance(AwaitContext& cx) -> AwaitTransition {
        if (cx.execution_domain() == ExecutionDomainKind::ExternalExecutor) {
            return AwaitTransition::return_to_owner();
        }
        auto out = future::poll(m_future, cx.poll_context());
        if (out.is_pending()) {
            return AwaitTransition::suspend();
        }
        rstd::move(out).take();
        return AwaitTransition::continue_();
    }
};

template<InternalAwaitable A>
auto make_suspension(A&& awaitable) noexcept(
    noexcept(AwaitableTraits<mtp::rm_cvf<A>>::make_suspension(rstd::forward<A>(awaitable)))) {
    return AwaitableTraits<mtp::rm_cvf<A>>::make_suspension(rstd::forward<A>(awaitable));
}

template<typename F>
    requires FutureInput<F> && (! InternalAwaitable<F>)
auto make_suspension(F&& future) noexcept(noexcept(AwaitSuspension<FuturePollOperation<F>> {
    FuturePollOperation<F> { rstd::forward<F>(future) } })) {
    auto operation = FuturePollOperation<F> { rstd::forward<F>(future) };
    return AwaitSuspension<decltype(operation)> { rstd::move(operation) };
}

template<IntoFutureInput A>
auto make_suspension(A&& awaitable) {
    auto future    = as<IntoFuture>(awaitable).into_future();
    auto operation = FuturePollOperation<decltype(future)> { rstd::move(future) };
    return AwaitSuspension<decltype(operation)> { rstd::move(operation) };
}

} // namespace rstd::async
