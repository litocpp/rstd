export module rstd:async.spawn;
export import :async.awaitable;
export import rstd.io;
import :async.blocking_pool;
import :async.runtime_core;
import :async.facility;
import :async.frame_allocator;
import :async.runtime_driver;
import :async.coro_driver;
import :async.task;
import :async.terminal;
import rstd.alloc;
import :sync;

using namespace rstd;
using rstd::async::JoinError;

struct JoinHandleFactory;

class JoinCancellation {
    enum class Tag
    {
        Task,
        Blocking,
    };

    using Storage = Choice<choice_case<Tag::Task, TaskRef>,
                           choice_case<Tag::Blocking, rstd::async::BlockingJobCancellation>>;

    Storage m_storage;

    explicit JoinCancellation(Storage storage) noexcept: m_storage(rstd::move(storage)) {}

public:
    static auto task(TaskRef task) noexcept -> JoinCancellation {
        return JoinCancellation { Storage::with<Tag::Task>(rstd::move(task)) };
    }

    static auto blocking(rstd::async::BlockingJobCancellation cancellation) noexcept
        -> JoinCancellation {
        return JoinCancellation { Storage::with<Tag::Blocking>(rstd::move(cancellation)) };
    }

    auto clone() const noexcept(noexcept(m_storage.as<Tag::Blocking>().clone()))
        -> JoinCancellation {
        if (m_storage.is<Tag::Task>()) {
            return task(m_storage.as<Tag::Task>().clone());
        }
        return blocking(m_storage.as<Tag::Blocking>().clone());
    }

    auto abort() const -> bool {
        if (m_storage.is<Tag::Task>()) {
            m_storage.as<Tag::Task>().abort();
            return true;
        }
        return m_storage.as<Tag::Blocking>().cancel();
    }
};

template<typename T>
struct JoinState {
    using Stored = mtp::void_empty_t<T>;
    using Output = Result<Stored, JoinError>;

    struct Fields {
        TerminalCell<Output>     terminal;
        Option<task::Waker>      waker;
        Option<JoinCancellation> cancellation;
    };

#if LITO_FEAT_ASYNC_DEBUG
    rstd::async::debug::Recorder diagnostic;
#endif
    sync::Mutex<Fields> fields;
    sync::Condvar       ready_cvar;

#if LITO_FEAT_ASYNC_DEBUG
    static constexpr bool publish_nothrow = false;
#else
    static constexpr bool publish_nothrow =
        noexcept(mtp::declval<const sync::Mutex<Fields>&>().lock()) &&
        noexcept(mtp::declval<TerminalCell<Output>&>().publish(mtp::declval<Output>()));
#endif

    JoinState() noexcept(
#if LITO_FEAT_ASYNC_DEBUG
        noexcept(rstd::async::debug::Recorder {}) &&
#endif
        noexcept(sync::Mutex<Fields>(Fields {})) && noexcept(sync::Condvar::make()))
        : fields(Fields {}), ready_cvar(sync::Condvar::make()) {
    }

    void set_task(TaskRef task) const noexcept(noexcept(fields.lock())) {
        set_cancellation(JoinCancellation::task(rstd::move(task)));
    }

    void set_blocking(rstd::async::BlockingJobCancellation cancellation) const
        noexcept(noexcept(fields.lock())) {
        set_cancellation(JoinCancellation::blocking(rstd::move(cancellation)));
    }

    void set_cancellation(JoinCancellation cancellation) const noexcept(noexcept(fields.lock())) {
        auto f = fields.lock().unwrap_unchecked();
        if (f->terminal.is_pending()) {
            f->cancellation = Some(rstd::move(cancellation));
        }
    }

