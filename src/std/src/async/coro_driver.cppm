export module rstd:async.coro_driver;
import :async.facility;
import :async.runtime_core;
import :async.task;

using namespace rstd;

namespace rstd::async
{

enum class CoroFrameState
{
    InitialSuspended,
    AwaitSuspended,
    FinalSuspended,
    ResultTaken,
};

enum class DriveActionKind
{
    Suspended,
    SubmitCompletion,
    SubmitFacility,
    ReturnToOwner,
    FinalSuspended,
};

class DriveAction {
    DriveActionKind  m_kind { DriveActionKind::Suspended };
    FacilityEndpoint m_endpoint;
    rstd::uintptr_t  m_facility_id {};

    explicit DriveAction(DriveActionKind kind) noexcept: m_kind(kind) {}

    explicit DriveAction(rstd::uintptr_t facility_id) noexcept
        : m_kind(DriveActionKind::SubmitCompletion), m_facility_id(facility_id) {}

    explicit DriveAction(FacilityEndpoint endpoint) noexcept
        : m_kind(DriveActionKind::SubmitFacility), m_endpoint(rstd::move(endpoint)) {}

public:
    static auto suspended() noexcept -> DriveAction {
        return DriveAction { DriveActionKind::Suspended };
    }

    static auto submit_facility(FacilityEndpoint endpoint) noexcept -> DriveAction {
        return DriveAction { rstd::move(endpoint) };
    }

    static auto submit_completion(rstd::uintptr_t facility_id) noexcept -> DriveAction {
        return DriveAction { facility_id };
    }

    static auto return_to_owner() noexcept -> DriveAction {
        return DriveAction { DriveActionKind::ReturnToOwner };
    }

    static auto final_suspended() noexcept -> DriveAction {
        return DriveAction { DriveActionKind::FinalSuspended };
    }

    auto kind() const noexcept -> DriveActionKind { return m_kind; }
    auto is_suspended() const noexcept -> bool { return m_kind == DriveActionKind::Suspended; }
    auto is_submit_facility() const noexcept -> bool {
        return m_kind == DriveActionKind::SubmitFacility;
    }
    auto is_submit_completion() const noexcept -> bool {
        return m_kind == DriveActionKind::SubmitCompletion;
    }
    auto is_return_to_owner() const noexcept -> bool {
        return m_kind == DriveActionKind::ReturnToOwner;
    }
    auto is_final_suspended() const noexcept -> bool {
        return m_kind == DriveActionKind::FinalSuspended;
    }
    auto take_endpoint() noexcept -> FacilityEndpoint { return rstd::move(m_endpoint); }
    auto facility_id() const noexcept -> rstd::uintptr_t { return m_facility_id; }
};

auto resume_coro_frame(std::coroutine_handle<> handle,
                       AwaitingOperation&      pending,
                       CoroFrameState&         state,
                       task::Context&          cx,
                       AwaitMode               mode,
                       ExecutionDomainKind     segment) -> DriveAction {
    const bool external = segment == ExecutionDomainKind::ExternalExecutor;
    if (state == CoroFrameState::ResultTaken ||
        (external && state == CoroFrameState::FinalSuspended)) {
        rstd::panic { "async coro resumed after completion" };
    }
    if (state == CoroFrameState::FinalSuspended) {
        return DriveAction::final_suspended();
    }

    while (true) {
        if (pending) {
            auto domain        = external ? segment : current_execution_domain();
            auto await_context = AwaitContext { cx, domain, mode };
            auto awaiting      = pending;
            auto transition    = awaiting.advance(await_context);
            switch (transition.kind()) {
            case AwaitTransitionKind::SubmitFacility:
                state = CoroFrameState::AwaitSuspended;
                return DriveAction::submit_facility(transition.take_endpoint());
            case AwaitTransitionKind::SubmitCompletion:
                state = CoroFrameState::AwaitSuspended;
                if (external) return DriveAction::return_to_owner();
                return DriveAction::submit_completion(transition.facility_id());
            case AwaitTransitionKind::ReturnToOwner:
                if (! external) {
                    rstd::panic { "async await operation returned to its current runtime owner" };
                }
                [[fallthrough]];
            case AwaitTransitionKind::Suspend:
                state = CoroFrameState::AwaitSuspended;
                return external ? DriveAction::return_to_owner() : DriveAction::suspended();
            case AwaitTransitionKind::Continue: pending = {}; break;
            }
            handle.resume();
        } else {
            handle.resume();
        }
        if (handle.done()) {
            state = CoroFrameState::FinalSuspended;
            return DriveAction::final_suspended();
        }
    }
}

struct BorrowedCoroFrame {
    std::coroutine_handle<> handle;
    AwaitingOperation&      awaiting;
    CoroFrameState&         state;
    auto resume(task::Context& cx, AwaitMode mode, ExecutionDomainKind segment) const
        -> DriveAction {
        return resume_coro_frame(handle, awaiting, state, cx, mode, segment);
    }
};

template<typename T>
auto borrow_coro_frame(coro<T>& task, CoroFrameState& state) noexcept(! panic_::can_unwind)
    -> BorrowedCoroFrame {
    auto& handle = CoroAccess<T>::handle(task);
    if (! handle) {
        rstd::panic { "empty async coro resumed" };
    }
    return { handle, handle.promise().awaiting, state };
}

template<typename T>
auto complete_coro_facility(coro<T>& task, CoroFrameState state, FacilityEvent& event) -> bool {
    if (state != CoroFrameState::AwaitSuspended) {
        return false;
    }
    auto& promise = CoroAccess<T>::handle(task).promise();
    return promise.awaiting && promise.awaiting.complete_facility(event);
}

template<typename T>
auto submit_coro_completion(coro<T>& task, CoroFrameState state, FacilityCompletionToken&& token)
    -> FacilityCompletionSubmitResult {
    if (state != CoroFrameState::AwaitSuspended) {
        return FacilityCompletionSubmitResult::rejected(rstd::move(token));
    }
    auto& promise = CoroAccess<T>::handle(task).promise();
    if (! promise.awaiting) {
        return FacilityCompletionSubmitResult::rejected(rstd::move(token));
    }
    return promise.awaiting.submit_completion(rstd::move(token));
}

template<typename T>
inline constexpr bool take_result_nothrow = [] {
    if constexpr (mtp::is_void<T>)
        return ! panic_::can_unwind;
    else
        return noexcept(mtp::declval<typename coro<T>::promise_type&>().take_result());
}();

template<typename T>
auto take_coro_result(coro<T>& task, CoroFrameState& state) noexcept(take_result_nothrow<T>) -> T {
    if (state != CoroFrameState::FinalSuspended) {
        rstd::panic { "async coro result taken before final suspend" };
    }
    state = CoroFrameState::ResultTaken;
    return CoroAccess<T>::handle(task).promise().take_result();
}

template<>
inline auto take_coro_result(coro<void>&, CoroFrameState& state) noexcept(! panic_::can_unwind)
    -> void {
    if (state != CoroFrameState::FinalSuspended) {
        rstd::panic { "async coro result taken before final suspend" };
    }
    state = CoroFrameState::ResultTaken;
}

template<typename T>
class CoroWaitOperation {
public:
    using Output = T;

private:
    coro<T>        m_coro;
    CoroFrameState m_state { CoroFrameState::InitialSuspended };
    Option<T>      m_ready;

public:
    explicit CoroWaitOperation(coro<T>&& task) noexcept(mtp::noex_init_v<Option<T>>)
        : m_coro(rstd::move(task)) {}

