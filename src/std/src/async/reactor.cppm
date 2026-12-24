export module rstd:async.reactor;
export import :async.forward;
export import :async.readiness;
export import rstd.io.error;
export import :time;
import :async.awaitable;
import :async.poll;
#if LITO_FEAT_ASYNC_DEBUG
import :async.debug.timer;
#endif
import :async.runtime_core;
import rstd.os.fd;
import :sync;
import rstd.alloc;

using namespace rstd;
using namespace rstd::literals;
using ::alloc::vec::Vec;

namespace rstd::async
{

export struct ReadyEvent {
    Ready m_ready {};
    usize m_tick {};

    constexpr auto ready() const noexcept -> Ready { return m_ready; }
    constexpr auto tick() const noexcept -> usize { return m_tick; }

    constexpr auto is_readable() const noexcept -> bool { return m_ready.is_readable(); }
    constexpr auto is_writable() const noexcept -> bool { return m_ready.is_writable(); }
    constexpr auto is_read_closed() const noexcept -> bool { return m_ready.is_read_closed(); }
    constexpr auto is_write_closed() const noexcept -> bool { return m_ready.is_write_closed(); }
    constexpr auto is_error() const noexcept -> bool { return m_ready.is_error(); }
};

inline constexpr rstd::uintptr_t READINESS_FACILITY_ID { ~rstd::uintptr_t(0) - rstd::uintptr_t(1) };

struct ReadinessFacilityWaiter {
    usize                   id;
    Interest                interest;
    FacilityCompletionToken token;

    ReadinessFacilityWaiter(usize id, Interest interest, FacilityCompletionToken token)
        : id(id), interest(interest), token(rstd::move(token)) {}
};

struct RegistrationFields {
    Ready                        ready {};
    usize                        tick { rstd::size_t(1) };
    Option<task::Waker>          read_waker {};
    Option<task::Waker>          write_waker {};
    usize                        read_waiter_id {};
    usize                        write_waiter_id {};
    usize                        next_waiter_id { rstd::size_t(1) };
    Option<WorkerHandle>         worker {};
    Option<RegistrationKey>      key {};
    Option<io::Error>            error {};
    Option<task::Waker>          deregister_waker {};
    Option<io::Error>            deregister_error {};
    bool                         closed { false };
    bool                         deregister_started { false };
    bool                         deregistered { false };
    Vec<ReadinessFacilityWaiter> facility_waiters;

    RegistrationFields(): facility_waiters(Vec<ReadinessFacilityWaiter>::make()) {}
};

struct RegistrationState {
    os::fd::RawFd                   fd;
    Option<os::fd::OwnedFd>         owned_fd;
    sync::Mutex<RegistrationFields> fields;

    explicit RegistrationState(os::fd::RawFd fd): fd(fd), fields(RegistrationFields {}) {}
    explicit RegistrationState(os::fd::OwnedFd descriptor)
        : fd(descriptor.as_raw_fd()),
          owned_fd(Some(rstd::move(descriptor))),
          fields(RegistrationFields {}) {}
};

struct TimerFields {
#if LITO_FEAT_ASYNC_DEBUG
    debug::TimerObservation observation;
#endif
    WorkerHandle        worker;
    TimerKey            key;
    Option<task::Waker> waker;
    Option<io::Error>   error {};
    bool                active { true };

    TimerFields(WorkerHandle worker, TimerKey key, task::Waker waker)
        : worker(rstd::move(worker)), key(key), waker(Some(rstd::move(waker))) {}

    ~TimerFields() { waker = None<task::Waker>(); }
};

struct TimerState {
    sync::Mutex<TimerFields> fields;

    TimerState(WorkerHandle worker, TimerKey key, task::Waker waker)
        : fields(rstd::move(worker), key, rstd::move(waker)) {}
};

using RegistrationArc = sync::Arc<RegistrationState>;
using TimerArc        = sync::Arc<TimerState>;

auto take_registration_error(const RegistrationArc& state) -> Option<io::Error> {
    if (! state) return None();
    return state->fields.lock().unwrap_unchecked()->error.take();
}

auto make_registration_owner(const RegistrationArc& state) -> PollEventOwner;
auto make_timer_owner(const TimerArc& state) -> PollEventOwner;

auto registration_interest(const RegistrationFields& fields) noexcept -> Interest {
    auto interest = Interest {};
    if (fields.read_waker.is_some()) interest = interest | Interest::readable();
    if (fields.write_waker.is_some()) interest = interest | Interest::writable();
    for (rstd::size_t i = 0; i < fields.facility_waiters.len().to_primitive(); ++i) {
        interest = interest | fields.facility_waiters[usize(i)].interest;
    }
    return interest;
}

struct RegistrationWakers {
    task::Waker read;
    task::Waker write;