    auto complete_value(Stored in) const
        noexcept(publish_nothrow && noexcept(Output { Ok(rstd::move(in)) }))
            -> Option<task::Waker> {
        auto waker = Option<task::Waker> {};
        {
            auto f = fields.lock().unwrap_unchecked();
            if (! f->terminal.publish(Output { Ok(rstd::move(in)) })) {
                return None();
            }
#if LITO_FEAT_ASYNC_DEBUG
            diagnostic.outcome(rstd::async::debug::Outcome::Success);
            diagnostic.state(rstd::async::debug::State::Published, true);
#endif
            f->cancellation = None<JoinCancellation>();
            waker           = f->waker.take();
        }
        ready_cvar.notify_all();
        return waker;
    }

    auto complete_abort() const noexcept(publish_nothrow) -> Option<task::Waker> {
        auto waker = Option<task::Waker> {};
        {
            auto f = fields.lock().unwrap_unchecked();
            if (! f->terminal.publish(Output { Err(JoinError {}) })) {
                return None();
            }
#if LITO_FEAT_ASYNC_DEBUG
            diagnostic.outcome(rstd::async::debug::Outcome::Aborted);
            diagnostic.state(rstd::async::debug::State::Published, true);
#endif
            f->cancellation = None<JoinCancellation>();
            waker           = f->waker.take();
        }
        ready_cvar.notify_all();
        return waker;
    }

    auto poll(task::Context& cx) const -> task::Poll<Output> {
        Option<task::Waker> discarded;
        auto                f = fields.lock().unwrap_unchecked();
        if (f->terminal.is_ready()) {
            return task::Poll<Output>::Ready(f->terminal.take());
        }
        if (f->terminal.is_consumed()) {
            rstd::panic { "JoinHandle polled after completion" };
        }
        if (f->terminal.is_closed()) {
            rstd::panic { "JoinHandle polled after close" };
        }
        discarded = register_terminal_waker(f->waker, cx.waker());
        return task::Poll<Output>::Pending();
    }

    auto is_ready() const noexcept(noexcept(fields.lock())) -> bool {
        auto f = fields.lock().unwrap_unchecked();
        return f->terminal.is_terminal();
    }

    auto wait() const -> Output {
        auto f = fields.lock().unwrap_unchecked();
        ready_cvar.wait_while(f, [](Fields const& state) {
            return state.terminal.is_pending();
        });
        if (f->terminal.is_consumed()) {
            rstd::panic { "JoinHandle waited after completion" };
        }
        if (f->terminal.is_closed()) {
            rstd::panic { "JoinHandle waited after close" };
        }
        return f->terminal.take();
    }

    void abort_task() const {
#if LITO_FEAT_ASYNC_DEBUG
        diagnostic.cancel();
#endif
        auto cancellation = Option<JoinCancellation> {};
        {
            auto f = fields.lock().unwrap_unchecked();
            if (f->cancellation.is_some()) {
                cancellation = Some(f->cancellation->clone());
            }
        }
        if (cancellation.is_some()) {
            [[maybe_unused]]
            auto accepted = cancellation->abort();
#if LITO_FEAT_ASYNC_DEBUG
            if (! accepted) diagnostic.cancel_rejected();
#endif
        }
    }
};

export template struct JoinState<void>;

template<typename T>
class JoinStateOwner {
    Option<sync::Arc<JoinState<T>>> m_owned;
    JoinState<T>*                   m_state { nullptr };

    JoinStateOwner(Option<sync::Arc<JoinState<T>>> owned, JoinState<T>* state) noexcept
        : m_owned(rstd::move(owned)), m_state(state) {}

public:
    JoinStateOwner(const JoinStateOwner&)                        = delete;
    auto operator=(const JoinStateOwner&) -> JoinStateOwner&     = delete;
    JoinStateOwner(JoinStateOwner&&) noexcept                    = default;
    auto operator=(JoinStateOwner&&) noexcept -> JoinStateOwner& = default;

    static auto owned(sync::Arc<JoinState<T>> state) noexcept -> JoinStateOwner {
        auto* ptr = state.as_ptr().as_raw_ptr();
        return JoinStateOwner { Some(rstd::move(state)), ptr };
    }

    static auto borrowed(JoinState<T>& state) noexcept -> JoinStateOwner {
        return JoinStateOwner { None(), rstd::addressof(state) };
    }