    auto advance(AwaitContext& cx) -> AwaitTransition {
        auto action = borrow_coro_frame(m_coro, m_state)
                          .resume(cx.poll_context(), cx.mode(), cx.execution_domain());
        if (action.is_suspended()) {
            return AwaitTransition::suspend();
        }
        if (action.is_submit_completion()) {
            return AwaitTransition::submit_completion(action.facility_id());
        }
        if (action.is_submit_facility()) {
            return AwaitTransition::submit_facility(action.take_endpoint());
        }
        if (action.is_return_to_owner()) {
            return AwaitTransition::return_to_owner();
        }
        if (! action.is_final_suspended()) {
            rstd::panic { "child async coro returned an invalid drive action" };
        }
        m_ready.insert(take_coro_result(m_coro, m_state));
        return AwaitTransition::continue_();
    }

    auto complete_facility(FacilityEvent& event) -> bool {
        return complete_coro_facility(m_coro, m_state, event);
    }

    auto submit_completion(FacilityCompletionToken&& token) -> FacilityCompletionSubmitResult {
        return submit_coro_completion(m_coro, m_state, rstd::move(token));
    }

    auto take_output() noexcept(noexcept(rstd::move(m_ready).unwrap_unchecked())) -> T {
        return rstd::move(m_ready).unwrap_unchecked();
    }
};

template<>
class CoroWaitOperation<void> {
public:
    using Output = void;

private:
    coro<void>     m_coro;
    CoroFrameState m_state { CoroFrameState::InitialSuspended };

public:
    explicit CoroWaitOperation(coro<void>&& task) noexcept: m_coro(rstd::move(task)) {}

    auto advance(AwaitContext& cx) -> AwaitTransition {
        auto action = borrow_coro_frame(m_coro, m_state)
                          .resume(cx.poll_context(), cx.mode(), cx.execution_domain());
        if (action.is_suspended()) {
            return AwaitTransition::suspend();
        }
        if (action.is_submit_completion()) {
            return AwaitTransition::submit_completion(action.facility_id());
        }
        if (action.is_submit_facility()) {
            return AwaitTransition::submit_facility(action.take_endpoint());
        }
        if (action.is_return_to_owner()) {
            return AwaitTransition::return_to_owner();
        }
        if (! action.is_final_suspended()) {
            rstd::panic { "child async coro returned an invalid drive action" };
        }
        take_coro_result(m_coro, m_state);
        return AwaitTransition::continue_();
    }

    auto complete_facility(FacilityEvent& event) -> bool {
        return complete_coro_facility(m_coro, m_state, event);
    }

    auto submit_completion(FacilityCompletionToken&& token) -> FacilityCompletionSubmitResult {
        return submit_coro_completion(m_coro, m_state, rstd::move(token));
    }

    constexpr void take_output() const noexcept {}
};

template<typename T>
struct AwaitableTraits<coro<T>> {
    using Output = T;

    static auto make_suspension(coro<T>&& task) noexcept(noexcept(
        AwaitSuspension<CoroWaitOperation<T>> { CoroWaitOperation<T> { rstd::move(task) } })) {
        auto operation = CoroWaitOperation<T> { rstd::move(task) };
        return AwaitSuspension<decltype(operation)> { rstd::move(operation) };
    }
};

} // namespace rstd::async