    void wake() {
        rstd::move(write).wake();
        rstd::move(read).wake();
    }
};

void fail_registration(const RegistrationArc& state, io::Error error) {
    auto wakers = RegistrationWakers {};
    auto tokens = Vec<FacilityCompletionToken>::make();
    auto key    = RegistrationKey {};
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->closed) return;
        fields->closed = true;
        fields->error  = Some(rstd::move(error));
        if (fields->read_waker.is_some()) {
            wakers.read = fields->read_waker.take().unwrap_unchecked();
        }
        if (fields->write_waker.is_some()) {
            wakers.write = fields->write_waker.take().unwrap_unchecked();
        }
        fields->read_waiter_id  = usize();
        fields->write_waiter_id = usize();
        if (fields->key.is_some()) {
            key = *fields->key;
        }
        while (! fields->facility_waiters.is_empty()) {
            tokens.push(rstd::move(fields->facility_waiters.pop()).unwrap_unchecked().token);
        }
    }
    wakers.wake();
    while (! tokens.is_empty()) {
        auto token = rstd::move(tokens.pop()).unwrap_unchecked();
        (void)token.complete_poll(PollEventData::backend_error(
            key, io::Error::from_kind(io::ErrorKind { io::ErrorKind::NotConnected })));
    }
}

void finish_registration_deregister(const RegistrationArc& state, Option<io::Error> error) {
    auto waker = Option<task::Waker> {};
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->deregistered) return;
        fields->deregistered     = true;
        fields->deregister_error = rstd::move(error);
        waker                    = fields->deregister_waker.take();
    }
    if (waker.is_some()) {
        rstd::move(waker).unwrap_unchecked().wake();
    }
}

void begin_registration_deregister(const RegistrationArc& state) {
    auto wakers               = RegistrationWakers {};
    auto tokens               = Vec<FacilityCompletionToken>::make();
    auto worker               = Option<WorkerHandle> {};
    auto command              = Option<PollCommand> {};
    bool complete_immediately = false;
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (! fields->closed) {
            fields->closed = true;
            if (fields->read_waker.is_some()) {
                wakers.read = fields->read_waker.take().unwrap_unchecked();
            }
            if (fields->write_waker.is_some()) {
                wakers.write = fields->write_waker.take().unwrap_unchecked();
            }
            fields->read_waiter_id  = usize();
            fields->write_waiter_id = usize();
            while (! fields->facility_waiters.is_empty()) {
                tokens.push(rstd::move(fields->facility_waiters.pop()).unwrap_unchecked().token);
            }
        }

        if (! fields->deregister_started) {
            fields->deregister_started = true;
            if (fields->deregistered) {
                complete_immediately = false;
            } else if (fields->worker.is_some() && fields->key.is_some()) {
                worker  = Some(fields->worker->clone());
                command = Some(
                    PollCommand::deregister_source(*fields->key, make_registration_owner(state)));
            } else {
                complete_immediately = true;
            }
        }
    }

    if (command.is_some()) {
        auto submitted = worker->submit_poll(rstd::move(command).unwrap_unchecked());
        if (submitted.is_err()) {
            finish_registration_deregister(
                state, Some(io::Error::from_kind(io::ErrorKind { io::ErrorKind::NotConnected })));
        }
    } else if (complete_immediately) {
        finish_registration_deregister(state, None());
    }

    wakers.wake();
    while (! tokens.is_empty()) {
        auto token = rstd::move(tokens.pop()).unwrap_unchecked();
        (void)token.complete(FacilityEventKind::Canceled);
    }
}

auto submit_registration_command(const RegistrationArc& state,
                                 WorkerHandle&          worker,
                                 PollCommand            command) -> bool {
    auto submitted = worker.submit_poll(rstd::move(command));
    if (submitted.is_ok()) return true;
    fail_registration(state, io::Error::from_kind(io::ErrorKind { io::ErrorKind::NotConnected }));
    return false;
}

struct ReadinessCancellationState {
    RegistrationArc registration;
    usize           waiter_id;

    ReadinessCancellationState(RegistrationArc registration, usize waiter_id)
        : registration(rstd::move(registration)), waiter_id(waiter_id) {}
};

using ReadinessCancellationArc = sync::Arc<ReadinessCancellationState>;

void cancel_readiness_waiter(const ReadinessCancellationArc& cancellation) {
    auto  token   = Option<FacilityCompletionToken> {};
    auto  worker  = Option<WorkerHandle> {};
    auto  command = Option<PollCommand> {};
    auto& state   = cancellation->registration;
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        for (rstd::size_t i = 0; i < fields->facility_waiters.len().to_primitive(); ++i) {
            auto index = usize(i);
            if (fields->facility_waiters[index].id != cancellation->waiter_id) {
                continue;
            }
            token = Some(rstd::move(fields->facility_waiters.remove(index)).token);
            if (! fields->closed && fields->worker.is_some() && fields->key.is_some()) {
                worker  = Some(fields->worker->clone());
                command = Some(PollCommand::update_interest(
                    *fields->key, registration_interest(*fields), make_registration_owner(state)));
            }
            break;
        }
    }
    if (command.is_some()) {
        (void)submit_registration_command(state, *worker, rstd::move(command).unwrap_unchecked());
    }
}

void readiness_cancellation_cancel(voidp data) {
    [[unsafe]] {
        auto cancellation = ReadinessCancellationArc::from_raw(
            ::alloc::sync::ArcRaw<ReadinessCancellationState>::from_raw(data));
        cancel_readiness_waiter(cancellation);
    }
}

void readiness_cancellation_drop(voidp data) {
    [[unsafe]] {
        (void)ReadinessCancellationArc::from_raw(
            ::alloc::sync::ArcRaw<ReadinessCancellationState>::from_raw(data));
    }
}

