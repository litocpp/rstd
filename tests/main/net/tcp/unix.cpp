#include <rstd/test/gtest.hpp>

import rstd;
import rstd.sys.libc;
import rstd.sys.socket;
import rstd.test;

namespace
{
using namespace rstd;
using namespace rstd::prelude;
using namespace rstd::literals;

#if ! defined(_WIN32)
TEST(UnixStream, GenericIoHalfCloseAndPreparedFdTransfer) {
    auto runtime = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    int  descriptors[2];
    ASSERT_EQ(sys::libc::socketpair(sys::libc::AF_UNIX, sys::libc::SOCK_STREAM, 0, descriptors), 0);
    [[unsafe]] {
        auto first =
            net::UnixStream::from_owned_fd(os::fd::OwnedFd::from_raw_fd(descriptors[0])).unwrap();
        auto second =
            net::UnixStream::from_owned_fd(os::fd::OwnedFd::from_raw_fd(descriptors[1])).unwrap();
        auto pending = [&] {
            auto old = rstd::move(first);
            return rstd::move(old).into_owned_fd();
        }();
        first =
            net::UnixStream::from_owned_fd(runtime.block_on(rstd::move(pending)).unwrap()).unwrap();
        auto message = bytes::Bytes::copy_from_slice("unix"_bytes);
        EXPECT_TRUE(runtime.block_on(async::io::write_all(first, message)).is_ok());
        auto buffer = bytes::BytesMut::with_capacity(usize(4));
        EXPECT_TRUE(runtime.block_on(async::io::read_exact(second, buffer, usize(4))).is_ok());
        EXPECT_EQ(buffer.as_slice(), "unix"_bytes);
        EXPECT_TRUE(runtime.block_on(async::io::flush(first)).is_ok());
        EXPECT_TRUE(runtime.block_on(async::io::shutdown(first)).is_ok());
        buffer.clear();
        EXPECT_EQ(runtime.block_on(async::io::read(second, buffer)).unwrap(), usize());
        EXPECT_TRUE(runtime.block_on(rstd::move(first).close()).is_ok());
        EXPECT_TRUE(runtime.block_on(rstd::move(second).close()).is_ok());
    }
}

struct UnixTestListener {
    test::TempDir           directory { test::TempDir::make().unwrap() };
    path::PathBuf           path { path::PathBuf::from(directory.path()).join("socket"_str) };
    bytes::Bytes            name { bytes::Bytes::copy_from_slice(
        path.as_path().as_os_str().as_encoded_bytes()) };
    os::socket::OwnedSocket socket { sys::socket::unix_stream().unwrap() };

    UnixTestListener() {
        sys::libc::sockaddr_un native {};
        if (name.len() >= usize(sizeof(native.sun_path))) panic { "test socket path is too long" };
        native.sun_family = sys::libc::AF_UNIX;
#if defined(__APPLE__)
        native.sun_len = sizeof(native);
#endif
        [[unsafe]] {
            for (usize i; i < name.len(); ++i)
                native.sun_path[i.to_primitive()] =
                    static_cast<char>(name.as_slice()[i].to_primitive());
            if (sys::libc::bind(socket.as_raw_socket(),
                                reinterpret_cast<const sys::libc::sockaddr*>(&native),
                                sizeof(native)) != 0)
                panic { "test socket bind failed" };
        }
        sys::socket::set_nonblocking(socket.as_raw_socket(), true).unwrap();
        sys::socket::listen(socket.as_raw_socket()).unwrap();
    }

