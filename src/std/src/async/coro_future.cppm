export module rstd:async.coro_future;
export import :async.task;
import :async.coro_driver;
import :async.frame_allocator;
import :async.runtime_driver;
import :async.runtime_core;
import :async.facility;
import :async.atomic_waker;
import :sync;

import rstd.alloc;

using namespace rstd;

namespace rstd::async
{

template<typename T>
auto finish_coro_future(RuntimeCoroDriver<T>& driver) -> task::Poll<T> {
    if constexpr (mtp::is_void<T>) {
        driver.take_result();
        driver.release_frame();
        return task::Poll<void>::Ready();
    } else {
        auto result = driver.take_result();
        driver.release_frame();
        return task::Poll<T>::Ready(rstd::move(result));
    }
}

struct CoroFutureSubmission {
    Option<FacilityEndpoint> endpoint;
    usize                    generation {};
};

class CoroFutureControl {
    usize generation_ {};
    bool  queued_ {};
    bool  closed_ {};

public:
    auto queue() noexcept(! panic_::can_unwind) -> usize {
        queued_ = true;
        return ++generation_;
    }
    auto claim(usize generation) noexcept -> bool {
        if (closed_ || ! queued_ || generation_ != generation) return false;
        queued_ = false;
        return true;
    }
    auto can_poll() const noexcept(! panic_::can_unwind) -> bool {
        if (closed_) rstd::panic { "CoroFuture polled after completion" };
        return ! queued_;
    }
    void close() noexcept {
        closed_ = true;
        queued_ = false;
    }
    auto drive(BorrowedCoroFrame     frame,
               task::Context&        cx,
               ExecutionDomainKind   segment,
               CoroFutureSubmission& next) -> bool {
        auto action = frame.resume(cx, AwaitMode::FuturePoll, segment);
        if (action.is_final_suspended()) return true;
        if (action.is_submit_facility()) {
            next.generation = queue();
            next.endpoint   = Some(action.take_endpoint());
        } else if (segment != ExecutionDomainKind::ExternalExecutor && ! action.is_suspended()) {
            rstd::panic { "CoroFuture await operation has no poll path" };
        }
        return false;
    }
};

template<typename T>
class CoroFutureState {
    using Stored = mtp::void_empty_t<T>;
    struct Fields {
        Option<RuntimeCoroDriver<T>> driver;
        Option<Stored>               result;
        Option<FrameAllocatorRef>    frame_allocator;
        CoroFutureControl            control;
        explicit Fields(RuntimeCoroDriver<T>      value,
                        Option<FrameAllocatorRef> allocator) noexcept(noexcept(Option<Stored> {}))
            : driver(Some(rstd::move(value))), frame_allocator(rstd::move(allocator)) {}
    };
    sync::Mutex<Fields> fields_;
    mutable AtomicWaker waker_;

    struct Job {
        sync::Arc<CoroFutureState> state;
        usize                      generation;
        static void                run(voidp data) {
            [[unsafe]] {
                auto& job = *static_cast<Job*>(data);
                job.state->run(job.state, job.generation);
            }
        }
        static void cancel(voidp data) {
            [[unsafe]] {
                auto& job = *static_cast<Job*>(data);
                job.state->cancel(job.generation);
            }
        }
        static void drop(voidp data) {
            [[unsafe]] { ::alloc::raw_delete(static_cast<Job*>(data)); }
        }
    };

    static void
    submit(const sync::Arc<CoroFutureState>& state, FacilityEndpoint endpoint, usize generation) {
        static const RawFacilityJobVTable vtable { Job::run, Job::cancel, Job::drop };
        auto*                             job = ::alloc::raw_new<Job>(state.clone(), generation);
        [[unsafe]] {
            (void)endpoint.submit(FacilityJob::from_raw(RawFacilityJob { job, &vtable }));
        }
    }

    static void finish(Fields& fields, Option<Stored>& output) noexcept(
        noexcept(fields.driver->take_result()) && noexcept(output = Some(mtp::declval<Stored>())) &&
        noexcept(fields.driver = None())) {
        if constexpr (mtp::is_void<T>) {
            fields.driver->take_result();
            output = Some(empty {});
        } else {
            output = Some(fields.driver->take_result());
        }
        fields.driver = None();
    }

    void run(const sync::Arc<CoroFutureState>& self, usize generation) const {
        CoroFutureSubmission      next;
        Option<FrameAllocatorRef> submit_allocator;
        {
            auto fields = fields_.lock().unwrap_unchecked();
            if (! fields->control.claim(generation)) return;
            auto allocator_scope = FrameAllocatorScope { fields->frame_allocator };
            auto scope           = ExecutionDomainScope { ExecutionDomainKind::ExternalExecutor };
            auto cx              = task::Context { task::Waker::noop() };
            if (fields->control.drive(fields->driver->borrow_frame(),
                                      cx,
                                      ExecutionDomainKind::ExternalExecutor,
                                      next))
                finish(*fields, fields->result);
            if (next.endpoint) submit_allocator = current_frame_allocator();
        }
        if (next.endpoint) {
            auto allocator_scope = FrameAllocatorScope { submit_allocator };
            submit(self, next.endpoint.take().unwrap_unchecked(), next.generation);
        } else {
            waker_.wake();
        }
    }

    void cancel(usize generation) const {
        {
            auto fields = fields_.lock().unwrap_unchecked();
            if (! fields->control.claim(generation)) return;
        }
        waker_.wake();
    }

public:
    explicit CoroFutureState(
        RuntimeCoroDriver<T> driver,
        Option<FrameAllocatorRef>
            frame_allocator) noexcept(noexcept(sync::Mutex<Fields>(rstd::move(driver),
                                                                   rstd::move(frame_allocator))) &&
                                      noexcept(AtomicWaker {}))
        : fields_(rstd::move(driver), rstd::move(frame_allocator)) {}