const RawFacilityCancellationVTable READINESS_CANCELLATION_VTABLE {
    &readiness_cancellation_cancel,
    &readiness_cancellation_drop,
};

auto make_readiness_cancellation(const RegistrationArc& state, usize waiter_id, FacilityToken token)
    -> FacilityCancellation {
    auto cancellation = ReadinessCancellationArc::make(state.clone(), waiter_id);
    [[unsafe]] {
        return FacilityCancellation::from_raw(token,
                                              RawFacilityCancellation::from_raw_parts(
                                                  rstd::move(cancellation).into_raw().into_raw(),
                                                  rstd::addressof(READINESS_CANCELLATION_VTABLE)));
    }
}

void handle_registration_event(const RegistrationArc& state, PollEventData data) {
    if (data.kind() == PollEventKind::Deregistered) {
        if (data.has_backend_error()) {
            fail_registration(state, data.take_backend_error());
        }
        finish_registration_deregister(state, None());
        return;
    }
    if (data.kind() == PollEventKind::BackendError) {
        auto error         = data.has_backend_error()
                                 ? data.take_backend_error()
                                 : io::Error::from_kind(io::ErrorKind { io::ErrorKind::Other });
        auto deregistering = false;
        {
            auto fields   = state->fields.lock().unwrap_unchecked();
            deregistering = fields->deregister_started && ! fields->deregistered;
        }
        if (deregistering) {
            finish_registration_deregister(state, Some(rstd::move(error)));
            return;
        }
        fail_registration(state, rstd::move(error));
        return;
    }
    if (data.kind() != PollEventKind::Readiness) return;

    auto ready = data.readiness();
    auto key   = data.registration_key();

    auto wakers  = RegistrationWakers {};
    auto tokens  = Vec<FacilityCompletionToken>::make();
    auto worker  = Option<WorkerHandle> {};
    auto command = Option<PollCommand> {};
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->closed) return;

        fields->ready |= ready;
        ++fields->tick;
        if ((ready.is_readable() || ready.is_read_closed() || ready.is_error()) &&
            fields->read_waker.is_some()) {
            wakers.read            = fields->read_waker.take().unwrap_unchecked();
            fields->read_waiter_id = usize();
        }
        if ((ready.is_writable() || ready.is_write_closed() || ready.is_error()) &&
            fields->write_waker.is_some()) {
            wakers.write            = fields->write_waker.take().unwrap_unchecked();
            fields->write_waiter_id = usize();
        }
        for (rstd::size_t i = 0; i < fields->facility_waiters.len().to_primitive();) {
            auto index = usize(i);
            if (ready.for_interest(fields->facility_waiters[index].interest).is_empty()) {
                ++i;
                continue;
            }
            tokens.push(rstd::move(fields->facility_waiters.remove(index)).token);
        }

        if (fields->worker.is_some() && fields->key.is_some()) {
            worker  = Some(fields->worker->clone());
            command = Some(PollCommand::update_interest(
                *fields->key, registration_interest(*fields), make_registration_owner(state)));
        }
    }

    if (command.is_some()) {
        (void)submit_registration_command(state, *worker, rstd::move(command).unwrap_unchecked());
    }
    wakers.wake();
    while (! tokens.is_empty()) {
        auto token = rstd::move(tokens.pop()).unwrap_unchecked();
        (void)token.complete_poll(PollEventData::readiness(key, ready));
    }
}

auto registration_owner_clone(voidp data) -> RawPollEventOwner;

void registration_owner_dispatch(voidp data, PollEventData event) {
    auto state = [data] {
        [[unsafe]] {
            return RegistrationArc::from_raw(
                ::alloc::sync::ArcRaw<RegistrationState>::from_raw(data));
        }
    }();
    handle_registration_event(state, rstd::move(event));
    (void)rstd::move(state).into_raw().into_raw();
}

void registration_owner_drop(voidp data) {
    [[unsafe]] {
        (void)RegistrationArc::from_raw(::alloc::sync::ArcRaw<RegistrationState>::from_raw(data));
    }
}

extern const RawPollEventOwnerVTable REGISTRATION_OWNER_VTABLE;

const RawPollEventOwnerVTable REGISTRATION_OWNER_VTABLE {
    &registration_owner_clone,
    &registration_owner_dispatch,
    &registration_owner_drop,
};

auto make_registration_owner(const RegistrationArc& state) -> PollEventOwner {
    auto owned = state.clone();
    [[unsafe]] {
        return PollEventOwner::from_raw(RawPollEventOwner::from_raw_parts(
            rstd::move(owned).into_raw().into_raw(), rstd::addressof(REGISTRATION_OWNER_VTABLE)));
    }
}

auto registration_owner_clone(voidp data) -> RawPollEventOwner {
    auto state = [data] {
        [[unsafe]] {
            return RegistrationArc::from_raw(
                ::alloc::sync::ArcRaw<RegistrationState>::from_raw(data));
        }
    }();
    auto cloned = state.clone();
    (void)rstd::move(state).into_raw().into_raw();
    return RawPollEventOwner::from_raw_parts(rstd::move(cloned).into_raw().into_raw(),
                                             rstd::addressof(REGISTRATION_OWNER_VTABLE));
}

