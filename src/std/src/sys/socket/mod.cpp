module;
#include <rstd/macro.hpp>
#if RSTD_OS_WINDOWS
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <netinet/in.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/uio.h>
#endif
module rstd.sys.socket;

using namespace rstd::prelude;
using namespace rstd::literals;
using ::alloc::string::String;
using ::alloc::vec::Vec;
using rstd::ffi::CStr;
using rstd::net::LookupError;

namespace rstd::sys::socket
{
auto set_nonblocking(RawSocket socket, bool enabled) -> IOResult<empty> {
    return platform::set_nonblocking(socket, enabled);
}

auto tcp(SocketAddr const& addr) -> IOResult<OwnedSocket> {
    return platform::tcp(addr);
}

#if RSTD_OS_LINUX
constexpr auto fd_control_size = CMSG_SPACE(max_unix_fds.to_primitive() * sizeof(int));

auto recv_with_fds(RawSocket             socket,
                   mut_ref<byte[]>       buffer,
                   usize                 maximum_fds,
                   Vec<os::fd::OwnedFd>& fds) -> IOResult<usize> {
    if (buffer.is_empty() || maximum_fds > max_unix_fds || ! fds.is_empty())
        return Err(Error::from_kind(ErrorKind { ErrorKind::InvalidInput }));

    ::iovec                          bytes { buffer.as_raw_ptr(), buffer.len().to_primitive() };
    alignas(::cmsghdr) unsigned char control[fd_control_size];
    ::msghdr                         message {};
    message.msg_iov     = &bytes;
    message.msg_iovlen  = 1;
    message.msg_control = control;
    // CMSG_SPACE may fit one more fd in padding on 64-bit hosts.
    message.msg_controllen =
        maximum_fds == usize() ? 0 : CMSG_LEN(maximum_fds.to_primitive() * sizeof(int));
    [[unsafe]] {
        ssize_t received;
        do {
            received = ::recvmsg(socket, &message, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
        } while (received < 0 && errno == EINTR);
        if (received < 0) return Err(Error::last_os_error());

        // MSG_CTRUNC can still install a prefix of the descriptors.
        for (auto* h = CMSG_FIRSTHDR(&message); h; h = CMSG_NXTHDR(&message, h)) {
            if (h->cmsg_level != SOL_SOCKET) continue;
            if (h->cmsg_type != SCM_RIGHTS
#ifdef SCM_PIDFD
                && h->cmsg_type != SCM_PIDFD
#endif
            )
                continue;
            const auto count = (h->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            for (size_t i = 0; i < count; ++i) {
                int fd;
                __builtin_memcpy(&fd, CMSG_DATA(h) + i * sizeof(int), sizeof(fd));
                auto owned = os::fd::OwnedFd::from_raw_fd(fd);
                if (h->cmsg_type == SCM_RIGHTS) fds.push(rstd::move(owned));
            }
        }
        if (message.msg_flags & (MSG_CTRUNC | MSG_TRUNC)) {
            fds.clear();
            return Err(Error::from_kind(ErrorKind { ErrorKind::InvalidData }));
        }
        return Ok(usize(received));
    }
}

auto send_with_fds(RawSocket                                  socket,
                   slice<byte>                                buffer,
                   slice<::alloc::sync::Arc<os::fd::OwnedFd>> fds) -> IOResult<usize> {
    if (buffer.is_empty() || fds.len() > max_unix_fds)
        return Err(Error::from_kind(ErrorKind { ErrorKind::InvalidInput }));

    alignas(::cmsghdr) unsigned char control[fd_control_size] {};
    ::msghdr                         message {};
    [[unsafe]] {
        ::iovec bytes { const_cast<byte*>(buffer.as_raw_ptr()), buffer.len().to_primitive() };
        message.msg_iov    = &bytes;
        message.msg_iovlen = 1;
        if (! fds.is_empty()) {
            const auto size        = fds.len().to_primitive() * sizeof(int);
            message.msg_control    = control;
            message.msg_controllen = CMSG_SPACE(size);
            auto* h                = CMSG_FIRSTHDR(&message);
            h->cmsg_level          = SOL_SOCKET;
            h->cmsg_type           = SCM_RIGHTS;
            h->cmsg_len            = CMSG_LEN(size);
            for (usize i {}; i < fds.len(); ++i) {
                const auto& owned = fds[i];
                if (! owned || ! owned->is_open())
                    return Err(Error::from_kind(ErrorKind { ErrorKind::InvalidInput }));
                const int fd = owned->as_raw_fd();
                __builtin_memcpy(CMSG_DATA(h) + i.to_primitive() * sizeof(fd), &fd, sizeof(fd));
            }
        }
        ssize_t sent;
        do {
            sent = ::sendmsg(socket, &message, MSG_DONTWAIT | MSG_NOSIGNAL);
        } while (sent < 0 && errno == EINTR);
        if (sent < 0) return Err(Error::last_os_error());
        return Ok(usize(sent));
    }
}
#endif

#if RSTD_OS_UNIX
auto unix_stream() -> IOResult<OwnedSocket> {
    return platform::unix_stream();
}
auto connect_unix(RawSocket socket, slice<byte> name, bool abstract) -> IOResult<empty> {
    return platform::connect_unix(socket, name, abstract);
}
#endif

auto prepare_accept(SocketAddr const& addr) -> IOResult<Option<OwnedSocket>> {
    return platform::prepare_accept(addr);
}

auto accept_address_buffer_size() noexcept -> usize {
    return platform::accept_address_buffer_size();
}

auto set_reuseaddr(RawSocket socket, bool enabled) -> IOResult<empty> {
    return platform::set_reuseaddr(socket, enabled);
}

auto set_nodelay(RawSocket socket, bool enabled) -> IOResult<empty> {
    return platform::set_nodelay(socket, enabled);
}

auto set_keepalive(RawSocket socket, bool enabled, Option<u32> idle, Option<u32> interval)
    -> IOResult<empty> {
    return platform::set_keepalive(socket, enabled, idle, interval);
}
auto keepalive(RawSocket socket) -> IOResult<bool> {
    return platform::keepalive(socket);
}

auto keepalive_timing_supported() -> bool {
    return platform::keepalive_timing_supported();
}

auto bind(RawSocket socket, SocketAddr const& addr) -> IOResult<empty> {
    return platform::bind(socket, addr);
}

auto listen(RawSocket socket, i32 backlog) -> IOResult<empty> {
    return platform::listen(socket, backlog);
}

auto connect(RawSocket socket, SocketAddr const& addr) -> IOResult<empty> {
    return platform::connect(socket, addr);
}

auto accept(RawSocket socket) -> IOResult<tuple<OwnedSocket, SocketAddr>> {
    return platform::accept(socket);
}

auto recv(RawSocket socket, mut_ref<byte[]> buf) -> IOResult<usize> {
    return platform::recv(socket, buf);
}

auto send(RawSocket socket, slice<byte> buf) -> IOResult<usize> {
    return platform::send(socket, buf);
}

auto shutdown_write(RawSocket socket) -> IOResult<empty> {
    return platform::shutdown_write(socket);
}

auto shutdown_both(RawSocket socket) -> IOResult<empty> {
    return platform::shutdown_both(socket);
}

auto take_error(RawSocket socket) -> IOResult<Option<Error>> {
    return platform::take_error(socket);
}

auto local_addr(RawSocket socket) -> IOResult<SocketAddr> {
    return platform::local_addr(socket);
}

auto peer_addr(RawSocket socket) -> IOResult<SocketAddr> {
    return platform::peer_addr(socket);
}
} // namespace rstd::sys::socket

namespace rstd::sys::socket
{
struct LookupAddresses {
    addrinfo* list {};
    LookupAddresses()                                          = default;
    LookupAddresses(const LookupAddresses&)                    = delete;
    auto operator=(const LookupAddresses&) -> LookupAddresses& = delete;
    ~LookupAddresses() {
        if (list) ::freeaddrinfo(list);
    }
};

auto lookup_host(ref<CStr> host, u16 port) -> Result<Vec<SocketAddr>, LookupError> {
#if RSTD_OS_WINDOWS
    auto started = platform::ensure_started();
    if (started.is_err())
        return Err(LookupError { i32(),
                                 String::make("Winsock initialization failed"_str),
                                 Some(rstd::move(started).unwrap_err()) });
#endif
    addrinfo hints {};
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* list    = nullptr;
    auto      code    = ::getaddrinfo(host.as_ptr(), nullptr, &hints, &list);
    if (code != 0) {
        Option<Error> cause;
#if RSTD_OS_WINDOWS
        auto text = ::gai_strerrorA(code);
#else
        if (code == EAI_SYSTEM) {
            [[unsafe]] { cause = Some(Error::from_raw_os_error(i32(errno))); }
        }
        auto text = ::gai_strerror(code);
#endif
        auto message = "name lookup failed"_str;
        if (text) {
            [[unsafe]] {
                message = CStr::from_ptr(text).to_str().unwrap_or("name lookup failed"_str);
            }
        }
        return Err(LookupError { i32(code), String::make(message), rstd::move(cause) });
    }
    LookupAddresses addresses;
    addresses.list = list;
    Vec<SocketAddr> result;
    for (auto p = addresses.list; p;) {
        auto address = [&] {
            [[unsafe]] {
                auto current = p;
                p            = p->ai_next;
                return platform::addr_from_native(current->ai_addr, current->ai_addrlen);
            }
        }();
        if (address.is_err()) continue;
        auto value     = address->with_port(port);
        bool duplicate = false;
        for (const auto& previous : result) {
            if (previous == value) {
                duplicate = true;
                break;
            }
        }
        if (! duplicate) result.push(rstd::move(value));
    }
    if (result.is_empty())
        return Err(LookupError { i32(), String::make("no stream addresses"_str), {} });
    return Ok(rstd::move(result));
}
} // namespace rstd::sys::socket