    void handoff(const sync::Arc<CoroFutureState>& self,
                 FacilityEndpoint                  endpoint,
                 const task::Waker&                waker) const {
        usize generation {};
        waker_.register_waker(waker);
        {
            auto fields = fields_.lock().unwrap_unchecked();
            generation  = fields->control.queue();
        }
        submit(self, rstd::move(endpoint), generation);
    }

    auto poll(const sync::Arc<CoroFutureState>& self, task::Context& cx) const -> task::Poll<T> {
        CoroFutureSubmission next;
        Option<Stored>       completed;
        waker_.register_context(cx);
        auto locked = fields_.try_lock();
        if (locked.is_err()) return task::Poll<T>::Pending();
        {
            auto fields = rstd::move(locked).unwrap_unchecked();
            if (! fields->control.can_poll()) return task::Poll<T>::Pending();
            if (has_frame_allocator_scope()) fields->frame_allocator = current_frame_allocator();
            auto allocator_scope = FrameAllocatorScope { fields->frame_allocator };
            if (fields->result.is_some()) {
                fields->control.close();
                completed = fields->result.take();
            } else if (fields->control.drive(fields->driver->borrow_frame(),
                                             cx,
                                             ExecutionDomainKind::RuntimeWorker,
                                             next)) {
                finish(*fields, completed);
                fields->control.close();
            }
        }
        if (completed.is_some()) {
            waker_.clear();
            if constexpr (mtp::is_void<T>)
                return task::Poll<void>::Ready();
            else
                return task::Poll<T>::Ready(completed.take().unwrap_unchecked());
        }
        if (next.endpoint) submit(self, next.endpoint.take().unwrap_unchecked(), next.generation);
        return task::Poll<T>::Pending();
    }

    // Wait for an executing segment before releasing its frame and borrowed inputs.
    void close() const noexcept(noexcept(fields_.lock().unwrap_unchecked()) &&
                                noexcept(mtp::declval<Fields&>().driver = None()) &&
                                noexcept(mtp::declval<Fields&>().result = None())) {
        {
            auto fields = fields_.lock().unwrap_unchecked();
            fields->control.close();
            fields->driver = None();
            fields->result = None();
        }
        waker_.clear();
    }
};

/// Adapts a coroutine to Future while preserving operation ownership across polls.
export template<typename T>
class CoroFuture {
    Option<RuntimeCoroDriver<T>>          driver_;
    Option<sync::Arc<CoroFutureState<T>>> external_;
    Option<FrameAllocatorRef>             frame_allocator_;

    void close() noexcept(noexcept((*external_)->close()) && noexcept(external_ = None()) &&
                          noexcept(driver_ = None())) {
        if (external_.is_some()) (*external_)->close();
        external_ = None();
        driver_   = None();
    }

public:
    using Output = T;
    explicit CoroFuture(coro<T> value) noexcept
        : driver_(Some(make_runtime_driver(rstd::move(value)))),
          frame_allocator_(current_frame_allocator()) {}
    CoroFuture(const CoroFuture&)                    = delete;
    auto operator=(const CoroFuture&) -> CoroFuture& = delete;
    CoroFuture(CoroFuture&& other) noexcept
        : driver_(other.driver_.take()),
          external_(other.external_.take()),
          frame_allocator_(other.frame_allocator_.take()) {}
    auto operator=(CoroFuture&& other) noexcept -> CoroFuture& {
        if (this != &other) {
            close();
            driver_          = other.driver_.take();
            external_        = other.external_.take();
            frame_allocator_ = other.frame_allocator_.take();
        }
        return *this;
    }
    ~CoroFuture() { close(); }

    auto poll(mut_ref<CoroFuture> self, task::Context& cx) -> task::Poll<T> {
        if (has_frame_allocator_scope()) self->frame_allocator_ = current_frame_allocator();
        auto allocator_scope = FrameAllocatorScope { self->frame_allocator_ };
        if (self->external_.is_some()) return (*self->external_)->poll(*self->external_, cx);
        if (self->driver_.is_none()) rstd::panic { "CoroFuture polled after completion or move" };
        auto action = self->driver_->drive(cx, AwaitMode::FuturePoll);
        if (action.is_final_suspended()) {
            auto result   = finish_coro_future(*self->driver_);
            self->driver_ = None();
            return result;
        }
        if (action.is_submit_facility()) {
            self->external_ = Some(sync::Arc<CoroFutureState<T>>::make(
                self->driver_.take().unwrap_unchecked(), current_frame_allocator()));
            (*self->external_)->handoff(*self->external_, action.take_endpoint(), cx.waker());
        } else if (! action.is_suspended()) {
            rstd::panic { "CoroFuture await operation has no poll path" };
        }
        return task::Poll<T>::Pending();
    }
};

template<typename T>
auto coro<T>::into_future() noexcept -> Future {
    return CoroFuture<T>(rstd::move(*this));
}
inline auto coro<void>::into_future() noexcept -> Future {
    return CoroFuture<void>(rstd::move(*this));
}

/// Existing futures pass through; native awaitables use the coroutine driver's poll mode.
export template<AwaitableInput A>
auto into_future(A awaitable) {
    if constexpr (FutureInput<A>)
        return rstd::move(awaitable);
    else if constexpr (IntoFutureInput<A>)
        return as<IntoFuture>(awaitable).into_future();
    else
        return CoroFuture<await_output_t<A>>(into_coro(rstd::move(awaitable)));
}

} // namespace rstd::async
