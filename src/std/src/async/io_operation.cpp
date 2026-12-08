module;
#include <rstd/macro.hpp>

module rstd;
import :async.io_operation;
import :async.awaitable;
#if LITO_FEAT_ASYNC_DEBUG
import :async.debug;
#endif
import :async.poll;
import :async.runtime_core;
import rstd.net.socket_addr;
import rstd.os.fd;
import rstd.os.handle;
import rstd.os.socket;
import rstd.sys.socket;
import :sync;
import rstd.alloc;

using namespace rstd;
using namespace rstd::literals;

namespace rstd::async
{

inline constexpr rstd::uintptr_t IO_COMPLETION_FACILITY_ID { ~rstd::uintptr_t(0) -
                                                             rstd::uintptr_t(2) };
inline constexpr rstd::uintptr_t IO_SOURCE_RELEASE_FACILITY_ID { ~rstd::uintptr_t(0) -
                                                                 rstd::uintptr_t(3) };

CompletionSourceState::CompletionSourceState(os::fd::RawFd fd, CompletionSourceKind kind)
    : fd(fd), kind(kind), fields(CompletionSourceFields {}) {
}

CompletionSourceState::CompletionSourceState(os::fd::OwnedFd file)
    : fd(file.as_raw_fd()),
      kind(CompletionSourceKind::File),
      fields(CompletionSourceFields { .owned_file = Some(rstd::move(file)) }) {
}

CompletionSourceState::CompletionSourceState(os::socket::OwnedSocket socket)
    : fd(socket.as_raw_socket()),
      kind(CompletionSourceKind::Socket),
      fields(CompletionSourceFields { .owned_socket = Some(rstd::move(socket)) }) {
}

CompletionSource::CompletionSource(os::fd::RawFd fd, CompletionSourceKind kind)
    : m_state(CompletionSourceArc::make(fd, kind)) {
}

auto CompletionSource::bind_worker(WorkerHandle current) const -> rstd::io::Result<WorkerHandle> {
    auto fields = m_state->fields.lock().unwrap_unchecked();
    if (fields->released || fields->release_requested) {
        return Err(
            rstd::io::Error::from_kind(rstd::io::ErrorKind { rstd::io::ErrorKind::NotConnected }));
    }
    if (fields->binding.is_none()) {
        auto source_key = current.allocate_source_key();
        fields->binding.insert(CompletionSourceBinding { current.clone(), source_key });
    }
    return Ok(fields->binding->worker.clone());
}

auto CompletionSource::source_key() const -> SourceKey {
    auto fields = m_state->fields.lock().unwrap_unchecked();
    if (fields->binding.is_none()) rstd::panic { "completion source is not bound" };
    return fields->binding->source_key;
}

auto CompletionSource::begin_operation() const -> bool {
    auto fields = m_state->fields.lock().unwrap_unchecked();
    if (fields->released || fields->release_requested) {
        return false;
    }
    ++fields->active_operations;
    return true;
}

auto CompletionSource::file(os::fd::BorrowedFd fd) noexcept -> CompletionSource {
    return CompletionSource { fd.as_raw_fd(), CompletionSourceKind::File };
}

auto CompletionSource::file(os::fd::OwnedFd fd) -> CompletionSource {
    return CompletionSource { CompletionSourceArc::make(rstd::move(fd)) };
}

#if RSTD_OS_WINDOWS
auto CompletionSource::file(os::handle::BorrowedHandle handle) noexcept -> CompletionSource {
    return CompletionSource { handle.as_raw_handle(), CompletionSourceKind::File };
}

auto CompletionSource::file(os::handle::OwnedHandle handle) -> CompletionSource {
    [[unsafe]] { return file(os::fd::OwnedFd::from_raw_fd(rstd::move(handle).into_raw_handle())); }
}
#endif

auto CompletionSource::socket(os::fd::BorrowedFd fd) noexcept -> CompletionSource {
    return CompletionSource { fd.as_raw_fd(), CompletionSourceKind::Socket };
}

auto CompletionSource::socket(os::socket::BorrowedSocket socket) noexcept -> CompletionSource {
    return CompletionSource { socket.as_raw_socket(), CompletionSourceKind::Socket };
}

auto CompletionSource::socket(os::socket::OwnedSocket socket) -> CompletionSource {
    return CompletionSource { CompletionSourceArc::make(rstd::move(socket)) };
}

auto CompletionSource::take_owned_socket() -> rstd::io::Result<os::socket::OwnedSocket> {
    auto fields = m_state->fields.lock().unwrap_unchecked();
    if (! fields->released || fields->release_error.is_some() || fields->owned_socket.is_none())
        return Err(rstd::io::error::Error::from_kind(
            rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::InvalidInput }));
    return Ok(fields->owned_socket.take().unwrap());
}

auto CompletionSource::is_bound() const -> bool {
    return m_state->fields.lock().unwrap_unchecked()->binding.is_some();
}

IoCompletion::IoCompletion(usize                           transferred,
                           u32                             flags,
                           bytes::Bytes                    data,
                           Option<os::socket::OwnedSocket> socket,
                           Option<net::DatagramInfo>       datagram)
    : m_transferred(transferred),
      m_flags(flags),
      m_data(rstd::move(data)),
      m_socket(rstd::move(socket)),
      m_datagram(rstd::move(datagram)) {
}

void IoOperationFields::set_ready(rstd::io::Result<IoCompletion> output) {
    result    = Some(rstd::move(output));
    lifecycle = IoOperationLifecycle::Ready;
#if LITO_FEAT_ASYNC_DEBUG
    publish_ready();
#endif
}

#if LITO_FEAT_ASYNC_DEBUG
void IoOperationFields::publish_ready() const {
    if (lifecycle != IoOperationLifecycle::Ready) return;
    diagnostic.outcome(result->is_ok() ? debug::Outcome::Success : debug::Outcome::Error);
    diagnostic.state(debug::State::Ready);
}
#endif

#if LITO_FEAT_ASYNC_DEBUG
IoOperationState::ReleaseObservation::~ReleaseObservation() {
    record.state(debug::State::Released, true);
}
#endif

IoOperationState::IoOperationState(CompletionSource source, usize read_len, Option<u64> offset)
    : source(rstd::move(source)),
      payload(Payload::with<PollOperationKind::Read>(
          Read { bytes::BytesMut::make(), offset, read_len })),
      fields(IoOperationFields {}) {
    begin();
    payload.as<PollOperationKind::Read>().buffer = bytes::BytesMut::with_capacity(read_len);
}

IoOperationState::IoOperationState(CompletionSource source, bytes::Bytes data)
    : source(rstd::move(source)),
      payload(Payload::with<PollOperationKind::Write>(Write { rstd::move(data) })),
      fields(IoOperationFields {}) {
    begin();
}

IoOperationState::IoOperationState(CompletionSource source, bytes::BytesMut buffer)
    : source(rstd::move(source)),
      payload(Payload::with<PollOperationKind::Read>(
          Read { rstd::move(buffer), None(), usize(), true })),
      fields(IoOperationFields {}) {
    auto& read     = payload.as<PollOperationKind::Read>();
    read.requested = read.buffer.remaining_mut();
    begin();
}