    auto operator->() const noexcept -> JoinState<T>* { return m_state; }
};

template<typename T>
auto spawn_driver_on(const RuntimeInner&               runtime,
                     rstd::async::RuntimeCoroDriver<T> driver,
                     TaskCreationInfo                  creation) -> rstd::async::JoinHandle<T>;

template<typename F>
inline constexpr bool blocking_function_nothrow =
    noexcept(mtp::declval<F&>()()) &&
    mtp::same_as<decltype(mtp::declval<F&>()()), mtp::invoke_result_t<F>>;

template<typename F>
auto invoke_blocking_function(F& function) noexcept(blocking_function_nothrow<F>)
    -> mtp::void_empty_t<mtp::invoke_result_t<F>> {
    if constexpr (mtp::is_void<mtp::invoke_result_t<F>>) {
        function();
        return empty {};
    } else {
        return function();
    }
}

template<typename F>
auto spawn_blocking_on(const RuntimeInner& runtime, F&& function, TaskCreationInfo creation)
    -> io::Result<rstd::async::JoinHandle<mtp::invoke_result_t<F>>>;
#if LITO_FEAT_ASYNC_DEBUG

using namespace rstd::literals;
#endif

namespace rstd::async
{

export template<typename T>
class JoinHandle {
    sync::Arc<JoinState<T>> state;
#if LITO_FEAT_ASYNC_DEBUG
    debug::WaitGuard debug_wait_;
#endif

    explicit JoinHandle(sync::Arc<JoinState<T>> state)
#if LITO_FEAT_ASYNC_DEBUG
        noexcept(noexcept(debug::WaitGuard {}))
#else
        noexcept
#endif
        : state(rstd::move(state)) {
    }

    friend struct ::JoinHandleFactory;
    friend class Runtime;

    auto blocking_wait() -> Result<mtp::void_empty_t<T>, JoinError> { return state->wait(); }

public:
    using Output = Result<mtp::void_empty_t<T>, JoinError>;

    JoinHandle(const JoinHandle&)                        = delete;
    JoinHandle& operator=(const JoinHandle&)             = delete;
    JoinHandle(JoinHandle&&) noexcept                    = default;
    auto operator=(JoinHandle&&) noexcept -> JoinHandle& = default;
    ~JoinHandle()                                        = default;

#if LITO_FEAT_ASYNC_DEBUG
    auto debug_id() const -> Option<debug::Id> {
        return state->diagnostic.id() ? Some(state->diagnostic.id()) : None();
    }

#endif
    void abort() const { state->abort_task(); }

    auto is_finished() const -> bool { return state->is_ready(); }

    auto poll(mut_ref<JoinHandle> self, task::Context& cx) -> task::Poll<Output> {
        auto out = self->state->poll(cx);
#if LITO_FEAT_ASYNC_DEBUG
        if (out.is_pending())
            self->debug_wait_.begin("join"_str, self->state->diagnostic.target_id(), {});
        else
            self->debug_wait_.reset();
#endif
        return out;
    }
};

export template class JoinHandle<void>;

export template<typename T>
class AbortOnDropHandle {
    Option<JoinHandle<T>> handle_;

    void abort_owned() const {
        if (handle_.is_some()) handle_->abort();
    }

public:
    using Output = typename JoinHandle<T>::Output;

    explicit AbortOnDropHandle(JoinHandle<T> handle): handle_(Some(rstd::move(handle))) {}

    AbortOnDropHandle(const AbortOnDropHandle&)            = delete;
    AbortOnDropHandle& operator=(const AbortOnDropHandle&) = delete;
    AbortOnDropHandle(AbortOnDropHandle&& other) noexcept: handle_(other.handle_.take()) {}

    auto operator=(AbortOnDropHandle&& other) noexcept -> AbortOnDropHandle& {
        if (this != &other) {
            abort_owned();
            handle_ = other.handle_.take();
        }
        return *this;
    }