void handle_timer_event(const TimerArc& state, PollEventData data) {
    auto waker = Option<task::Waker> {};
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (! fields->active) return;
        if (data.kind() == PollEventKind::BackendError) {
            auto error    = data.has_backend_error()
                                ? data.take_backend_error()
                                : io::Error::from_kind(io::ErrorKind { io::ErrorKind::Other });
            fields->error = Some(rstd::move(error));
        } else if (data.kind() != PollEventKind::Timer) {
            return;
        }
#if LITO_FEAT_ASYNC_DEBUG
        fields->observation.ready(fields->error.is_some());
#endif
        fields->active = false;
        waker          = fields->waker.take();
    }
    if (waker.is_some()) {
        rstd::move(waker).unwrap_unchecked().wake();
    }
}

auto timer_owner_clone(voidp data) -> RawPollEventOwner;

void timer_owner_dispatch(voidp data, PollEventData event) {
    auto state = [data] {
        [[unsafe]] { return TimerArc::from_raw(::alloc::sync::ArcRaw<TimerState>::from_raw(data)); }
    }();
    handle_timer_event(state, rstd::move(event));
    (void)rstd::move(state).into_raw().into_raw();
}

void timer_owner_drop(voidp data) {
    [[unsafe]] { (void)TimerArc::from_raw(::alloc::sync::ArcRaw<TimerState>::from_raw(data)); }
}

const RawPollEventOwnerVTable TIMER_OWNER_VTABLE {
    &timer_owner_clone,
    &timer_owner_dispatch,
    &timer_owner_drop,
};

auto timer_owner_clone(voidp data) -> RawPollEventOwner {
    auto state = [data] {
        [[unsafe]] { return TimerArc::from_raw(::alloc::sync::ArcRaw<TimerState>::from_raw(data)); }
    }();
    auto cloned = state.clone();
    (void)rstd::move(state).into_raw().into_raw();
    return RawPollEventOwner::from_raw_parts(rstd::move(cloned).into_raw().into_raw(),
                                             rstd::addressof(TIMER_OWNER_VTABLE));
}

auto make_timer_owner(const TimerArc& state) -> PollEventOwner {
    auto owned = state.clone();
    [[unsafe]] {
        return PollEventOwner::from_raw(RawPollEventOwner::from_raw_parts(
            rstd::move(owned).into_raw().into_raw(), rstd::addressof(TIMER_OWNER_VTABLE)));
    }
}

auto try_registration_readiness(const RegistrationArc& state, Interest interest)
    -> Option<io::Result<ReadyEvent>> {
    auto fields = state->fields.lock().unwrap_unchecked();
    if (fields->closed) {
        auto error = io::Error::from_kind(io::ErrorKind { io::ErrorKind::NotConnected });
        return Some(io::Result<ReadyEvent>(Err(rstd::move(error))));
    }
    auto ready = fields->ready.for_interest(interest);
    if (! ready.is_empty()) {
        return Some(io::Result<ReadyEvent>(Ok(ReadyEvent { ready, fields->tick })));
    }
    return None();
}

auto registration_ready_event(const RegistrationArc& state, Interest interest, Ready ready)
    -> ReadyEvent {
    auto fields = state->fields.lock().unwrap_unchecked();
    return ReadyEvent { ready.for_interest(interest), fields->tick };
}

auto submit_registration_readiness(const RegistrationArc&  state,
                                   FacilityCompletionToken token,
                                   Interest                interest,
                                   usize& waiter_id) -> FacilityCompletionSubmitResult {
    auto identity        = token.token();
    auto worker          = Option<WorkerHandle> {};
    auto command         = Option<PollCommand> {};
    bool register_source = false;
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->closed) {
            return FacilityCompletionSubmitResult::rejected(rstd::move(token));
        }
        if (waiter_id == usize()) {
            waiter_id = fields->next_waiter_id;
            ++fields->next_waiter_id;
        }
        for (rstd::size_t i = 0; i < fields->facility_waiters.len().to_primitive(); ++i) {
            if (fields->facility_waiters[usize(i)].id == waiter_id) {
                return FacilityCompletionSubmitResult::rejected(rstd::move(token));
            }
        }

        if (fields->worker.is_some() && fields->key.is_some()) {
            worker = Some(fields->worker->clone());
            if (! worker->poll_capabilities().contains(PollCapability::Readiness)) {
                return FacilityCompletionSubmitResult::unsupported(rstd::move(token));
            }
        } else if (CURRENT_RUNTIME != nullptr && has_current_runtime_worker()) {
            auto current = [] {
                [[unsafe]] { return CURRENT_RUNTIME->current_poll_worker(); }
            }();
            if (current.is_err()) {
                return FacilityCompletionSubmitResult::rejected(rstd::move(token));
            }
            auto bound = rstd::move(current).unwrap_unchecked();
            if (! bound.poll_capabilities().contains(PollCapability::Readiness)) {
                return FacilityCompletionSubmitResult::unsupported(rstd::move(token));
            }
            auto key        = bound.allocate_registration_key();
            fields->worker  = Some(bound.clone());
            fields->key     = Some(key);
            worker          = Some(rstd::move(bound));
            register_source = true;
        } else {
            return FacilityCompletionSubmitResult::rejected(rstd::move(token));
        }

        fields->facility_waiters.push(
            ReadinessFacilityWaiter { waiter_id, interest, rstd::move(token) });
        if (fields->key.is_none()) {
            rstd::panic { "async readiness facility bound without a Poll key" };
        }
        auto key = *fields->key;
        if (register_source) {
            command = Some(PollCommand::register_source(
                key, state->fd, registration_interest(*fields), make_registration_owner(state)));
        } else {
            command = Some(PollCommand::update_interest(
                key, registration_interest(*fields), make_registration_owner(state)));
        }
    }

    (void)submit_registration_command(state, *worker, rstd::move(command).unwrap_unchecked());
    return FacilityCompletionSubmitResult::accepted(
        make_readiness_cancellation(state, waiter_id, identity));
}