    auto accept() -> io::Result<net::UnixStream> {
        auto raw = sys::libc::accept(socket.as_raw_socket(), nullptr, nullptr);
        if (raw < 0) return Err(io::Error::last_os_error());
        [[unsafe]] { return net::UnixStream::from_owned_fd(os::fd::OwnedFd::from_raw_fd(raw)); }
    }
};

TEST(UnixConnect, MovesAndTransfersOnlyAfterFinish) {
    auto runtime = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    UnixTestListener listener;
    auto             owner = net::UnixStream::prepare_connect(listener.name.clone()).unwrap();
    EXPECT_TRUE(listener.accept().is_err());
    EXPECT_TRUE(rstd::move(owner).into_stream().is_err());
    auto finishing = owner.finish();
    EXPECT_TRUE(rstd::move(owner).into_stream().is_err());
    EXPECT_TRUE(runtime.block_on(owner.finish()).is_err());
    auto moved = rstd::move(owner);
    EXPECT_TRUE(runtime.block_on(owner.finish()).is_err());
    auto assigned = net::UnixStream::prepare_connect(listener.name.clone()).unwrap();
    assigned      = rstd::move(moved);
    EXPECT_TRUE(runtime.block_on(rstd::move(moved).close()).is_err());
    EXPECT_TRUE(runtime.block_on(rstd::move(finishing)).is_ok());
    auto client = rstd::move(assigned).into_stream().unwrap();
    EXPECT_TRUE(rstd::move(assigned).into_stream().is_err());
    EXPECT_TRUE(runtime.block_on(assigned.finish()).is_err());
    EXPECT_TRUE(runtime.block_on(rstd::move(assigned).close()).is_err());
    auto peer = listener.accept().unwrap();
    EXPECT_EQ(
        runtime.block_on(client.send_all(bytes::Bytes::copy_from_slice("unix"_bytes))).unwrap(),
        usize(4));
    EXPECT_EQ(runtime.block_on(peer.recv(usize(4))).unwrap().as_slice(), "unix"_bytes);
    EXPECT_TRUE(runtime.block_on(rstd::move(client).close()).is_ok());
    EXPECT_TRUE(runtime.block_on(rstd::move(peer).close()).is_ok());
}

TEST(UnixConnect, FinishOwnsResourcesAfterOwnerDrop) {
    auto runtime = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    UnixTestListener listener;
    auto             finishing = [&] {
        auto owner = net::UnixStream::prepare_connect(listener.name.clone()).unwrap();
        return owner.finish();
    }();
    EXPECT_TRUE(listener.accept().is_err());
    EXPECT_TRUE(runtime.block_on(rstd::move(finishing)).is_ok());
    auto peer = listener.accept().unwrap();
    auto eof  = runtime
                    .block_on(async::timeout(async::into_future(peer.recv()),
                                             time::Duration::from_secs(u64(1))))
                    .unwrap();
    EXPECT_TRUE(eof.is_err() || eof.unwrap().is_empty());
    EXPECT_TRUE(runtime.block_on(rstd::move(peer).close()).is_ok());
}

#if defined(__linux__)
auto unix_descriptor_count() -> usize {
    auto  path    = path::PathBuf::from("/proc/self/fd"_str);
    auto  entries = fs::read_dir(path.as_path()).unwrap();
    usize count;
    while (auto entry = entries.next()) {
        EXPECT_TRUE(entry->is_ok());
        ++count;
    }
    return count;
}

struct UnixPair {
    net::UnixStream first;
    net::UnixStream second;