IoOperationState::IoOperationState(CompletionSource source, net::SocketAddr address)
    : source(rstd::move(source)),
      payload(Payload::with<PollOperationKind::Connect>(Connect { address })),
      fields(IoOperationFields {}) {
    begin();
}

IoOperationState::IoOperationState(CompletionSource                source,
                                   net::SocketAddr                 address,
                                   Option<os::socket::OwnedSocket> accepted_socket,
                                   bytes::BytesMut                 accept_address_buffer)
    : source(rstd::move(source)),
      payload(Payload::with<PollOperationKind::Accept>(Accept {
          address,
          rstd::move(accepted_socket),
          rstd::move(accept_address_buffer),
      })),
      fields(IoOperationFields {}) {
    begin();
}

IoOperationState::IoOperationState(CompletionSource                                  source,
                                   bytes::BytesMut                                   buffer,
                                   ::alloc::boxed::Box<sys::socket::DatagramMessage> message)
    : source(rstd::move(source)),
      payload(Payload::with<PollOperationKind::RecvMessage>(
          RecvMessage { rstd::move(buffer), rstd::move(message) })),
      fields(IoOperationFields {}) {
    begin();
}

IoOperationState::IoOperationState(CompletionSource                                  source,
                                   bytes::Bytes                                      buffer,
                                   ::alloc::boxed::Box<sys::socket::DatagramMessage> message)
    : source(rstd::move(source)),
      payload(Payload::with<PollOperationKind::SendMessage>(
          SendMessage { rstd::move(buffer), rstd::move(message) })),
      fields(IoOperationFields {}) {
    begin();
}

void IoOperationState::begin() {
    auto active = source.begin_operation();
#if LITO_FEAT_ASYNC_DEBUG
    [[unsafe]] {
        if (active && (! debug::CURRENT || ! debug::CURRENT->enabled())) return;
    }
#else
    if (active) return;
#endif
    auto current = fields.lock().unwrap_unchecked();
#if LITO_FEAT_ASYNC_DEBUG
    observe(*current);
#endif
    if (active) return;
    current->source_active = false;
    current->set_ready(rstd::io::Result<IoCompletion>(Err(
        rstd::io::Error::from_kind(rstd::io::ErrorKind { rstd::io::ErrorKind::NotConnected }))));
}

auto IoOperationState::poll_operation() const -> PollOperation {
    auto attach_source = [this](PollOperation operation) {
        operation.set_source_key(source.source_key());
        return operation;
    };
    switch (payload.which()) {
    case PollOperationKind::Read: {
        auto& read     = payload.as<PollOperationKind::Read>();
        auto  writable = read.buffer.spare_capacity_mut();
        auto  data     = writable.as_byte_ptr();
        auto  length   = read.requested;
        [[unsafe]] {
            return attach_source(
                source.kind() == CompletionSourceKind::Socket
                    ? PollOperation::read_socket(source.as_raw_fd(), data, length)
                    : PollOperation::read(source.as_raw_fd(), data, length, read.offset));
        }
    }
    case PollOperationKind::Write: {
        auto& buffer = payload.as<PollOperationKind::Write>().buffer;
        [[unsafe]] {
            return attach_source(
                source.kind() == CompletionSourceKind::Socket
                    ? PollOperation::write_socket(source.as_raw_fd(), buffer.data(), buffer.len())
                    : PollOperation::write(source.as_raw_fd(), buffer.data(), buffer.len()));
        }
    }
    case PollOperationKind::RecvMessage:
        [[unsafe]] {
            return attach_source(PollOperation::recv_message(
                source.as_raw_fd(),
                payload.as<PollOperationKind::RecvMessage>().message->native_message()));
        }
    case PollOperationKind::SendMessage:
        [[unsafe]] {
            return attach_source(PollOperation::send_message(
                source.as_raw_fd(),
                payload.as<PollOperationKind::SendMessage>().message->native_message()));
        }
    case PollOperationKind::Connect:
        return attach_source(PollOperation::connect_socket(
            source.as_raw_fd(), payload.as<PollOperationKind::Connect>().address));
    case PollOperationKind::Accept: {
        auto& accept = payload.as<PollOperationKind::Accept>();
        auto  accepted =
            accept.socket.is_some() ? accept.socket->as_raw_socket() : os::fd::INVALID_RAW_FD;
        [[unsafe]] {
            return attach_source(PollOperation::accept_socket(source.as_raw_fd(),
                                                              accepted,
                                                              accept.address,
                                                              accept.address_buffer.data(),
                                                              accept.address_buffer.len()));
        }
    }
    }
    rstd::unreachable();
}

auto IoOperationState::finish(PollCompletion completion) const -> rstd::io::Result<IoCompletion> {
    auto flags = completion.flags();
    if (payload.is<PollOperationKind::Accept>()) {
        if (! completion.has_resource()) {
            return Err(rstd::io::error::Error::from_kind(
                rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::InvalidData }));
        }
        auto  resource     = completion.take_resource();
        auto& accept_state = payload.as<PollOperationKind::Accept>();
        auto  accepted     = Option<os::socket::OwnedSocket> {};
        if (accept_state.socket.is_some()) {
            if (accept_state.socket->as_raw_socket() != resource) {
                [[unsafe]] { (void)os::socket::OwnedSocket::from_raw_socket(resource); }
                return Err(rstd::io::error::Error::from_kind(
                    rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::InvalidData }));
            }
            accepted = Some(accept_state.socket.take().unwrap_unchecked());
        } else {
            [[unsafe]] { accepted = Some(os::socket::OwnedSocket::from_raw_socket(resource)); }
        }
        return Ok(IoCompletion { usize(), flags, bytes::Bytes::make(), rstd::move(accepted) });
    }
    auto result = completion.result();
    if (result < isize()) {
        return Err(rstd::io::error::Error::from_kind(
            rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::InvalidData }));
    }
    auto transferred = usize(result.to_primitive());
    if (payload.is<PollOperationKind::RecvMessage>()) {
        auto& read     = payload.as<PollOperationKind::RecvMessage>();
        auto  metadata = read.message->result(transferred);
        if (metadata.is_err()) return Err(rstd::move(metadata).unwrap_err());
        [[unsafe]] { read.buffer.advance_mut_unchecked(transferred); }
        return Ok(IoCompletion { transferred,
                                 flags,
                                 read.return_buffer ? bytes::Bytes {} : read.buffer.freeze(),
                                 None(),
                                 Some(rstd::move(metadata).unwrap()) });
    }
    if (payload.is<PollOperationKind::SendMessage>() &&
        transferred != payload.as<PollOperationKind::SendMessage>().buffer.len())
        return Err(rstd::io::error::Error::from_kind(
            rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::InvalidData }));
    if (payload.is<PollOperationKind::Read>()) {
        auto& read = payload.as<PollOperationKind::Read>();
        if (transferred > read.requested)
            return Err(rstd::io::Error::from_kind(
                rstd::io::ErrorKind { rstd::io::ErrorKind::InvalidData }));
        [[unsafe]] { read.buffer.advance_mut_unchecked(transferred); }
        if (read.return_buffer) {
            return Ok(IoCompletion { transferred, flags, bytes::Bytes {} });
        }
        auto buffer = rstd::move(read.buffer);
        return Ok(IoCompletion { transferred, flags, buffer.freeze() });
    }
    return Ok(IoCompletion { transferred, flags, bytes::Bytes::make() });
}