auto poll_registration_readiness(const RegistrationArc& state,
                                 task::Context&         cx,
                                 Interest               interest,
                                 usize& waiter_id) -> task::Poll<io::Result<ReadyEvent>> {
    bool io_disabled;
    [[unsafe]] { io_disabled = CURRENT_RUNTIME != nullptr && ! CURRENT_RUNTIME->io_enabled(); }
    if (io_disabled) {
        return task::Poll<io::Result<ReadyEvent>>::Ready(
            Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::Unsupported })));
    }
    if (interest.is_empty()) {
        return task::Poll<io::Result<ReadyEvent>>::Ready(Ok(ReadyEvent {}));
    }

    auto worker  = Option<WorkerHandle> {};
    auto command = Option<PollCommand> {};
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->closed) {
            auto error = io::Error::from_kind(io::ErrorKind { io::ErrorKind::NotConnected });
            return task::Poll<io::Result<ReadyEvent>>::Ready(Err(rstd::move(error)));
        }
        auto ready = fields->ready.for_interest(interest);
        if (! ready.is_empty()) {
            return task::Poll<io::Result<ReadyEvent>>::Ready(
                Ok(ReadyEvent { ready, fields->tick }));
        }

        if (waiter_id == usize()) {
            waiter_id = fields->next_waiter_id;
            ++fields->next_waiter_id;
        }
        if (interest.is_readable()) {
            fields->read_waker     = Some(cx.waker().clone());
            fields->read_waiter_id = waiter_id;
        }
        if (interest.is_writable()) {
            fields->write_waker     = Some(cx.waker().clone());
            fields->write_waiter_id = waiter_id;
        }

        if (fields->worker.is_some() && fields->key.is_some()) {
            worker = Some(fields->worker->clone());
            if (! worker->poll_capabilities().contains(PollCapability::Readiness)) {
                return task::Poll<io::Result<ReadyEvent>>::Ready(
                    Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::Unsupported })));
            }
            command = Some(PollCommand::update_interest(
                *fields->key, registration_interest(*fields), make_registration_owner(state)));
        } else if (CURRENT_RUNTIME != nullptr && has_current_runtime_worker()) {
            auto current = [] {
                [[unsafe]] { return CURRENT_RUNTIME->current_poll_worker(); }
            }();
            if (current.is_err()) {
                return task::Poll<io::Result<ReadyEvent>>::Ready(
                    Err(rstd::move(current).unwrap_err_unchecked()));
            }
            auto bound = rstd::move(current).unwrap_unchecked();
            if (! bound.poll_capabilities().contains(PollCapability::Readiness)) {
                return task::Poll<io::Result<ReadyEvent>>::Ready(
                    Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::Unsupported })));
            }
            auto key       = bound.allocate_registration_key();
            fields->worker = Some(bound.clone());
            fields->key    = Some(key);
            worker         = Some(rstd::move(bound));
            command        = Some(PollCommand::register_source(
                key, state->fd, registration_interest(*fields), make_registration_owner(state)));
        }
    }

    if (command.is_some() &&
        ! submit_registration_command(state, *worker, rstd::move(command).unwrap_unchecked())) {
        return task::Poll<io::Result<ReadyEvent>>::Ready(
            Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::NotConnected })));
    }
    return task::Poll<io::Result<ReadyEvent>>::Pending();
}

void clear_registration_waker(const RegistrationArc& state, Interest interest, usize waiter_id) {
    if (! state || waiter_id == usize()) return;

    auto worker  = Option<WorkerHandle> {};
    auto command = Option<PollCommand> {};
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (interest.is_readable() && fields->read_waiter_id == waiter_id) {
            fields->read_waker     = None();
            fields->read_waiter_id = usize();
        }
        if (interest.is_writable() && fields->write_waiter_id == waiter_id) {
            fields->write_waker     = None();
            fields->write_waiter_id = usize();
        }
        if (! fields->closed && fields->worker.is_some() && fields->key.is_some()) {
            worker  = Some(fields->worker->clone());
            command = Some(PollCommand::update_interest(
                *fields->key, registration_interest(*fields), make_registration_owner(state)));
        }
    }
    if (command.is_some()) {
        (void)submit_registration_command(state, *worker, rstd::move(command).unwrap_unchecked());
    }
}

export class RegistrationDeregisterFuture;

export class Registration {
    RegistrationArc m_state;

    explicit Registration(RegistrationArc state): m_state(rstd::move(state)) {}