    ~AbortOnDropHandle() { abort_owned(); }

    void abort() const { handle_->abort(); }

    auto is_finished() const -> bool { return handle_->is_finished(); }

    auto detach() && -> JoinHandle<T> { return rstd::move(handle_.take()).unwrap_unchecked(); }

    auto poll(mut_ref<AbortOnDropHandle> self, task::Context& cx) -> task::Poll<Output> {
        return future::poll(*self->handle_, cx);
    }
};

} // namespace rstd::async

struct JoinHandleFactory {
    template<typename T>
    static auto make(sync::Arc<JoinState<T>> state) noexcept(noexcept(rstd::async::JoinHandle<T> {
        rstd::move(state) })) -> rstd::async::JoinHandle<T> {
        return rstd::async::JoinHandle<T> { rstd::move(state) };
    }
};

struct EmptyTaskFactory {
    void release() noexcept {}
};

template<typename F>
class TaskFactory {
    Option<F> m_function;

public:
    explicit TaskFactory(F function) noexcept(noexcept(Option<F>(Some(rstd::move(function)))))
        : m_function(Some(rstd::move(function))) {}
    auto make() noexcept(noexcept((*m_function)())) -> decltype(auto) { return (*m_function)(); }
    void release() { m_function = None(); }
};

struct DriverTaskBase : TaskStateBase {
    using TaskStateBase::TaskStateBase;

    auto submit_facility(FacilityTicket ticket, FacilityRequest request)
        -> FacilitySubmitResult override {
        auto token = ticket.into_execution_token();
        if (request.progress() != FacilityProgress::ExternallyDriven ||
            request.effect() != FacilityEffect::ExecuteTaskSegment) {
            auto task = token.access_task();
            if (task.is_some()) {
                (*task)->cancel_facility_handoff(rstd::move(token));
            }
            return FacilitySubmitResult::Unsupported;
        }

        auto endpoint = request.take_endpoint();
        auto job      = rstd::async::FacilityJob { rstd::move(token) };
        switch (endpoint.submit(rstd::move(job))) {
        case rstd::async::FacilityEndpointSubmitResult::Accepted:
            return FacilitySubmitResult::Accepted;
        case rstd::async::FacilityEndpointSubmitResult::Rejected:
            return FacilitySubmitResult::Rejected;
        case rstd::async::FacilityEndpointSubmitResult::Unsupported:
            return FacilitySubmitResult::Unsupported;
        }
        rstd::unreachable();
    }

    void execute_segment(const RuntimeInner&      rt,
                         FacilityExecutionLease&& lease,
                         async::BorrowedCoroFrame frame) {
        auto& self = lease.task();

        auto scope  = RuntimeScope { rt };
        auto domain = ExecutionDomainScope { rstd::async::ExecutionDomainKind::ExternalExecutor };
        auto waker  = make_task_waker(self);
        auto cx     = task::Context { waker };
#if LITO_FEAT_ASYNC_DEBUG
        auto debug_scope = rstd::async::debug::Scope { diagnostic };
#endif
        auto out = frame.resume(
            cx, async::AwaitMode::Native, async::ExecutionDomainKind::ExternalExecutor);
        auto outcome = out.is_submit_facility()
                           ? TaskPollAction::submit_facility(out.take_endpoint())
                           : TaskPollAction::none();
        auto action  = end_facility_execution(rstd::move(lease), rstd::move(outcome));
        apply(rstd::move(action));
    }
};

template<typename T, typename Factory = EmptyTaskFactory>
struct DriverTaskState : DriverTaskBase {
    using Stored = mtp::void_empty_t<T>;

    [[no_unique_address]]
    Factory                           factory;
    rstd::async::RuntimeCoroDriver<T> driver;
    JoinStateOwner<T>                 join;
    Option<Stored>                    ready;