auto IoOperationState::finish(PollEventData event) const -> rstd::io::Result<IoCompletion> {
    if (event.kind() == PollEventKind::Completion) {
        auto completion = event.take_completion();
        if (completion.is_error()) return Err(completion.take_error());
        return finish(rstd::move(completion));
    }
    if (event.kind() == PollEventKind::BackendError) {
        return Err(event.has_backend_error()
                       ? event.take_backend_error()
                       : rstd::io::error::Error::from_kind(
                             rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::Other }));
    }
    return Err(rstd::io::error::Error::from_kind(
        rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::InvalidData }));
}

auto IoOperationState::required_capability() const noexcept -> PollCapability {
    return source.kind() == CompletionSourceKind::Socket ? PollCapability::SocketCompletion
                                                         : PollCapability::FileCompletion;
}

auto IoOperationState::bind_worker(WorkerHandle current) const -> rstd::io::Result<WorkerHandle> {
    return source.bind_worker(rstd::move(current));
}

#if LITO_FEAT_ASYNC_DEBUG
void IoOperationState::observe(IoOperationFields& fields) {
    [[unsafe]] {
        if (fields.diagnostic.enabled() || ! debug::CURRENT || ! debug::CURRENT->enabled()) return;
    }
    auto source_fields = source.m_state->fields.lock().unwrap_unchecked();
    if (! source_fields->diagnostic.enabled())
        source_fields->diagnostic = debug::current().child(
            debug::Kind::Resource,
            { source.kind() == CompletionSourceKind::File ? "file_source"_str
                                                          : "socket_source"_str });
    ref<str> name = "io"_str;
    switch (payload.which()) {
    case PollOperationKind::Read: name = "read"_str; break;
    case PollOperationKind::Write: name = "write"_str; break;
    case PollOperationKind::Connect: name = "connect"_str; break;
    case PollOperationKind::Accept: name = "accept"_str; break;
    case PollOperationKind::RecvMessage: name = "recv_message"_str; break;
    case PollOperationKind::SendMessage: name = "send_message"_str; break;
    }
    fields.diagnostic = debug::current().child(
        debug::Kind::Operation, { name }, source_fields->diagnostic.target_id());
    release_observation.record = fields.diagnostic;
    fields.publish_ready();
}
#endif

auto IoOperationState::source_state() const -> CompletionSourceArc {
    return source.m_state.clone();
}

void try_submit_completion_source_release(const CompletionSourceArc& state);

void finish_completion_source_activity(CompletionSourceArc state) {
    bool submit_release = false;
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->active_operations == usize()) {
            rstd::panic { "completion source active operation count underflow" };
        }
        --fields->active_operations;
        submit_release = fields->release_requested && fields->active_operations == usize();
    }
    if (submit_release) try_submit_completion_source_release(state);
}

void publish_io_operation_event(const IoOperationArc& state, PollEventData event) {
    auto token  = Option<FacilityCompletionToken> {};
    auto waker  = Option<task::Waker> {};
    auto source = Option<CompletionSourceArc> {};
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->lifecycle == IoOperationLifecycle::Ready ||
            fields->lifecycle == IoOperationLifecycle::Consumed) {
            return;
        }
        fields->set_ready(state->finish(rstd::move(event)));
        token = fields->token.take();
        waker = fields->waker.take();
        if (fields->source_active) {
            fields->source_active = false;
            source                = Some(state->source_state());
        }
    }
    if (source.is_some()) {
        finish_completion_source_activity(rstd::move(source).unwrap_unchecked());
    }
    if (token.is_some()) {
        (void)rstd::move(token).unwrap_unchecked().complete(FacilityEventKind::Ready);
    }
    if (waker.is_some()) {
        rstd::move(waker).unwrap_unchecked().wake();
    }
}

IoOperationState::~IoOperationState() {
    bool active = false;
    {
        auto current           = fields.lock().unwrap_unchecked();
        active                 = current->source_active;
        current->source_active = false;
    }
    if (active) finish_completion_source_activity(source_state());
}

auto completion_source_owner_clone(voidp data) -> RawPollEventOwner;

void finish_completion_source_release(const CompletionSourceArc&     state,
                                      Option<rstd::io::error::Error> error) {
    auto token  = Option<FacilityCompletionToken> {};
    auto waker  = Option<task::Waker> {};
    bool failed = error.is_some();
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->released) return;
        fields->released          = true;
        fields->release_submitted = false;
        fields->release_error     = rstd::move(error);
#if LITO_FEAT_ASYNC_DEBUG
        fields->diagnostic.outcome(failed ? debug::Outcome::Error : debug::Outcome::Success);
        fields->diagnostic.state(debug::State::Released);
#endif
        if (! failed) {
            fields->binding    = None<CompletionSourceBinding>();
            fields->owned_file = None<os::fd::OwnedFd>();
        }
        token = fields->release_token.take();
        waker = fields->release_waker.take();
    }
    if (token.is_some()) {
        (void)rstd::move(token).unwrap_unchecked().complete(failed ? FacilityEventKind::Error
                                                                   : FacilityEventKind::Ready);
    }
    if (waker.is_some()) rstd::move(waker).unwrap_unchecked().wake();
}

void completion_source_owner_dispatch(voidp data, PollEventData event) {
    auto state = [data] {
        [[unsafe]] {
            return CompletionSourceArc::from_raw(
                ::alloc::sync::ArcRaw<CompletionSourceState>::from_raw(data));
        }
    }();
    auto error = Option<rstd::io::error::Error> {};
    if (event.has_backend_error()) {
        error = Some(event.take_backend_error());
    } else if (event.kind() != PollEventKind::SourceReleased) {
        error = Some(rstd::io::error::Error::from_kind(
            rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::InvalidData }));
    }
    finish_completion_source_release(state, rstd::move(error));
    (void)rstd::move(state).into_raw().into_raw();
}

void completion_source_owner_drop(voidp data) {
    [[unsafe]] {
        (void)CompletionSourceArc::from_raw(
            ::alloc::sync::ArcRaw<CompletionSourceState>::from_raw(data));
    }
}

const RawPollEventOwnerVTable COMPLETION_SOURCE_OWNER_VTABLE {
    &completion_source_owner_clone,
    &completion_source_owner_dispatch,
    &completion_source_owner_drop,
};