    friend class ReadinessFuture;
    friend class RegistrationIo;

public:
    Registration(const Registration&)                    = delete;
    auto operator=(const Registration&) -> Registration& = delete;

    Registration(Registration&& other) noexcept: m_state(rstd::move(other.m_state)) {}

    auto operator=(Registration&& other) noexcept -> Registration& {
        if (this != &other) {
            reset();
            m_state = rstd::move(other.m_state);
        }
        return *this;
    }

    ~Registration() { reset(); }

    static auto register_fd(os::fd::RawFd fd) -> io::Result<Registration> {
        if (fd == os::fd::INVALID_RAW_FD) {
            return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::InvalidInput }));
        }
        return Ok(Registration { RegistrationArc::make(fd) });
    }

    // Backend cancellation and pending readiness futures retain the descriptor.
    static auto register_owned_fd(os::fd::OwnedFd fd) -> io::Result<Registration> {
        if (fd.as_raw_fd() == os::fd::INVALID_RAW_FD)
            return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::InvalidInput }));
        return Ok(Registration { RegistrationArc::make(rstd::move(fd)) });
    }

    void reset() {
        if (! m_state) return;
        auto state = rstd::move(m_state);
        begin_registration_deregister(state);
    }

    auto deregister() && -> RegistrationDeregisterFuture;

    // Readiness observers see closure; only the owner takes the backend failure.
    auto take_error() -> Option<io::Error> { return take_registration_error(m_state); }

    auto poll_readiness(task::Context& cx, Interest interest, usize& waiter_id)
        -> task::Poll<io::Result<ReadyEvent>> {
        return poll_registration_readiness(m_state, cx, interest, waiter_id);
    }

    void clear_readiness(Ready ready) const {
        if (! m_state) return;
        auto fields = m_state->fields.lock().unwrap_unchecked();
        fields->ready.remove(ready);
    }

    void clear_readiness(ReadyEvent event) const {
        if (! m_state) return;
        auto fields = m_state->fields.lock().unwrap_unchecked();
        if (fields->tick == event.tick()) {
            fields->ready.remove(event.ready());
        }
    }

    void clear_waker(Interest interest, usize waiter_id) {
        clear_registration_waker(m_state, interest, waiter_id);
    }
};

export class RegistrationDeregisterFuture {
    RegistrationArc m_state;
    bool            m_completed { false };

    explicit RegistrationDeregisterFuture(RegistrationArc state): m_state(rstd::move(state)) {}

    friend class Registration;

public:
    using Output = io::Result<empty>;

    RegistrationDeregisterFuture(const RegistrationDeregisterFuture&)                    = delete;
    auto operator=(const RegistrationDeregisterFuture&) -> RegistrationDeregisterFuture& = delete;

    RegistrationDeregisterFuture(RegistrationDeregisterFuture&& other) noexcept
        : m_state(rstd::move(other.m_state)),
          m_completed(rstd::exchange(other.m_completed, true)) {}

    auto operator=(RegistrationDeregisterFuture&& other) noexcept -> RegistrationDeregisterFuture& {
        if (this != &other) {
            clear_waker();
            m_state     = rstd::move(other.m_state);
            m_completed = rstd::exchange(other.m_completed, true);
        }
        return *this;
    }

    ~RegistrationDeregisterFuture() { clear_waker(); }

    auto take_error() -> Option<io::Error> { return take_registration_error(m_state); }

    auto poll(mut_ref<RegistrationDeregisterFuture> self, task::Context& cx) -> task::Poll<Output> {
        auto& future = *self;
        if (future.m_completed) {
            rstd::panic { "async::RegistrationDeregisterFuture polled after completion" };
        }

        auto error = Option<io::Error> {};
        {
            auto fields = future.m_state->fields.lock().unwrap_unchecked();
            if (! fields->deregistered) {
                fields->deregister_waker = Some(cx.waker().clone());
                return task::Poll<Output>::Pending();
            }
            error = fields->deregister_error.take();
            if (! error) error = fields->error.take();
        }

        future.m_completed = true;
        if (error.is_some()) {
            return task::Poll<Output>::Ready(Err(rstd::move(error).unwrap_unchecked()));
        }
        return task::Poll<Output>::Ready(Ok(empty {}));
    }

private:
    void clear_waker() {
        if (! m_state || m_completed) return;
        auto fields              = m_state->fields.lock().unwrap_unchecked();
        fields->deregister_waker = None();
    }
};

inline auto Registration::deregister() && -> RegistrationDeregisterFuture {
    if (! m_state) {
        rstd::panic { "async::Registration deregistered after move" };
    }
    auto state = rstd::move(m_state);
    begin_registration_deregister(state);
    return RegistrationDeregisterFuture { rstd::move(state) };
}

auto update_timer_waker(const TimerArc& state, task::Waker waker) -> io::Result<empty> {
    if (! state) return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::InvalidInput }));
    auto fields = state->fields.lock().unwrap_unchecked();
    if (fields->error.is_some()) return Err(fields->error.take().unwrap_unchecked());
    if (! fields->active)
        return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::NotConnected }));
    fields->waker = Some(rstd::move(waker));
    return Ok(empty {});
}

export class TimerRegistration {
    TimerArc m_state;