    DriverTaskState(TaskRefControl&                   ref_control,
                    sync::Weak<RuntimeInner>          runtime,
                    rstd::async::RuntimeCoroDriver<T> driver,
                    JoinStateOwner<T>                 join,
                    TaskCreationInfo creation = {}) noexcept(nothrow_task_init &&
                                                             noexcept(Factory()) &&
                                                             noexcept(Option<Stored> {}))
        : DriverTaskBase(ref_control, rstd::move(runtime), creation),
          factory(),
          driver(rstd::move(driver)),
          join(rstd::move(join)) {
#if LITO_FEAT_ASYNC_DEBUG
        this->join->diagnostic = diagnostic;
#endif
    }

    DriverTaskState(
        TaskRefControl&          ref_control,
        sync::Weak<RuntimeInner> runtime,
        Factory                  task_factory,
        JoinStateOwner<T>        join,
        TaskCreationInfo creation = {}) noexcept(nothrow_task_init &&
                                                 noexcept(Factory(rstd::move(task_factory))) &&
                                                 noexcept(Option<Stored> {}) &&
                                                 noexcept(rstd::async::make_runtime_driver(
                                                     rstd::async::into_coro(
                                                         mtp::declval<Factory&>().make()))))
        : DriverTaskBase(ref_control, rstd::move(runtime), creation),
          factory(rstd::move(task_factory)),
          driver(rstd::async::make_runtime_driver(rstd::async::into_coro(this->factory.make()))),
          join(rstd::move(join)) {
#if LITO_FEAT_ASYNC_DEBUG
        this->join->diagnostic = diagnostic;
#endif
    }

    auto poll(TaskRef&, task::Context& cx) -> TaskPollAction override {
        if (auto event = take_completion_event(); event.is_some()) {
            auto completion = rstd::move(event).unwrap_unchecked();
            if (! driver.complete_facility(completion)) {
                rstd::panic { "async facility event has no matching await operation" };
            }
        }
        auto out = driver.drive(cx);
        if (out.is_suspended()) {
            return TaskPollAction::none();
        }
        if (out.is_submit_completion()) {
            return TaskPollAction::submit_completion(FacilityId { out.facility_id() });
        }
        if (out.is_submit_facility()) {
            return TaskPollAction::submit_facility(out.take_endpoint());
        }
        if (out.is_return_to_owner()) {
            rstd::panic { "runtime coroutine returned to its current owner" };
        }
        if (! out.is_final_suspended()) {
            rstd::panic { "runtime coroutine driver returned an invalid action" };
        }

        if constexpr (mtp::is_void<T>) {
            driver.take_result();
            ready = Some(empty {});
        } else {
            ready = Some(driver.take_result());
        }
        return TaskPollAction::complete();
    }

    void complete_value() override {
        if (ready.is_none()) {
            rstd::panic { "async coroutine task completed without a value" };
        }
        driver.release_frame();
        factory.release();
#if LITO_FEAT_ASYNC_DEBUG
        diagnostic.state(rstd::async::debug::State::Cleaned);
#endif
        auto join_waker = join->complete_value(rstd::move(ready).unwrap_unchecked());
        if (join_waker.is_some()) {
            rstd::move(*join_waker).wake();
        }
    }

    void complete_abort() override {
        driver.release_frame();
        factory.release();
#if LITO_FEAT_ASYNC_DEBUG
        diagnostic.state(rstd::async::debug::State::Cleaned);
#endif
        auto join_waker = join->complete_abort();
        if (join_waker.is_some()) {
            rstd::move(*join_waker).wake();
        }
    }

    auto submit_completion_facility(FacilityCompletionToken token)
        -> FacilityCompletionSubmitResult override {
        return driver.submit_completion(rstd::move(token));
    }

    void run_facility_execution(FacilityExecutionToken token, TaskAccess access) override {
        auto rt = runtime.upgrade();
        if (! rt) {
            return;
        }
        auto acquired = begin_facility_execution(rstd::move(token), rstd::move(access));
        if (acquired.is_none()) {
            return;
        }
        auto lease = rstd::move(acquired).unwrap_unchecked();
        execute_segment(*rt.as_ptr(), rstd::move(lease), driver.borrow_frame());
    }
};