auto completion_source_owner_clone(voidp data) -> RawPollEventOwner {
    auto state = [data] {
        [[unsafe]] {
            return CompletionSourceArc::from_raw(
                ::alloc::sync::ArcRaw<CompletionSourceState>::from_raw(data));
        }
    }();
    auto cloned = state.clone();
    (void)rstd::move(state).into_raw().into_raw();
    return RawPollEventOwner::from_raw_parts(rstd::move(cloned).into_raw().into_raw(),
                                             rstd::addressof(COMPLETION_SOURCE_OWNER_VTABLE));
}

auto make_completion_source_owner(const CompletionSourceArc& state) -> PollEventOwner {
    auto owned = state.clone();
    [[unsafe]] {
        return PollEventOwner::from_raw(
            RawPollEventOwner::from_raw_parts(rstd::move(owned).into_raw().into_raw(),
                                              rstd::addressof(COMPLETION_SOURCE_OWNER_VTABLE)));
    }
}

void try_submit_completion_source_release(const CompletionSourceArc& state) {
    auto worker             = Option<WorkerHandle> {};
    auto key                = SourceKey {};
    auto fd                 = os::fd::INVALID_RAW_FD;
    bool finish_immediately = false;
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (! fields->release_requested || fields->released || fields->release_submitted ||
            fields->active_operations != usize()) {
            return;
        }
        if (fields->binding.is_none()) {
            finish_immediately = true;
        } else {
            fields->release_submitted = true;
            worker                    = Some(fields->binding->worker.clone());
            key                       = fields->binding->source_key;
            fd                        = state->fd;
        }
    }
    if (finish_immediately) {
        finish_completion_source_release(state, None<rstd::io::error::Error>());
        return;
    }
    auto command =
        PollCommand::release_completion_source(key, fd, make_completion_source_owner(state));
    if (worker->submit_poll(rstd::move(command)).is_err()) {
        finish_completion_source_release(
            state,
            Some(rstd::io::error::Error::from_kind(
                rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::NotConnected })));
    }
}

void store_io_operation_error(const IoOperationArc& state, rstd::io::error::Error error) {
    auto source = Option<CompletionSourceArc> {};
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->lifecycle == IoOperationLifecycle::Ready ||
            fields->lifecycle == IoOperationLifecycle::Consumed) {
            return;
        }
        fields->set_ready(rstd::io::Result<IoCompletion>(Err(rstd::move(error))));
        if (fields->source_active) {
            fields->source_active = false;
            source                = Some(state->source_state());
        }
    }
    if (source.is_some()) {
        finish_completion_source_activity(rstd::move(source).unwrap_unchecked());
    }
}

auto io_operation_owner_clone(voidp data) -> RawPollEventOwner;

void io_operation_owner_dispatch(voidp data, PollEventData event) {
    auto state = [data] {
        [[unsafe]] {
            return IoOperationArc::from_raw(
                ::alloc::sync::ArcRaw<IoOperationState>::from_raw(data));
        }
    }();
    publish_io_operation_event(state, rstd::move(event));
    (void)rstd::move(state).into_raw().into_raw();
}

void io_operation_owner_drop(voidp data) {
    [[unsafe]] {
        (void)IoOperationArc::from_raw(::alloc::sync::ArcRaw<IoOperationState>::from_raw(data));
    }
}

const RawPollEventOwnerVTable IO_OPERATION_OWNER_VTABLE {
    &io_operation_owner_clone,
    &io_operation_owner_dispatch,
    &io_operation_owner_drop,
};

auto io_operation_owner_clone(voidp data) -> RawPollEventOwner {
    auto state = [data] {
        [[unsafe]] {
            return IoOperationArc::from_raw(
                ::alloc::sync::ArcRaw<IoOperationState>::from_raw(data));
        }
    }();
    auto cloned = state.clone();
    (void)rstd::move(state).into_raw().into_raw();
    return RawPollEventOwner::from_raw_parts(rstd::move(cloned).into_raw().into_raw(),
                                             rstd::addressof(IO_OPERATION_OWNER_VTABLE));
}

auto make_io_operation_owner(const IoOperationArc& state) -> PollEventOwner {
    auto owned = state.clone();
    [[unsafe]] {
        return PollEventOwner::from_raw(RawPollEventOwner::from_raw_parts(
            rstd::move(owned).into_raw().into_raw(), rstd::addressof(IO_OPERATION_OWNER_VTABLE)));
    }
}

struct SourceReleaseState {
#if LITO_FEAT_ASYNC_DEBUG
    debug::Recorder diagnostic;
#endif
    Option<CompletionSourceBinding> binding;
    Option<os::fd::OwnedFd>         file;
    Option<os::socket::OwnedSocket> socket;

    explicit SourceReleaseState(CompletionSourceFields& fields) {
#if LITO_FEAT_ASYNC_DEBUG
        diagnostic = fields.diagnostic;
        if (! fields.released) diagnostic.state(debug::State::ReleaseRequested);
#endif
        binding = fields.binding.take();
        file    = fields.owned_file.take();
        socket  = fields.owned_socket.take();
    }

    auto make_owner() -> PollEventOwner;

    void submit(os::fd::RawFd fd) {
        if (binding.is_none()) {
            file   = None<os::fd::OwnedFd>();
            socket = None<os::socket::OwnedSocket>();
#if LITO_FEAT_ASYNC_DEBUG
            diagnostic.state(debug::State::Closed, true);
#endif
            return;
        }
        auto bound = binding.take().unwrap_unchecked();
        auto owner = make_owner();
        (void)bound.worker.submit_poll(
            PollCommand::release_completion_source(bound.source_key, fd, rstd::move(owner)));
    }
};

template<typename T>
struct OwnedSourceRelease {
#if LITO_FEAT_ASYNC_DEBUG
    struct Holder {
        Option<T>       value;
        debug::Recorder diagnostic;
        Holder(T value, debug::Recorder diagnostic)
            : value(Some(rstd::move(value))), diagnostic(rstd::move(diagnostic)) {}
        ~Holder() {
            value = None<T>();
            diagnostic.state(debug::State::Closed, true);
        }
    };
    using Value = Holder;
#else
    using Value = T;
#endif
    using Arc = sync::Arc<Value>;
    static auto clone(voidp data) -> RawPollEventOwner {
        auto owner = [data] {
            [[unsafe]] { return Arc::from_raw(::alloc::sync::ArcRaw<Value>::from_raw(data)); }
        }();
        auto copied = owner.clone();
        (void)rstd::move(owner).into_raw().into_raw();
        return RawPollEventOwner::from_raw_parts(rstd::move(copied).into_raw().into_raw(),
                                                 rstd::addressof(vtable));
    }
    static void dispatch(voidp data, PollEventData event) {
#if LITO_FEAT_ASYNC_DEBUG
        auto owner = [data] {
            [[unsafe]] { return Arc::from_raw(::alloc::sync::ArcRaw<Value>::from_raw(data)); }
        }();
        auto failed = event.has_backend_error() || event.kind() != PollEventKind::SourceReleased;
        owner->diagnostic.outcome(failed ? debug::Outcome::Error : debug::Outcome::Success);
        owner->diagnostic.state(debug::State::Released);
        (void)rstd::move(owner).into_raw().into_raw();
#else
        (void)data;
        (void)event;
#endif
    }
    static void drop(voidp data) {
        [[unsafe]] { (void)Arc::from_raw(::alloc::sync::ArcRaw<Value>::from_raw(data)); }
    }
    inline static const RawPollEventOwnerVTable vtable { &clone, &dispatch, &drop };
    static auto make(T value, const SourceReleaseState& release) -> PollEventOwner {
#if LITO_FEAT_ASYNC_DEBUG
        auto owner = Arc::make(rstd::move(value), release.diagnostic);
#else
        (void)release;
        auto owner = Arc::make(rstd::move(value));
#endif
        [[unsafe]] {
            return PollEventOwner::from_raw(RawPollEventOwner::from_raw_parts(
                rstd::move(owner).into_raw().into_raw(), rstd::addressof(vtable)));
        }
    }
};