    explicit TimerRegistration(TimerArc state): m_state(rstd::move(state)) {}

public:
    TimerRegistration(const TimerRegistration&)                    = delete;
    auto operator=(const TimerRegistration&) -> TimerRegistration& = delete;
    TimerRegistration(TimerRegistration&&) noexcept                = default;

    auto operator=(TimerRegistration&& other) noexcept -> TimerRegistration& {
        if (this != &other) {
            reset();
            m_state = rstd::move(other.m_state);
        }
        return *this;
    }

    ~TimerRegistration() { reset(); }

    static auto register_deadline(time::Instant deadline, task::Waker waker)
        -> io::Result<TimerRegistration> {
        bool time_available;
        [[unsafe]] {
            time_available = CURRENT_RUNTIME != nullptr && CURRENT_RUNTIME->time_enabled();
        }
        if (! time_available) {
            return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::Unsupported }));
        }
        auto current = [] {
            [[unsafe]] { return CURRENT_RUNTIME->current_poll_worker(); }
        }();
        if (current.is_err()) return Err(rstd::move(current).unwrap_err_unchecked());

        auto worker    = rstd::move(current).unwrap_unchecked();
        auto key       = worker.allocate_timer_key();
        auto state     = TimerArc::make(worker.clone(), key, rstd::move(waker));
        auto command   = PollCommand::arm_timer(key, deadline, make_timer_owner(state));
        auto submitted = worker.submit_poll(rstd::move(command));
        if (submitted.is_err()) {
            return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::NotConnected }));
        }
        return Ok(TimerRegistration { rstd::move(state) });
    }

#if LITO_FEAT_ASYNC_DEBUG
    auto debug_id() const -> debug::Id {
        return m_state->fields.lock().unwrap_unchecked()->observation.target_id();
    }
#endif

    auto update_waker(task::Waker waker) -> io::Result<empty> {
        return update_timer_waker(m_state, rstd::move(waker));
    }

    void reset() {
        if (! m_state) return;

        auto worker  = Option<WorkerHandle> {};
        auto command = Option<PollCommand> {};
        {
            auto fields = m_state->fields.lock().unwrap_unchecked();
            if (fields->active) {
#if LITO_FEAT_ASYNC_DEBUG
                fields->observation.cancel();
#endif
                fields->active = false;
                fields->waker  = None();
                worker         = Some(fields->worker.clone());
                command = Some(PollCommand::cancel_timer(fields->key, make_timer_owner(m_state)));
            }
        }
        if (command.is_some()) {
            (void)worker->submit_poll(rstd::move(command).unwrap_unchecked());
        }
        m_state.reset();
    }
};

export class ReadinessFuture {
    RegistrationArc                m_state;
    Interest                       m_interest {};
    usize                          m_waiter_id {};
    bool                           m_started { false };
    Option<io::Result<ReadyEvent>> m_facility_result;
    bool                           m_facility_submitted { false };
    bool                           m_completed { false };

    friend class RegistrationIo;
    ReadinessFuture(RegistrationArc state, Interest interest)
        : m_state(rstd::move(state)), m_interest(interest), m_facility_result(None()) {}

public:
    using Output = io::Result<ReadyEvent>;

    ReadinessFuture(const Registration& registration, Interest interest)
        : ReadinessFuture(registration.m_state.clone(), interest) {}

    ReadinessFuture(const ReadinessFuture&)                    = delete;
    auto operator=(const ReadinessFuture&) -> ReadinessFuture& = delete;

    ReadinessFuture(ReadinessFuture&& other) noexcept
        : m_state(rstd::move(other.m_state)),
          m_interest(other.m_interest),
          m_waiter_id(rstd::exchange(other.m_waiter_id, usize())),
          m_started(rstd::exchange(other.m_started, false)),
          m_facility_result(other.m_facility_result.take()),
          m_facility_submitted(rstd::exchange(other.m_facility_submitted, false)),
          m_completed(rstd::exchange(other.m_completed, false)) {}

    auto operator=(ReadinessFuture&& other) noexcept -> ReadinessFuture& {
        if (this != &other) {
            cancel();
            m_state              = rstd::move(other.m_state);
            m_interest           = other.m_interest;
            m_waiter_id          = rstd::exchange(other.m_waiter_id, usize());
            m_started            = rstd::exchange(other.m_started, false);
            m_facility_result    = other.m_facility_result.take();
            m_facility_submitted = rstd::exchange(other.m_facility_submitted, false);
            m_completed          = rstd::exchange(other.m_completed, false);
        }
        return *this;
    }

    ~ReadinessFuture() { cancel(); }

    auto poll(mut_ref<ReadinessFuture> self, task::Context& cx) -> task::Poll<Output> {
        auto& future = *self;
        if (future.m_facility_submitted || future.m_completed) {
            rstd::panic { "async::ReadinessFuture polled after direct await started" };
        }
        future.m_started = true;
        auto result =
            poll_registration_readiness(future.m_state, cx, future.m_interest, future.m_waiter_id);
        if (result.is_ready()) {
            future.m_waiter_id = usize();
            future.m_started   = false;
        }
        return result;
    }