template<typename State>
class HeapTaskStorage {
    static void destroy(voidp owner) {
        [[unsafe]] { ::alloc::raw_delete(static_cast<HeapTaskStorage*>(owner)); }
    }

    TaskRefControl control;
    State          state;

public:
    template<typename... Args>
    explicit HeapTaskStorage(Args&&... args) noexcept(noexcept(State(control,
                                                                     rstd::forward<Args>(args)...)))
        : control(this, &destroy), state(control, rstd::forward<Args>(args)...) {}

    auto into_task() noexcept -> TaskRef { return TaskRef::adopt(rstd::addressof(control)); }
};

template<typename State>
class ScopedTaskStorage {
    TaskRefControl* control;
    TaskRef         owner;
    State           state;

    auto task_control() noexcept -> TaskRefControl& {
        [[unsafe]] { return *control; }
    }

public:
    template<typename... Args>
    explicit ScopedTaskStorage(Args&&... args)
        : control(TaskRefControl::make_scoped()),
          owner(TaskRef::adopt(control)),
          state(task_control(), rstd::forward<Args>(args)...) {}

    ScopedTaskStorage(const ScopedTaskStorage&)                    = delete;
    auto operator=(const ScopedTaskStorage&) -> ScopedTaskStorage& = delete;
    ScopedTaskStorage(ScopedTaskStorage&&)                         = delete;
    auto operator=(ScopedTaskStorage&&) -> ScopedTaskStorage&      = delete;

    ~ScopedTaskStorage() { task_control().detach(); }

    auto task() const -> TaskRef { return owner.clone(); }
    void spawn(const RuntimeInner& runtime) { runtime.spawn(owner.clone()); }
};

template<typename T>
auto spawn_driver_on(const RuntimeInner&               runtime,
                     rstd::async::RuntimeCoroDriver<T> driver,
                     TaskCreationInfo                  creation) -> rstd::async::JoinHandle<T> {
    auto join    = sync::Arc<JoinState<T>>::make();
    auto storage = ::alloc::raw_new<HeapTaskStorage<DriverTaskState<T>>>(
        runtime.weak(), rstd::move(driver), JoinStateOwner<T>::owned(join.clone()), creation);
    auto task = storage->into_task();
    join->set_task(task.clone());
    runtime.spawn(rstd::move(task));

    return JoinHandleFactory::make<T>(rstd::move(join));
}

template<typename F>
    requires rstd::async::AwaitableInput<mtp::invoke_result_t<mtp::rm_cvf<F>&>>
auto spawn_factory_on(const RuntimeInner& runtime, F&& function, TaskCreationInfo creation)
    -> rstd::async::JoinHandle<rstd::async::await_output_t<mtp::invoke_result_t<mtp::rm_cvf<F>&>>> {
    using Output  = rstd::async::await_output_t<mtp::invoke_result_t<mtp::rm_cvf<F>&>>;
    using Factory = TaskFactory<mtp::rm_cvf<F>>;
    auto join     = sync::Arc<JoinState<Output>>::make();
    auto scope    = rstd::async::FrameAllocatorScope { runtime.frame_allocator() };
    auto storage  = ::alloc::raw_new<HeapTaskStorage<DriverTaskState<Output, Factory>>>(
        runtime.weak(),
        Factory { rstd::forward<F>(function) },
        JoinStateOwner<Output>::owned(join.clone()),
        creation);
    auto task = storage->into_task();
    join->set_task(task.clone());
    runtime.spawn(rstd::move(task));
    return JoinHandleFactory::make<Output>(rstd::move(join));
}

template<typename Output>
auto abort_blocking_job(const sync::Arc<JoinState<Output>>& join) -> Option<task::Waker> {
#if LITO_FEAT_ASYNC_DEBUG
    join->diagnostic.cancel();
    join->diagnostic.state(rstd::async::debug::State::Terminal);
    join->diagnostic.state(rstd::async::debug::State::Cleaned);
#endif
    return join->complete_abort();
}