auto SourceReleaseState::make_owner() -> PollEventOwner {
    if (file.is_some())
        return OwnedSourceRelease<os::fd::OwnedFd>::make(file.take().unwrap_unchecked(), *this);
    if (socket.is_some())
        return OwnedSourceRelease<os::socket::OwnedSocket>::make(socket.take().unwrap_unchecked(),
                                                                 *this);
#if LITO_FEAT_ASYNC_DEBUG
    if (diagnostic.enabled()) return OwnedSourceRelease<empty>::make(empty {}, *this);
#endif
    return {};
}

CompletionSourceState::~CompletionSourceState() {
    auto release = [&] {
        auto locked = fields.lock().unwrap_unchecked();
        return SourceReleaseState { *locked };
    }();
    release.submit(fd);
}

void completion_source_release_cancel(voidp data) {
    [[unsafe]] {
        auto state = CompletionSourceArc::from_raw(
            ::alloc::sync::ArcRaw<CompletionSourceState>::from_raw(data));
        state->fields.lock().unwrap_unchecked()->release_token = None<FacilityCompletionToken>();
    }
}

void completion_source_release_drop(voidp data) {
    [[unsafe]] {
        (void)CompletionSourceArc::from_raw(
            ::alloc::sync::ArcRaw<CompletionSourceState>::from_raw(data));
    }
}

const RawFacilityCancellationVTable COMPLETION_SOURCE_RELEASE_CANCELLATION_VTABLE {
    &completion_source_release_cancel,
    &completion_source_release_drop,
};

auto make_completion_source_release_cancellation(const CompletionSourceArc& state,
                                                 FacilityToken token) -> FacilityCancellation {
    auto owned = state.clone();
    [[unsafe]] {
        return FacilityCancellation::from_raw(
            token,
            RawFacilityCancellation::from_raw_parts(
                rstd::move(owned).into_raw().into_raw(),
                rstd::addressof(COMPLETION_SOURCE_RELEASE_CANCELLATION_VTABLE)));
    }
}

#if LITO_FEAT_ASYNC_DEBUG
void CompletionSourceRelease::observe(CompletionSourceFields& fields) {
    if (! fields.diagnostic.enabled())
        fields.diagnostic =
            debug::current().child(debug::Kind::Resource, { "completion_source"_str });
    if (! fields.released) fields.diagnostic.state(debug::State::ReleaseRequested);
    debug_wait_.begin("source_release"_str, fields.diagnostic.target_id(), {});
}
#endif

CompletionSourceRelease::CompletionSourceRelease(CompletionSourceArc state)
    : m_state(rstd::move(state)) {
}

CompletionSourceRelease::CompletionSourceRelease(CompletionSourceRelease&& other) noexcept
    :
#if LITO_FEAT_ASYNC_DEBUG
      debug_wait_(rstd::move(other.debug_wait_)),
#endif
      m_state(rstd::move(other.m_state)),
      m_completed(rstd::exchange(other.m_completed, true)),
      m_polling(rstd::exchange(other.m_polling, false)) {
}

auto CompletionSourceRelease::operator=(CompletionSourceRelease&& other) noexcept
    -> CompletionSourceRelease& {
    if (this != &other) {
        clear_waker();
#if LITO_FEAT_ASYNC_DEBUG
        debug_wait_ = rstd::move(other.debug_wait_);
#endif
        m_state     = rstd::move(other.m_state);
        m_completed = rstd::exchange(other.m_completed, true);
        m_polling   = rstd::exchange(other.m_polling, false);
    }
    return *this;
}

CompletionSourceRelease::~CompletionSourceRelease() {
    clear_waker();
}

auto CompletionSourceRelease::advance(AwaitContext& cx) -> AwaitTransition {
    if (cx.execution_domain() == ExecutionDomainKind::ExternalExecutor) {
        return AwaitTransition::return_to_owner();
    }
    if (m_completed) rstd::panic { "completion source release advanced after completion" };
    if (m_polling) rstd::panic { "completion source release cannot mix poll and direct await" };
    {
        auto fields = m_state->fields.lock().unwrap_unchecked();
#if LITO_FEAT_ASYNC_DEBUG
        observe(*fields);
#endif
        fields->release_requested = true;
        if (fields->released ||
            (fields->active_operations == usize() && fields->binding.is_none())) {
            fields->released = true;
#if LITO_FEAT_ASYNC_DEBUG
            fields->diagnostic.state(debug::State::Released);
            debug_wait_.reset();
#endif
            m_completed = true;
            return AwaitTransition::continue_();
        }
    }
    return AwaitTransition::submit_completion(IO_SOURCE_RELEASE_FACILITY_ID);
}

auto CompletionSourceRelease::submit_completion(FacilityCompletionToken token)
    -> FacilityCompletionSubmitResult {
    auto identity = token.token();
    bool ready    = false;
    {
        auto fields = m_state->fields.lock().unwrap_unchecked();
        if (! fields->release_requested || fields->release_token.is_some()) {
            return FacilityCompletionSubmitResult::rejected(rstd::move(token));
        }
        ready                 = fields->released;
        fields->release_token = Some(rstd::move(token));
    }
    if (ready) {
        auto completed = Option<FacilityCompletionToken> {};
        auto failed    = false;
        {
            auto fields = m_state->fields.lock().unwrap_unchecked();
            failed      = fields->release_error.is_some();
            completed   = fields->release_token.take();
        }
        (void)rstd::move(completed).unwrap_unchecked().complete(failed ? FacilityEventKind::Error
                                                                       : FacilityEventKind::Ready);
    } else {
        try_submit_completion_source_release(m_state);
    }
    return FacilityCompletionSubmitResult::accepted(
        make_completion_source_release_cancellation(m_state, identity));
}

auto CompletionSourceRelease::complete_facility(FacilityEvent&) -> bool {
    return m_state->fields.lock().unwrap_unchecked()->released;
}

auto CompletionSourceRelease::take_output() -> Output {
    if (! m_completed) {
        rstd::panic { "completion source release output taken before completion" };
    }
#if LITO_FEAT_ASYNC_DEBUG
    debug_wait_.reset();
#endif
    auto fields = m_state->fields.lock().unwrap_unchecked();
    if (fields->release_error.is_some()) {
        return Err(fields->release_error.take().unwrap_unchecked());
    }
    return Ok(empty {});
}

