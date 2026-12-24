export module rstd:async.runtime_driver;
import :async.task;
import :async.coro_driver;

using namespace rstd;

namespace rstd::async
{

template<typename T>
class RuntimeCoroDriver {
    Option<coro<T>> m_coro;
    CoroFrameState  m_state { CoroFrameState::InitialSuspended };

public:
    explicit RuntimeCoroDriver(coro<T>&& task) noexcept: m_coro(Some(rstd::move(task))) {}

    RuntimeCoroDriver(const RuntimeCoroDriver&)                        = delete;
    auto operator=(const RuntimeCoroDriver&) -> RuntimeCoroDriver&     = delete;
    RuntimeCoroDriver(RuntimeCoroDriver&&) noexcept                    = default;
    auto operator=(RuntimeCoroDriver&&) noexcept -> RuntimeCoroDriver& = default;
    ~RuntimeCoroDriver()                                               = default;

    auto borrow_frame() noexcept(noexcept(borrow_coro_frame(*m_coro, m_state)))
        -> BorrowedCoroFrame {
        return borrow_coro_frame(*m_coro, m_state);
    }

    auto drive(task::Context& cx, AwaitMode mode = AwaitMode::Native) {
        return borrow_frame().resume(cx, mode, ExecutionDomainKind::RuntimeWorker);
    }

    auto resume_external_segment(task::Context& cx, AwaitMode mode = AwaitMode::Native) {
        return borrow_frame().resume(cx, mode, ExecutionDomainKind::ExternalExecutor);
    }

    auto complete_facility(FacilityEvent& event) -> bool {
        return complete_coro_facility(*m_coro, m_state, event);
    }

    auto submit_completion(FacilityCompletionToken&& token) -> FacilityCompletionSubmitResult {
        return submit_coro_completion(*m_coro, m_state, rstd::move(token));
    }

    auto take_result() noexcept(noexcept(take_coro_result(*m_coro, m_state))) -> T {
        return take_coro_result(*m_coro, m_state);
    }

    void release_frame() noexcept(noexcept(m_coro = None())) { m_coro = None(); }
};

template<typename T>
auto make_runtime_driver(coro<T> task) noexcept -> RuntimeCoroDriver<T> {
    return RuntimeCoroDriver<T> { rstd::move(task) };
}

} // namespace rstd::async