    auto take_first_fd(async::Runtime& runtime) -> sync::Arc<os::fd::OwnedFd> {
        return sync::Arc<os::fd::OwnedFd>::make(
            runtime.block_on(rstd::move(first).into_owned_fd()).unwrap());
    }
};

auto unix_pair() -> UnixPair {
    int descriptors[2];
    if (sys::libc::socketpair(sys::libc::AF_UNIX, sys::libc::SOCK_STREAM, 0, descriptors) != 0)
        panic { "test socketpair failed" };
    [[unsafe]] {
        return {
            net::UnixStream::from_owned_fd(os::fd::OwnedFd::from_raw_fd(descriptors[0])).unwrap(),
            net::UnixStream::from_owned_fd(os::fd::OwnedFd::from_raw_fd(descriptors[1])).unwrap()
        };
    }
}

TEST(UnixStream, TransferredRightsAreOwnedAndCloseOnExec) {
    auto runtime   = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    auto channel   = unix_pair();
    auto endpoints = unix_pair();
    auto receiving = runtime.spawn(channel.second.recv_with_fds(usize(4), usize(1)));
    EXPECT_TRUE(runtime
                    .block_on(async::timeout(future::by_ref(receiving),
                                             time::Duration::from_millis(u64(2))))
                    .is_err());
    Vec<sync::Arc<os::fd::OwnedFd>> fds;
    fds.push(endpoints.take_first_fd(runtime));
    auto sending = channel.first.send_all_with_fds(bytes::Bytes::copy_from_slice("test"_bytes),
                                                   rstd::move(fds));
    EXPECT_EQ(runtime.block_on(rstd::move(sending)).unwrap(), usize(4));
    auto message = runtime.block_on(rstd::move(receiving)).unwrap().unwrap();
    EXPECT_EQ(message.data.as_slice(), "test"_bytes);
    ASSERT_EQ(message.fds.len(), usize(1));
    auto fd    = message.fds.pop().unwrap();
    auto flags = sys::libc::fcntl(fd.as_raw_fd(), sys::libc::F_GETFD);
    ASSERT_GE(flags, 0);
    EXPECT_NE(flags & sys::libc::FD_CLOEXEC, 0);
    auto peer = net::UnixStream::from_owned_fd(rstd::move(fd)).unwrap();
    runtime.block_on(peer.send_all(bytes::Bytes::copy_from_slice("ok"_bytes))).unwrap();
    EXPECT_EQ(runtime.block_on(endpoints.second.recv(usize(2))).unwrap().as_slice(), "ok"_bytes);
}

TEST(UnixStream, TruncatedRightsCloseEveryInstalledDescriptor) {
    auto runtime   = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    auto channel   = unix_pair();
    auto endpoints = unix_pair();
    auto fd        = endpoints.take_first_fd(runtime);
    auto before    = unix_descriptor_count();
    for (usize limit; limit < usize(2); ++limit) {
        Vec<sync::Arc<os::fd::OwnedFd>> fds;
        fds.push(fd.clone());
        fds.push(fd.clone());
        runtime
            .block_on(channel.first.send_all_with_fds(bytes::Bytes::copy_from_slice("!"_bytes),
                                                      rstd::move(fds)))
            .unwrap();
        auto received = runtime.block_on(channel.second.recv_with_fds(usize(1), limit));
        ASSERT_TRUE(received.is_err());
        EXPECT_EQ(received.unwrap_err().kind(), io::ErrorKind { io::ErrorKind::InvalidData });
        EXPECT_EQ(unix_descriptor_count(), before);
    }
}

TEST(UnixStream, PartialWritesDeliverRightsOnlyOnce) {
    auto runtime   = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    auto channel   = unix_pair();
    auto endpoints = unix_pair();
    Vec<sync::Arc<os::fd::OwnedFd>> fds;
    fds.push(endpoints.take_first_fd(runtime));
    auto length  = usize(2 * 1024 * 1024);
    auto payload = bytes::BytesMut::with_capacity(length);
    payload.resize(length, u8(7));
    auto sender = runtime.spawn(channel.first.send_all_with_fds(payload.freeze(), rstd::move(fds)));
    ASSERT_TRUE(
        runtime
            .block_on(async::timeout(future::by_ref(sender), time::Duration::from_millis(u64(2))))
            .is_err());
    usize received;
    while (received < length) {
        auto message =
            runtime.block_on(channel.second.recv_with_fds(usize(65536), usize(1))).unwrap();
        ASSERT_FALSE(message.data.is_empty());
        EXPECT_EQ(message.fds.len(), received == usize() ? usize(1) : usize());
        received += message.data.len();
    }
    EXPECT_EQ(received, length);
    EXPECT_EQ(runtime.block_on(rstd::move(sender)).unwrap().unwrap(), length);
    runtime.block_on(rstd::move(channel.first).close()).unwrap();
    auto eof = runtime.block_on(channel.second.recv_with_fds(usize(1), usize())).unwrap();
    EXPECT_TRUE(eof.data.is_empty());
    EXPECT_TRUE(eof.fds.is_empty());
}

TEST(UnixStream, CancelledRightsSendReleasesUnsentDescriptors) {
    auto runtime   = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    auto channel   = unix_pair();
    auto endpoints = unix_pair();
    auto fd        = endpoints.take_first_fd(runtime);
    Vec<sync::Arc<os::fd::OwnedFd>> fds;
    fds.push(fd.clone());
    auto block = bytes::BytesMut::with_capacity(usize(8192));
    block.resize(usize(8192), u8(3));
    auto payload = block.freeze();
    for (;;) {
        auto sent = channel.first.try_write(payload);
        if (sent.is_ok()) continue;
        ASSERT_EQ(sent.unwrap_err().kind(), io::ErrorKind { io::ErrorKind::WouldBlock });
        break;
    }
    auto pending =
        async::into_future(channel.first.send_all_with_fds(rstd::move(payload), rstd::move(fds)));
    EXPECT_EQ(fd.strong_count(), usize(2));
    EXPECT_TRUE(
        runtime.block_on(async::timeout(rstd::move(pending), time::Duration::from_millis(u64(2))))
            .is_err());
    EXPECT_EQ(fd.strong_count(), usize(1));
}

TEST(UnixStream, RejectsInvalidRightsBeforeTransferringBytes) {
    auto runtime  = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    auto channel  = unix_pair();
    auto too_many = net::UnixStream::max_unix_fds + usize(1);
    auto received = runtime.block_on(channel.second.recv_with_fds(usize(1), too_many));
    ASSERT_TRUE(received.is_err());
    EXPECT_EQ(received.unwrap_err().kind(), io::ErrorKind { io::ErrorKind::InvalidInput });
    Vec<sync::Arc<os::fd::OwnedFd>> fds;
    fds.push(sync::Arc<os::fd::OwnedFd>::make());
    auto sent = runtime.block_on(
        channel.first.send_all_with_fds(bytes::Bytes::copy_from_slice("!"_bytes), rstd::move(fds)));
    ASSERT_TRUE(sent.is_err());
    EXPECT_EQ(sent.unwrap_err().kind(), io::ErrorKind { io::ErrorKind::InvalidInput });
    runtime.block_on(rstd::move(channel.first).close()).unwrap();
    EXPECT_TRUE(runtime.block_on(channel.second.recv(usize(1))).unwrap().is_empty());
}

TEST(UnixStream, CancelledRightsReceiveAllowsRetryAndClose) {
    auto runtime = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    auto channel = unix_pair();
    auto pending = async::into_future(channel.second.recv_with_fds(usize(1), usize(1)));
    EXPECT_TRUE(
        runtime.block_on(async::timeout(rstd::move(pending), time::Duration::from_millis(u64(2))))
            .is_err());
    runtime.block_on(channel.first.send_all(bytes::Bytes::copy_from_slice("?"_bytes))).unwrap();
    auto received = runtime.block_on(channel.second.recv_with_fds(usize(1), usize())).unwrap();
    EXPECT_EQ(received.data.as_slice(), "?"_bytes);
    EXPECT_TRUE(received.fds.is_empty());
    auto late = channel.second.recv_with_fds(usize(1), usize(1));
    runtime.block_on(rstd::move(channel.second).close()).unwrap();
    EXPECT_TRUE(runtime.block_on(rstd::move(late)).is_err());
}
#endif

TEST(UnixConnect, CancelledUnpolledFinishIsClosableAndDoesNotConnect) {
    auto runtime = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    UnixTestListener listener;
    auto             warm = net::UnixStream::prepare_connect(listener.name.clone()).unwrap();
    runtime.block_on(rstd::move(warm).close()).unwrap();
#if defined(__linux__)
    auto before = unix_descriptor_count();
#endif
    for (unsigned i = 0; i < 32; ++i) {
        auto owner = net::UnixStream::prepare_connect(listener.name.clone()).unwrap();
        {
            auto cancelled = owner.finish();
        }
        EXPECT_TRUE(runtime.block_on(owner.finish()).is_err());
        EXPECT_TRUE(rstd::move(owner).into_stream().is_err());
        EXPECT_TRUE(runtime.block_on(rstd::move(owner).close()).is_ok());
        auto repeated = runtime.block_on(rstd::move(owner).close());
        ASSERT_TRUE(repeated.is_err());
        EXPECT_EQ(repeated.unwrap_err().kind(), io::ErrorKind { io::ErrorKind::NotConnected });
    }
    EXPECT_TRUE(listener.accept().is_err());
#if defined(__linux__)
    EXPECT_EQ(unix_descriptor_count(), before);
#endif
}

TEST(UnixConnect, FailedFinishLeavesAClosableOwner) {
    auto          runtime   = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    test::TempDir directory = test::TempDir::make().unwrap();
    auto          path      = path::PathBuf::from(directory.path()).join("missing"_str);
    auto          owner     = net::UnixStream::prepare_connect(
                                  bytes::Bytes::copy_from_slice(path.as_path().as_os_str().as_encoded_bytes()))
                                  .unwrap();
    EXPECT_TRUE(runtime.block_on(owner.finish()).is_err());
    EXPECT_TRUE(runtime.block_on(owner.finish()).is_err());
    EXPECT_TRUE(rstd::move(owner).into_stream().is_err());
    EXPECT_TRUE(runtime.block_on(rstd::move(owner).close()).is_ok());
    EXPECT_TRUE(runtime.block_on(rstd::move(owner).close()).is_err());
}

TEST(UnixConnect, ClosePreventsUnpolledFinishFromConnecting) {
    auto runtime = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    UnixTestListener listener;
    auto             owner     = net::UnixStream::prepare_connect(listener.name.clone()).unwrap();
    auto             finishing = owner.finish();
    auto             closing   = rstd::move(owner).close();
    auto             result    = runtime.block_on(rstd::move(finishing));
    ASSERT_TRUE(result.is_err());
    EXPECT_EQ(result.unwrap_err().kind(), io::ErrorKind { io::ErrorKind::NotConnected });
    EXPECT_TRUE(runtime.block_on(rstd::move(closing)).is_ok());
    EXPECT_TRUE(listener.accept().is_err());
    EXPECT_TRUE(runtime.block_on(owner.finish()).is_err());
}

TEST(UnixConnect, ConvenienceConnectUsesPreparedConnection) {
    auto runtime = async::RuntimeBuilder::current_thread().enable_all().build().unwrap();
    UnixTestListener listener;
    auto client = runtime.block_on(net::UnixStream::connect(listener.name.clone())).unwrap();
    auto peer   = listener.accept().unwrap();
    EXPECT_TRUE(runtime.block_on(rstd::move(client).close()).is_ok());
    EXPECT_TRUE(runtime.block_on(rstd::move(peer).close()).is_ok());
}
#endif
} // namespace