auto CompletionSourceRelease::poll(mut_ref<CompletionSourceRelease> self, task::Context& cx)
    -> task::Poll<Output> {
    if (self->m_completed) rstd::panic { "completion source release polled after completion" };
    self->m_polling = true;
    {
        auto fields = self->m_state->fields.lock().unwrap_unchecked();
        if (fields->release_token.is_some()) {
            rstd::panic { "completion source release cannot mix direct await and poll" };
        }
#if LITO_FEAT_ASYNC_DEBUG
        self->observe(*fields);
#endif
        fields->release_requested = true;
        if (! fields->released) fields->release_waker = Some(cx.waker().clone());
    }
    try_submit_completion_source_release(self->m_state);
    {
        auto fields = self->m_state->fields.lock().unwrap_unchecked();
        if (! fields->released) return task::Poll<Output>::Pending();
        self->m_completed = true;
    }
    self->clear_waker();
    return task::Poll<Output>::Ready(self->take_output());
}

void CompletionSourceRelease::clear_waker() {
    if (! m_state || ! m_polling) return;
    auto waker = Option<task::Waker> {};
    {
        auto fields = m_state->fields.lock().unwrap_unchecked();
        waker       = fields->release_waker.take();
    }
}

auto CompletionSource::release() && -> CompletionSourceRelease {
    return CompletionSourceRelease { rstd::move(m_state) };
}

void request_io_operation_cancel(const IoOperationArc& state) {
    auto worker = Option<WorkerHandle> {};
    auto key    = Option<OperationKey> {};
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->lifecycle == IoOperationLifecycle::Ready ||
            fields->lifecycle == IoOperationLifecycle::Consumed || fields->cancel_requested) {
            return;
        }
        fields->cancel_requested = true;
#if LITO_FEAT_ASYNC_DEBUG
        fields->diagnostic.cancel();
#endif
        if (fields->worker.is_some() && fields->key.is_some()) {
            worker = Some(fields->worker->clone());
            key    = fields->key;
        }
    }
    if (worker.is_some() && key.is_some()) {
        auto command = PollCommand::cancel_operation(*key);
        if (CURRENT_RUNTIME != nullptr && CURRENT_RUNTIME_WORKER_CONTEXT != nullptr) {
            [[unsafe]] {
                auto current = CURRENT_RUNTIME->current_poll_worker();
                if (current.is_ok() && worker->is_same(*current)) {
                    (void)CURRENT_RUNTIME->defer_current_poll(rstd::move(command));
                    return;
                }
            }
        }
        (void)worker->submit_poll(rstd::move(command));
    }
}

void io_operation_cancellation_cancel(voidp data) {
    [[unsafe]] {
        request_io_operation_cancel(
            IoOperationArc::from_raw(::alloc::sync::ArcRaw<IoOperationState>::from_raw(data)));
    }
}

void io_operation_cancellation_drop(voidp data) {
    [[unsafe]] {
        (void)IoOperationArc::from_raw(::alloc::sync::ArcRaw<IoOperationState>::from_raw(data));
    }
}

const RawFacilityCancellationVTable IO_OPERATION_CANCELLATION_VTABLE {
    &io_operation_cancellation_cancel,
    &io_operation_cancellation_drop,
};

auto make_io_operation_cancellation(const IoOperationArc& state, FacilityToken token)
    -> FacilityCancellation {
    auto owned = state.clone();
    [[unsafe]] {
        return FacilityCancellation::from_raw(
            token,
            RawFacilityCancellation::from_raw_parts(
                rstd::move(owned).into_raw().into_raw(),
                rstd::addressof(IO_OPERATION_CANCELLATION_VTABLE)));
    }
}

enum class IoOperationSubmitStatus
{
    Accepted,
    Rejected,
    Unsupported,
};

auto ensure_io_operation_submitted(const IoOperationArc& state) -> IoOperationSubmitStatus {
    {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->lifecycle != IoOperationLifecycle::Created) {
            return fields->lifecycle == IoOperationLifecycle::Submitted
                       ? IoOperationSubmitStatus::Accepted
                       : IoOperationSubmitStatus::Rejected;
        }
    }

    if (CURRENT_RUNTIME == nullptr) {
        rstd::panic { "async::IoOperation started without an async runtime" };
    }
    if (state->source.kind() != CompletionSourceKind::File &&
        state->payload.is<PollOperationKind::Read>() &&
        state->payload.as<PollOperationKind::Read>().offset.is_some()) {
        store_io_operation_error(state,
                                 rstd::io::error::Error::from_kind(rstd::io::error::ErrorKind {
                                     rstd::io::error::ErrorKind::InvalidInput }));
        return IoOperationSubmitStatus::Rejected;
    }
    bool io_enabled;
    [[unsafe]] { io_enabled = CURRENT_RUNTIME->io_enabled(); }
    if (! io_enabled) {
        store_io_operation_error(state,
                                 rstd::io::error::Error::from_kind(rstd::io::error::ErrorKind {
                                     rstd::io::error::ErrorKind::Unsupported }));
        return IoOperationSubmitStatus::Unsupported;
    }
    if (! has_current_runtime_worker()) {
        store_io_operation_error(state,
                                 rstd::io::error::Error::from_kind(rstd::io::error::ErrorKind {
                                     rstd::io::error::ErrorKind::NotConnected }));
        return IoOperationSubmitStatus::Rejected;
    }

    auto current_result = [] {
        [[unsafe]] { return CURRENT_RUNTIME->current_poll_worker(); }
    }();
    if (current_result.is_err()) {
        store_io_operation_error(state, rstd::move(current_result).unwrap_err_unchecked());
        return IoOperationSubmitStatus::Rejected;
    }
    auto current = rstd::move(current_result).unwrap_unchecked();
    auto bound   = state->bind_worker(current.clone());
    if (bound.is_err()) {
        store_io_operation_error(state, rstd::move(bound).unwrap_err());
        return IoOperationSubmitStatus::Rejected;
    }
    auto worker = rstd::move(bound).unwrap();
    if (! worker.poll_capabilities().contains(state->required_capability())) {
        store_io_operation_error(state,
                                 rstd::io::error::Error::from_kind(rstd::io::error::ErrorKind {
                                     rstd::io::error::ErrorKind::Unsupported }));
        return IoOperationSubmitStatus::Unsupported;
    }

    auto local   = worker.is_same(current);
    auto key     = OperationKey {};
    auto command = Option<PollCommand> {};
    if (local) {
        auto reserved = [&] {
            [[unsafe]] {
                return CURRENT_RUNTIME->reserve_current_operation(make_io_operation_owner(state));
            }
        }();
        if (reserved.is_err()) {
            store_io_operation_error(state, rstd::move(reserved).unwrap_err_unchecked());
            return IoOperationSubmitStatus::Rejected;
        }
        key     = rstd::move(reserved).unwrap_unchecked();
        command = Some(PollCommand::submit_operation(key, state->poll_operation()));
    } else {
        key     = worker.allocate_operation_key();
        command = Some(PollCommand::submit_remote_operation(
            key, state->poll_operation(), make_io_operation_owner(state)));
    }
    auto submitted = [&]() -> Result<empty, PollCommand> {
        auto fields = state->fields.lock().unwrap_unchecked();
        if (fields->lifecycle != IoOperationLifecycle::Created) {
            return Err(rstd::move(command).unwrap_unchecked());
        }
        fields->worker    = Some(worker.clone());
        fields->key       = Some(key);
        fields->lifecycle = IoOperationLifecycle::Submitted;
#if LITO_FEAT_ASYNC_DEBUG
        fields->diagnostic.state(
            debug::State::Submitted, false, worker.id().as_usize().to_primitive());
#endif
        auto result = [&] {
            if (! local) return worker.submit_poll(rstd::move(command).unwrap_unchecked());
            [[unsafe]] {
                return CURRENT_RUNTIME->defer_current_poll(rstd::move(command).unwrap_unchecked());
            }
        }();
        if (result.is_err()) {
            fields->worker = None<WorkerHandle>();
            fields->key    = None<OperationKey>();
        } else if (fields->cancel_requested) {
            auto cancel = PollCommand::cancel_operation(key);
            if (local) {
                [[unsafe]] { (void)CURRENT_RUNTIME->defer_current_poll(rstd::move(cancel)); }
            } else {
                (void)worker.submit_poll(rstd::move(cancel));
            }
        }
        return result;
    }();
    if (submitted.is_err()) {
        if (local) {
            [[unsafe]] { CURRENT_RUNTIME->abandon_current_operation(key); }
        } else {
            auto rejected = rstd::move(submitted).unwrap_err_unchecked();
            auto event    = rstd::move(rejected).into_error_event(rstd::io::error::Error::from_kind(
                rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::NotConnected }));
            event.dispatch();
        }
        if (local) {
            store_io_operation_error(state,
                                     rstd::io::error::Error::from_kind(rstd::io::error::ErrorKind {
                                         rstd::io::error::ErrorKind::NotConnected }));
        }
        return IoOperationSubmitStatus::Rejected;
    }
    return IoOperationSubmitStatus::Accepted;
}