template<typename Output>
auto submit_blocking_dispatch(const RuntimeInner&               runtime,
                              sync::Arc<JoinState<Output>>      join,
                              rstd::async::blocking_pool::JobFn dispatch)
    -> io::Result<rstd::async::JoinHandle<Output>> {
    auto submitted = runtime.submit_blocking(rstd::move(dispatch));
    if (submitted.is_err()) {
#if LITO_FEAT_ASYNC_DEBUG
        join->diagnostic.state(rstd::async::debug::State::Cancelled, true);
#endif
        return Err(rstd::move(submitted).unwrap_err_unchecked());
    }
    join->set_blocking(rstd::move(submitted).unwrap_unchecked());
    return Ok(JoinHandleFactory::make<Output>(rstd::move(join)));
}
template<typename F>
auto blocking_dispatch(const sync::Arc<JoinState<mtp::invoke_result_t<F>>>& join, F&& function)
    -> rstd::async::blocking_pool::JobFn {
    return rstd::async::blocking_pool::JobFn::make(
        [join = join.clone(), function = Some(mtp::rm_cvf<F>(rstd::forward<F>(function)))](
            rstd::async::blocking_pool::JobAction action) mutable {
            if (action == rstd::async::blocking_pool::JobAction::Cancel) {
                function = None<mtp::rm_cvf<F>>();
                return abort_blocking_job(join);
            }
#if LITO_FEAT_ASYNC_DEBUG
            auto debug_scope = rstd::async::debug::Scope { join->diagnostic };
            join->diagnostic.state(rstd::async::debug::State::Running);
#endif
            // Join completion must follow destruction of the job's captured inputs.
            auto result = invoke_blocking_function(*function);
            function    = None<mtp::rm_cvf<F>>();
#if LITO_FEAT_ASYNC_DEBUG
            join->diagnostic.state(rstd::async::debug::State::Terminal);
            join->diagnostic.state(rstd::async::debug::State::Cleaned);
#endif
            auto waker = join->complete_value(rstd::move(result));
#if LITO_FEAT_ASYNC_DEBUG
            // Keep the diagnostic scope active while running the wake callback.
            rstd::async::blocking_pool::wake_joiner(rstd::move(waker));
            return None<task::Waker>();
#else
            return waker;
#endif
        });
}

template<typename F>
auto spawn_blocking_on(const RuntimeInner&               runtime,
                       F&&                               function,
                       [[maybe_unused]] TaskCreationInfo creation)
    -> io::Result<rstd::async::JoinHandle<mtp::invoke_result_t<F>>> {
    using Output = mtp::invoke_result_t<F>;
    auto join    = sync::Arc<JoinState<Output>>::make();
#if LITO_FEAT_ASYNC_DEBUG
    auto parent = rstd::async::debug::current();
    join.get_mut().unwrap()->diagnostic =
        (parent.same_store(runtime.diagnostic) ? parent : runtime.diagnostic.without_parent())
            .child(rstd::async::debug::Kind::BlockingJob, creation.diagnostic);
    join->diagnostic.state(rstd::async::debug::State::Queued);
#endif
    auto dispatch = blocking_dispatch(join, rstd::forward<F>(function));
    return submit_blocking_dispatch(runtime, rstd::move(join), rstd::move(dispatch));
}