    auto advance(AwaitContext& cx) -> AwaitTransition {
        if (cx.execution_domain() == ExecutionDomainKind::ExternalExecutor) {
            return AwaitTransition::return_to_owner();
        }
        if (m_completed) {
            rstd::panic { "async::ReadinessFuture advanced after completion" };
        }
        auto* runtime = CURRENT_RUNTIME;
        if (runtime == nullptr) {
            rstd::panic { "async::ReadinessFuture advanced without an async runtime" };
        }
        if (m_facility_result.is_some()) {
            m_facility_submitted = false;
            m_completed          = true;
            return AwaitTransition::continue_();
        }
        bool io_enabled;
        [[unsafe]] { io_enabled = runtime->io_enabled(); }
        if (! io_enabled) {
            m_facility_result.insert(
                Output(Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::Unsupported }))));
            m_completed = true;
            return AwaitTransition::continue_();
        }
        if (! has_current_runtime_worker()) {
            m_facility_result.insert(
                Output(Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::NotConnected }))));
            m_completed = true;
            return AwaitTransition::continue_();
        }
        auto worker = [runtime] {
            [[unsafe]] { return runtime->current_poll_worker(); }
        }();
        if (worker.is_err()) {
            m_facility_result.insert(Output(Err(rstd::move(worker).unwrap_err_unchecked())));
            m_completed = true;
            return AwaitTransition::continue_();
        }
        if (! rstd::move(worker).unwrap_unchecked().poll_capabilities().contains(
                PollCapability::Readiness)) {
            m_facility_result.insert(
                Output(Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::Unsupported }))));
            m_completed = true;
            return AwaitTransition::continue_();
        }
        if (m_interest.is_empty()) {
            m_facility_result.insert(Output(Ok(ReadyEvent {})));
            m_completed = true;
            return AwaitTransition::continue_();
        }
        auto immediate = try_registration_readiness(m_state, m_interest);
        if (immediate.is_some()) {
            m_facility_result = Some(rstd::move(immediate).unwrap_unchecked());
            m_completed       = true;
            return AwaitTransition::continue_();
        }
        if (m_facility_submitted) {
            return AwaitTransition::suspend();
        }
        m_facility_submitted = true;
        return AwaitTransition::submit_completion(READINESS_FACILITY_ID);
    }

    auto submit_completion(FacilityCompletionToken token) -> FacilityCompletionSubmitResult {
        if (! m_facility_submitted || m_completed || m_facility_result.is_some()) {
            return FacilityCompletionSubmitResult::rejected(rstd::move(token));
        }
        return submit_registration_readiness(m_state, rstd::move(token), m_interest, m_waiter_id);
    }

    auto complete_facility(FacilityEvent& event) -> bool {
        if (! m_facility_submitted || m_completed || m_facility_result.is_some()) {
            return false;
        }
        if (! event.has_poll_event()) {
            m_facility_result.insert(
                Output(Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::NotConnected }))));
            return true;
        }

        auto poll_event = event.take_poll_event();
        if (poll_event.kind() == PollEventKind::Readiness) {
            auto ready = poll_event.readiness().for_interest(m_interest);
            if (ready.is_empty()) {
                return false;
            }
            m_facility_result.insert(
                Output(Ok(registration_ready_event(m_state, m_interest, ready))));
            return true;
        }
        if (poll_event.kind() == PollEventKind::BackendError) {
            auto error = poll_event.has_backend_error()
                             ? poll_event.take_backend_error()
                             : io::Error::from_kind(io::ErrorKind { io::ErrorKind::Other });
            m_facility_result.insert(Output(Err(rstd::move(error))));
            return true;
        }
        return false;
    }

    auto take_output() -> Output {
        if (! m_completed || m_facility_result.is_none()) {
            rstd::panic { "async::ReadinessFuture output taken before completion" };
        }
        return rstd::move(m_facility_result).unwrap_unchecked();
    }

private:
    void cancel() {
        if (m_started && m_state && m_waiter_id != usize()) {
            clear_registration_waker(m_state, m_interest, m_waiter_id);
        }
        m_waiter_id = usize();
        m_started   = false;
    }
};

class RegistrationIo {
    RegistrationArc m_state;
    Interest        m_interest;

public:
    RegistrationIo(const Registration& registration, Interest interest)
        : m_state(registration.m_state.clone()), m_interest(interest) {}

    auto ready() const -> ReadinessFuture { return ReadinessFuture(m_state.clone(), m_interest); }

    // Serialize a nonblocking syscall with deregistration and readiness publication.
    template<class F>
    auto try_io(F operation) const -> io::Result<usize> {
        auto fields = m_state->fields.lock().unwrap_unchecked();
        if (fields->closed)
            return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::NotConnected }));
        auto result = operation();
        if (result.is_err() &&
            result.as_ref().unwrap_err().kind() == io::ErrorKind { io::ErrorKind::WouldBlock })
            fields->ready.remove(fields->ready.for_interest(m_interest));
        return result;
    }
};

template<>
struct AwaitableTraits<ReadinessFuture> {
    using Output = ReadinessFuture::Output;

    static auto make_suspension(ReadinessFuture&& future) noexcept(
        noexcept(AwaitSuspension<ReadinessFuture> { rstd::move(future) })) {
        return AwaitSuspension<ReadinessFuture> { rstd::move(future) };
    }
};

} // namespace rstd::async