IoOperation::IoOperation(IoOperationArc state): m_state(rstd::move(state)) {
}

auto IoOperation::attach_consumer(IoOperationConsumer consumer, Option<task::Waker> waker)
    -> IoOperationLifecycle {
    auto fields = m_state->fields.lock().unwrap_unchecked();
#if LITO_FEAT_ASYNC_DEBUG
    m_state->observe(*fields);
    debug_wait_.begin("io"_str, fields->diagnostic.target_id(), {});
#endif
    if (fields->consumer == IoOperationConsumer::None) {
        fields->consumer = consumer;
    } else if (fields->consumer != consumer) {
        rstd::panic { "async::IoOperation cannot mix direct await and Future poll" };
    }
    if (consumer == IoOperationConsumer::Poll && fields->lifecycle != IoOperationLifecycle::Ready &&
        fields->lifecycle != IoOperationLifecycle::Consumed) {
        fields->waker = rstd::move(waker);
    }
    return fields->lifecycle;
}

auto IoOperation::take_result() -> Output {
    auto fields = m_state->fields.lock().unwrap_unchecked();
    if (fields->lifecycle != IoOperationLifecycle::Ready || fields->result.is_none()) {
        rstd::panic { "async::IoOperation output taken before completion" };
    }
    fields->lifecycle = IoOperationLifecycle::Consumed;
#if LITO_FEAT_ASYNC_DEBUG
    fields->diagnostic.state(debug::State::Consumed);
    debug_wait_.reset();
#endif
    return fields->result.take().unwrap_unchecked();
}

void IoOperation::cancel() {
    if (! m_state || m_completed) return;
    {
        auto fields   = m_state->fields.lock().unwrap_unchecked();
        fields->waker = None<task::Waker>();
    }
    request_io_operation_cancel(m_state);
}

auto IoOperation::operator=(IoOperation&& other) noexcept -> IoOperation& {
    if (this != &other) {
        cancel();
#if LITO_FEAT_ASYNC_DEBUG
        debug_wait_ = rstd::move(other.debug_wait_);
#endif
        m_state     = rstd::move(other.m_state);
        m_completed = rstd::exchange(other.m_completed, false);
    }
    return *this;
}

IoOperation::~IoOperation() {
    cancel();
}

auto IoOperation::take_poll_waker() -> Option<task::Waker> {
    auto fields = m_state->fields.lock().unwrap_unchecked();
    return fields->waker.take();
}

auto IoOperation::read(const CompletionSource& source, usize len) -> IoOperation {
    return IoOperation { IoOperationArc::make(source.clone(), len) };
}

auto IoOperation::read_at(const CompletionSource& source, usize len, u64 offset) -> IoOperation {
    return IoOperation { IoOperationArc::make(source.clone(), len, Some(offset)) };
}

auto IoOperation::read_into(const CompletionSource& source, bytes::BytesMut buffer) -> IoOperation {
    buffer.clear();
    auto empty = buffer.capacity() == usize();
    auto state = IoOperationArc::make(source.clone(), rstd::move(buffer));
    if (empty)
        store_io_operation_error(
            state,
            rstd::io::Error::from_kind(rstd::io::ErrorKind { rstd::io::ErrorKind::InvalidInput }));
    return IoOperation { rstd::move(state) };
}

auto IoOperation::take_read_buffer() -> bytes::BytesMut {
    auto fields = m_state->fields.lock().unwrap_unchecked();
    if (fields->lifecycle != IoOperationLifecycle::Consumed ||
        ! m_state->payload.is<PollOperationKind::Read>() ||
        ! m_state->payload.as<PollOperationKind::Read>().return_buffer)
        rstd::panic { "read buffer taken before completion or more than once" };
    auto& read         = m_state->payload.as<PollOperationKind::Read>();
    read.return_buffer = false;
    return rstd::move(read.buffer);
}

auto IoOperation::write(const CompletionSource& source, bytes::Bytes data) -> IoOperation {
    return IoOperation { IoOperationArc::make(source.clone(), rstd::move(data)) };
}

auto IoOperation::recv_datagram_into(const CompletionSource& source,
                                     bytes::BytesMut         buffer,
                                     net::SocketAddr         local) -> IoOperation {
    buffer.clear();
    auto writable = buffer.spare_capacity_mut();
    auto length   = rstd::min(writable.len(), usize(65535));
    auto message  = [&] {
        [[unsafe]] {
            return ::alloc::boxed::Box<sys::socket::DatagramMessage>::make(
                writable.as_byte_ptr(), length, local);
        }
    }();
    auto state = IoOperationArc::make(source.clone(), rstd::move(buffer), rstd::move(message));
    state->payload.as<PollOperationKind::RecvMessage>().return_buffer = true;
    if (source.kind() != CompletionSourceKind::Socket)
        store_io_operation_error(
            state,
            rstd::io::Error::from_kind(rstd::io::ErrorKind { rstd::io::ErrorKind::InvalidInput }));
    return IoOperation { rstd::move(state) };
}

