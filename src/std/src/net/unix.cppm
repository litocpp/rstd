module;
#include <rstd/macro.hpp>
export module rstd:net.unix;
export import :net.socket_stream;
#if RSTD_OS_LINUX
import rstd.alloc;
import rstd.os.fd;
import rstd.sys.socket;
#endif
#if RSTD_OS_UNIX
namespace rstd::net
{
struct UnixConnectState;
}
export namespace rstd::net
{
#if RSTD_OS_LINUX
struct UnixReceive {
    bytes::Bytes                       data;
    ::alloc::vec::Vec<os::fd::OwnedFd> fds;
};
#endif
class UnixConnect;
class UnixStream {
    friend class UnixConnect;
    SocketStream stream_;
    explicit UnixStream(SocketStream stream): stream_(rstd::move(stream)) {}

public:
    UnixStream(UnixStream&&) noexcept                           = default;
    auto        operator=(UnixStream&&) noexcept -> UnixStream& = default;
    static auto prepare_connect(bytes::Bytes name, bool abstract = false)
        -> io::Result<UnixConnect>;
    static auto connect(bytes::Bytes name, bool abstract = false)
        -> async::coro<io::Result<UnixStream>>;
    static auto from_owned_socket(os::socket::OwnedSocket socket) -> io::Result<UnixStream>;
    static auto from_owned_fd(os::fd::OwnedFd fd) -> io::Result<UnixStream> {
        [[unsafe]] {
            return from_owned_socket(
                os::socket::OwnedSocket::from_raw_socket(rstd::move(fd).into_raw_fd()));
        }
    }
    auto into_owned_fd() && { return rstd::move(stream_).into_owned_fd(); }
    auto ready(async::Interest interest) { return stream_.ready(interest); }
    auto readable() { return stream_.readable(); }
    auto take_backend_error() { return stream_.take_backend_error(); }
    auto writable() { return stream_.writable(); }
    auto try_read(bytes::BytesMut& buf) { return stream_.try_read(buf); }
    auto try_write(const bytes::Bytes& buf) { return stream_.try_write(buf); }
    auto poll_read(mut_ref<UnixStream> self, task::Context& cx, bytes::BytesMut& buf) {
        return stream_.poll_read(mut_ref<SocketStream>::from_ref(self->stream_), cx, buf);
    }
    auto poll_write(mut_ref<UnixStream> self, task::Context& cx, const bytes::Bytes& buf) {
        return stream_.poll_write(mut_ref<SocketStream>::from_ref(self->stream_), cx, buf);
    }
    auto poll_flush(mut_ref<UnixStream> self, task::Context& cx) {
        return stream_.poll_flush(mut_ref<SocketStream>::from_ref(self->stream_), cx);
    }
    auto poll_shutdown(mut_ref<UnixStream> self, task::Context& cx) {
        return stream_.poll_shutdown(mut_ref<SocketStream>::from_ref(self->stream_), cx);
    }
    auto into_owned_socket() && { return rstd::move(stream_).into_owned_socket(); }
    auto close() && { return rstd::move(stream_).close(); }
    auto recv(usize maximum_size = usize(65536)) const { return stream_.recv(maximum_size); }
    auto recv_into(bytes::BytesMut buffer) const { return stream_.recv_into(rstd::move(buffer)); }
    auto send(bytes::Bytes data) const { return stream_.send(rstd::move(data)); }
    auto send_all(bytes::Bytes data) const { return stream_.send_all(rstd::move(data)); }
#if RSTD_OS_LINUX
    static constexpr usize max_unix_fds = sys::socket::max_unix_fds;
    /// Received descriptors are close-on-exec. Truncation consumes the bytes and fails the read.
    auto recv_with_fds(usize maximum_size, usize maximum_fds) const
        -> async::coro<io::Result<UnixReceive>>;
    /// Attach up to max_unix_fds descriptors to the first byte. As with send_all, cancellation
    /// after partial delivery requires abandoning the stream to avoid resending data.
    auto send_all_with_fds(bytes::Bytes                                  data,
                           ::alloc::vec::Vec<sync::Arc<os::fd::OwnedFd>> fds) const
        -> async::coro<io::Result<usize>>;
#endif
    auto shutdown() const { return stream_.shutdown(); }
    auto shutdown_both() const { return stream_.shutdown_both(); }
};
class UnixConnect {
    sync::Arc<UnixConnectState> state_;
    UnixConnect(UnixStream stream, bytes::Bytes name, bool abstract);
    friend class UnixStream;

public:
    UnixConnect(const UnixConnect&)                    = delete;
    auto operator=(const UnixConnect&) -> UnixConnect& = delete;
    UnixConnect(UnixConnect&&) noexcept;
    auto operator=(UnixConnect&&) noexcept -> UnixConnect&;
    ~UnixConnect();
    /// Owns the prepared operation before polling. Only one finish is allowed.
    auto finish() const -> async::coro<io::Result<empty>>;
    auto into_stream() && -> io::Result<UnixStream>;
    /// Cancel or drop finish before awaiting close.
    auto close() && -> async::coro<io::Result<empty>>;
};
static_assert(Impled<UnixStream, async::io::AsyncRead>);
static_assert(Impled<UnixStream, async::io::AsyncWrite>);
} // namespace rstd::net
#endif