namespace rstd::async
{

export template<AwaitableInput A>
auto spawn(A awaitable
#if LITO_FEAT_ASYNC_DEBUG
           ,
           debug::TaskInfo info     = {},
           source_location location = source_location::current()
#endif
               ) -> JoinHandle<await_output_t<A>> {
    auto* runtime = CURRENT_RUNTIME;
    if (runtime == nullptr) {
        rstd::panic { "spawn called without an async runtime" };
    }
    auto creation = TaskCreationInfo {};
#if LITO_FEAT_ASYNC_DEBUG
    creation = TaskCreationInfo { info, location };
#endif
    auto driver = make_runtime_driver(into_coro(rstd::move(awaitable)));
    return spawn_driver_on(*runtime, rstd::move(driver), creation);
}

export template<AwaitableInput A>
auto spawn_local(A awaitable
#if LITO_FEAT_ASYNC_DEBUG
                 ,
                 debug::TaskInfo info     = {},
                 source_location location = source_location::current()
#endif
                     ) -> JoinHandle<await_output_t<A>> {
    auto* runtime = CURRENT_RUNTIME;
    if (runtime == nullptr) {
        rstd::panic { "spawn_local called without an async runtime" };
    }
    if (runtime->is_thread_pool()) {
        rstd::panic { "spawn_local is only supported by current-thread runtime" };
    }
    auto creation = TaskCreationInfo {};
#if LITO_FEAT_ASYNC_DEBUG
    creation = TaskCreationInfo { info, location };
#endif
    auto driver = make_runtime_driver(into_coro(rstd::move(awaitable)));
    return spawn_driver_on(*runtime, rstd::move(driver), creation);
}

/// Keeps the callable at a stable address until its coroutine frame is destroyed.
/// Returned values and detached work must not outlive references to the callable.
export template<typename F>
    requires AwaitableInput<mtp::invoke_result_t<mtp::rm_cvf<F>&>>
auto spawn_with(F&& function [[safety::retains]]
#if LITO_FEAT_ASYNC_DEBUG
                ,
                debug::TaskInfo info     = {},
                source_location location = source_location::current()
#endif
                    ) -> JoinHandle<await_output_t<mtp::invoke_result_t<mtp::rm_cvf<F>&>>> {
    auto* runtime = CURRENT_RUNTIME;
    if (runtime == nullptr) rstd::panic { "spawn_with called without an async runtime" };
    auto creation = TaskCreationInfo {};
#if LITO_FEAT_ASYNC_DEBUG
    creation = TaskCreationInfo { info, location };
#endif
    return ::spawn_factory_on(*runtime, rstd::forward<F>(function), creation);
}

/// Keeps the callable at a stable address until its coroutine frame is destroyed.
/// Returned values and detached work must not outlive references to the callable.
export template<typename F>
    requires AwaitableInput<mtp::invoke_result_t<mtp::rm_cvf<F>&>>
auto spawn_local_with(F&& function [[safety::retains]]
#if LITO_FEAT_ASYNC_DEBUG
                      ,
                      debug::TaskInfo info     = {},
                      source_location location = source_location::current()
#endif
                          ) -> JoinHandle<await_output_t<mtp::invoke_result_t<mtp::rm_cvf<F>&>>> {
    auto* runtime = CURRENT_RUNTIME;
    if (runtime == nullptr) rstd::panic { "spawn_local_with called without an async runtime" };
    if (runtime->is_thread_pool()) {
        rstd::panic { "spawn_local_with is only supported by current-thread runtime" };
    }
    auto creation = TaskCreationInfo {};
#if LITO_FEAT_ASYNC_DEBUG
    creation = TaskCreationInfo { info, location };
#endif
    return ::spawn_factory_on(*runtime, rstd::forward<F>(function), creation);
}

export template<typename F>
auto spawn_blocking(F&& function [[safety::retains]]
#if LITO_FEAT_ASYNC_DEBUG
                    ,
                    debug::TaskInfo info     = {},
                    source_location location = source_location::current()
#endif
                        ) -> io::Result<JoinHandle<mtp::invoke_result_t<F>>> {
    auto* runtime = CURRENT_RUNTIME;
    if (runtime == nullptr) {
        rstd::panic { "spawn_blocking called without an async runtime" };
    }
    auto creation = TaskCreationInfo {};
#if LITO_FEAT_ASYNC_DEBUG
    creation = TaskCreationInfo { info, location };
#endif
    return ::spawn_blocking_on(*runtime, rstd::forward<F>(function), creation);
}

} // namespace rstd::async