auto IoOperation::take_datagram_buffer() -> bytes::BytesMut {
    auto fields = m_state->fields.lock().unwrap_unchecked();
    if (fields->lifecycle != IoOperationLifecycle::Consumed ||
        ! m_state->payload.is<PollOperationKind::RecvMessage>() ||
        ! m_state->payload.as<PollOperationKind::RecvMessage>().return_buffer)
        rstd::panic { "datagram buffer taken before completion or more than once" };
    auto& receive         = m_state->payload.as<PollOperationKind::RecvMessage>();
    receive.return_buffer = false;
    return rstd::move(receive.buffer);
}

auto IoOperation::recv_datagram(const CompletionSource& source, usize length, net::SocketAddr local)
    -> rstd::io::Result<IoOperation> {
    if (source.kind() != CompletionSourceKind::Socket || length > usize(65535))
        return Err(rstd::io::error::Error::from_kind(
            rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::InvalidInput }));
    auto operation = recv_datagram_into(source, bytes::BytesMut::with_capacity(length), local);
    operation.m_state->payload.as<PollOperationKind::RecvMessage>().return_buffer = false;
    return Ok(rstd::move(operation));
}

auto IoOperation::send_datagram(const CompletionSource& source,
                                bytes::Bytes            data,
                                net::DatagramTarget     target,
                                net::SocketAddr         local) -> rstd::io::Result<IoOperation> {
    if (source.kind() != CompletionSourceKind::Socket || data.len() > usize(65535))
        return Err(rstd::io::error::Error::from_kind(
            rstd::io::error::ErrorKind { rstd::io::error::ErrorKind::InvalidInput }));
    auto message = [&] {
        [[unsafe]] {
            return ::alloc::boxed::Box<sys::socket::DatagramMessage>::make(
                const_cast<byte*>(data.data()), data.len(), local);
        }
    }();
    auto prepared = message->prepare_send(rstd::move(target));
    if (prepared.is_err()) return Err(rstd::move(prepared).unwrap_err());
    return Ok(IoOperation {
        IoOperationArc::make(source.clone(), rstd::move(data), rstd::move(message)) });
}

auto IoOperation::connect(const CompletionSource& source, net::SocketAddr address) -> IoOperation {
    return IoOperation { IoOperationArc::make(source.clone(), address) };
}

auto IoOperation::accept(const CompletionSource&         source,
                         net::SocketAddr                 address,
                         Option<os::socket::OwnedSocket> accepted_socket,
                         usize                           address_buffer_size) -> IoOperation {
    auto buffer = bytes::BytesMut::with_capacity(address_buffer_size);
    buffer.resize(address_buffer_size, u8 {});
    return IoOperation { IoOperationArc::make(
        source.clone(), address, rstd::move(accepted_socket), rstd::move(buffer)) };
}

auto IoOperation::advance(AwaitContext& cx) -> AwaitTransition {
    if (cx.execution_domain() == ExecutionDomainKind::ExternalExecutor) {
        return AwaitTransition::return_to_owner();
    }
    if (m_completed) rstd::panic { "async::IoOperation advanced after completion" };
    auto lifecycle = attach_consumer(IoOperationConsumer::Direct);
    if (lifecycle == IoOperationLifecycle::Ready) {
        m_completed = true;
        return AwaitTransition::continue_();
    }
    if (lifecycle == IoOperationLifecycle::Consumed) {
        rstd::panic { "async::IoOperation advanced after result consumption" };
    }
    if (lifecycle == IoOperationLifecycle::Submitted) return AwaitTransition::suspend();
    return AwaitTransition::submit_completion(IO_COMPLETION_FACILITY_ID);
}

auto IoOperation::submit_completion(FacilityCompletionToken token)
    -> FacilityCompletionSubmitResult {
    auto identity = token.token();
    {
        auto fields = m_state->fields.lock().unwrap_unchecked();
        if (fields->consumer != IoOperationConsumer::Direct ||
            fields->lifecycle != IoOperationLifecycle::Created || fields->token.is_some()) {
            return FacilityCompletionSubmitResult::rejected(rstd::move(token));
        }
        fields->token = Some(rstd::move(token));
    }

    auto submitted = ensure_io_operation_submitted(m_state);
    if (submitted == IoOperationSubmitStatus::Accepted) {
        return FacilityCompletionSubmitResult::accepted(
            make_io_operation_cancellation(m_state, identity));
    }

    auto returned = Option<FacilityCompletionToken> {};
    {
        auto fields = m_state->fields.lock().unwrap_unchecked();
        returned    = fields->token.take();
    }
    if (submitted == IoOperationSubmitStatus::Unsupported) {
        return FacilityCompletionSubmitResult::unsupported(rstd::move(returned).unwrap_unchecked());
    }
    return FacilityCompletionSubmitResult::rejected(rstd::move(returned).unwrap_unchecked());
}

auto IoOperation::complete_facility(FacilityEvent& event) -> bool {
    if (m_completed) return false;
    {
        auto fields = m_state->fields.lock().unwrap_unchecked();
        if (fields->consumer != IoOperationConsumer::Direct) return false;
        if (fields->lifecycle == IoOperationLifecycle::Ready) return true;
        if (fields->lifecycle == IoOperationLifecycle::Consumed) return false;
    }
    auto kind = event.kind() == FacilityEventKind::Canceled
                    ? rstd::io::error::ErrorKind::Interrupted
                    : rstd::io::error::ErrorKind::NotConnected;
    store_io_operation_error(
        m_state, rstd::io::error::Error::from_kind(rstd::io::error::ErrorKind { kind }));
    return true;
}

auto IoOperation::take_output() -> Output {
    if (! m_completed) {
        rstd::panic { "async::IoOperation output taken before completion" };
    }
    return take_result();
}

auto IoOperation::poll(mut_ref<IoOperation> self, task::Context& cx) -> task::Poll<Output> {
    auto& operation = *self;
    if (operation.m_completed) {
        rstd::panic { "async::IoOperation polled after completion" };
    }

    if (CURRENT_RUNTIME == nullptr) {
        rstd::panic { "async::IoOperation polled without an async runtime" };
    }
    auto lifecycle = operation.attach_consumer(IoOperationConsumer::Poll, Some(cx.waker().clone()));
    if (lifecycle == IoOperationLifecycle::Ready) {
        operation.m_completed = true;
        return task::Poll<Output>::Ready(operation.take_result());
    }
    if (lifecycle == IoOperationLifecycle::Consumed) {
        rstd::panic { "async::IoOperation polled after result consumption" };
    }

    if (lifecycle == IoOperationLifecycle::Created) {
        (void)ensure_io_operation_submitted(operation.m_state);
    }
    lifecycle = operation.attach_consumer(IoOperationConsumer::Poll, Some(cx.waker().clone()));
    if (lifecycle == IoOperationLifecycle::Ready) {
        operation.m_completed = true;
        return task::Poll<Output>::Ready(operation.take_result());
    }
    return task::Poll<Output>::Pending();
}

} // namespace rstd::async
