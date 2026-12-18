module;
#include <rstd/macro.hpp>

export module rstd:process.command;
export import :process.exit_status;
export import rstd.io;
export import :path;
export import rstd.os.fd;
#if RSTD_OS_WINDOWS
export import rstd.os.handle;
#endif
export import rstd.alloc;
import :fs;
import rstd.sys.io.stdio;
#if RSTD_OS_LINUX
export import :os.linux.pidfd;
#endif

#if RSTD_OS_UNIX
export namespace rstd::os::unix::process
{
struct CommandExt;
struct ChildExt;
} // namespace rstd::os::unix::process
#endif
#if RSTD_OS_LINUX
export namespace rstd::os::linux::process
{
struct CommandExt;
struct ChildExt;
} // namespace rstd::os::linux::process
#endif

using ::alloc::ffi::CString;
using ::alloc::string::String;
using ::alloc::vec::Vec;
using rstd::ffi::OsStr;
using rstd::ffi::OsString;
using rstd::path::Path;
using rstd::path::PathBuf;
using namespace rstd::prelude;

namespace rstd::sys::process_impl
{

class ChildPipe {
#if RSTD_OS_UNIX
    os::fd::OwnedFd fd_;
#else
    int fd_ { -1 };
#endif
#if RSTD_OS_WINDOWS
    Option<os::handle::OwnedHandle> async_handle_;
#endif

protected:
    ChildPipe() = default;
    ~ChildPipe();
    ChildPipe(ChildPipe&& other) noexcept
#if RSTD_OS_UNIX
        : fd_(rstd::move(other.fd_))
#else
        : fd_(rstd::exchange(other.fd_, -1))
#endif
#if RSTD_OS_WINDOWS
          ,
          async_handle_(other.async_handle_.take())
#endif
    {
    }

    // An open descriptor must be transferred exclusively to this pipe.
    [[unsafe]]
    void adopt_raw_fd(int fd) noexcept {
#if RSTD_OS_UNIX
        if (fd >= 0) {
            [[unsafe]] { fd_ = os::fd::OwnedFd::from_raw_fd(fd); }
        }
#else
        fd_ = fd;
#endif
    }

#if RSTD_OS_UNIX
    explicit ChildPipe(os::fd::OwnedFd fd) noexcept: fd_(rstd::move(fd)) {}

    auto as_raw_fd() const noexcept -> os::fd::RawFd { return fd_.as_raw_fd(); }
    auto as_fd() const noexcept [[clang::lifetimebound]] -> os::fd::BorrowedFd {
        return fd_.as_fd();
    }
    auto into_owned_fd() && noexcept -> os::fd::OwnedFd {
        if (! fd_.is_open()) panic { "invalid raw fd" };
        return rstd::move(fd_);
    }
#endif

    auto sync_fd() const noexcept -> int {
#if RSTD_OS_UNIX
        return fd_.as_raw_fd();
#else
        return fd_;
#endif
    }

#if RSTD_OS_WINDOWS
    explicit ChildPipe(os::handle::OwnedHandle handle): async_handle_(Some(rstd::move(handle))) {}

    auto has_async_handle() const noexcept -> bool { return async_handle_.is_some(); }

    // Only stdio created by spawn_with_async_pipes() has an asynchronous native handle.
    auto into_owned_handle() && -> rstd::io::Result<os::handle::OwnedHandle> {
        if (async_handle_.is_none())
            return Err(rstd::io::Error::from_kind(
                rstd::io::ErrorKind { rstd::io::ErrorKind::InvalidInput }));
        return Ok(async_handle_.take().unwrap());
    }
#endif
};

} // namespace rstd::sys::process_impl

export namespace rstd::process
{

struct EnvAction {
    OsString         key;
    Option<OsString> value;
};

// forwards
class Command;
struct Child;

/// A handle to a child process's standard input (write end of pipe).
///
/// Dropping this closes the pipe, causing the child to see EOF on its stdin.
class ChildStdin : private sys::process_impl::ChildPipe {
    friend struct rstd::Impl<io::Write, ChildStdin>;

public:
    ~ChildStdin();
    ChildStdin(ChildStdin&&) noexcept   = default;
    ChildStdin& operator=(ChildStdin&&) = delete;
    ChildStdin()                        = default;

    /// Takes exclusive ownership of an open descriptor, or creates an empty pipe for -1.
    [[unsafe]]
    explicit ChildStdin(int fd) noexcept {
        [[unsafe]] { adopt_raw_fd(fd); }
    }
#if RSTD_OS_UNIX
    explicit ChildStdin(os::fd::OwnedFd fd) noexcept: ChildPipe(rstd::move(fd)) {}
    using ChildPipe::as_fd;
    using ChildPipe::as_raw_fd;
    using ChildPipe::into_owned_fd;
#endif
#if RSTD_OS_WINDOWS
    explicit ChildStdin(os::handle::OwnedHandle handle): ChildPipe(rstd::move(handle)) {}
    using ChildPipe::into_owned_handle;
#endif
};

/// A handle to a child process's standard output (read end of pipe).
class ChildStdout : private sys::process_impl::ChildPipe {
    friend struct Child;
    friend struct rstd::Impl<io::Read, ChildStdout>;

public:
    ~ChildStdout();
    ChildStdout(ChildStdout&&) noexcept   = default;
    ChildStdout& operator=(ChildStdout&&) = delete;
    ChildStdout()                         = default;

    /// Takes exclusive ownership of an open descriptor, or creates an empty pipe for -1.
    [[unsafe]]
    explicit ChildStdout(int fd) noexcept {
        [[unsafe]] { adopt_raw_fd(fd); }
    }
#if RSTD_OS_UNIX
    explicit ChildStdout(os::fd::OwnedFd fd) noexcept: ChildPipe(rstd::move(fd)) {}
    using ChildPipe::as_fd;
    using ChildPipe::as_raw_fd;
    using ChildPipe::into_owned_fd;
#endif
#if RSTD_OS_WINDOWS
    explicit ChildStdout(os::handle::OwnedHandle handle): ChildPipe(rstd::move(handle)) {}
    using ChildPipe::into_owned_handle;
#endif
};

/// A handle to a child process's standard error (read end of pipe).
class ChildStderr : private sys::process_impl::ChildPipe {
    friend struct Child;
    friend struct rstd::Impl<io::Read, ChildStderr>;

public:
    ~ChildStderr();
    ChildStderr(ChildStderr&&) noexcept   = default;
    ChildStderr& operator=(ChildStderr&&) = delete;
    ChildStderr()                         = default;

    /// Takes exclusive ownership of an open descriptor, or creates an empty pipe for -1.
    [[unsafe]]
    explicit ChildStderr(int fd) noexcept {
        [[unsafe]] { adopt_raw_fd(fd); }
    }
#if RSTD_OS_UNIX
    explicit ChildStderr(os::fd::OwnedFd fd) noexcept: ChildPipe(rstd::move(fd)) {}
    using ChildPipe::as_fd;
    using ChildPipe::as_raw_fd;
    using ChildPipe::into_owned_fd;
#endif
#if RSTD_OS_WINDOWS
    explicit ChildStderr(os::handle::OwnedHandle handle): ChildPipe(rstd::move(handle)) {}
    using ChildPipe::into_owned_handle;
#endif
};

} // namespace rstd::process

namespace rstd::sys::process_impl
{
struct Spawn;
} // namespace rstd::sys::process_impl

export namespace rstd::process
{

/// A standard stream configuration owned by the command across spawns.
struct Stdio {
    enum Kind : rstd::uint8_t
    {
        Inherit_,
        Null_,
        Piped_,
        Fd_
    };
    Kind kind { Inherit_ };

    Stdio() = default;
    explicit Stdio(os::fd::OwnedFd fd) noexcept: kind(Fd_), fd_(rstd::move(fd)) {}

    static auto inherit() noexcept -> Stdio { return {}; }
    static auto null() noexcept -> Stdio { return Stdio(Null_); }
    static auto piped() noexcept -> Stdio { return Stdio(Piped_); }

private:
    explicit Stdio(Kind value) noexcept: kind(value) {}
    os::fd::OwnedFd fd_;
    friend sys::process_impl::Spawn;
};

} // namespace rstd::process

namespace rstd
{

template<>
struct Impl<convert::From<os::fd::OwnedFd>, process::Stdio> {
    static auto from(os::fd::OwnedFd fd) -> process::Stdio {
        return process::Stdio(rstd::move(fd));
    }
};

template<>
struct Impl<convert::From<fs::File>, process::Stdio> {
    static auto from(fs::File file) -> process::Stdio {
        return process::Stdio(rstd::move(file).into_owned_fd());
    }
};

} // namespace rstd

namespace rstd::sys::process_impl
{
auto environment_keys_equal(ref<ffi::OsStr> left, ref<ffi::OsStr> right) -> bool;

struct Spawn {
    static auto spawn(rstd::process::Command&     cmd,
                      const rstd::process::Stdio& default_output,
                      bool                        async_pipes = false)
        -> rstd::result::Result<rstd::process::Child, rstd::io::error::Error>;
};
} // namespace rstd::sys::process_impl

// ── io::Read / io::Write impls for child pipe handles ────────────────────
namespace rstd
{

template<>
struct Impl<io::Write, process::ChildStdin> : ImplBase<process::ChildStdin> {
    /// Unix writes return BrokenPipe without changing the process's SIGPIPE handler.
    auto write(slice<u8> buf) -> io::Result<usize>;
    auto flush() -> io::Result<empty> { return Ok(empty {}); }
};

template<>
struct Impl<io::Read, process::ChildStdout> : DefaultInImpl<io::Read, process::ChildStdout> {
    auto read(mut_ref<u8[]> buf) -> io::Result<usize> {
#if RSTD_OS_WINDOWS
        if (this->self().has_async_handle())
            return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::Unsupported }));
#endif
        return sys::io::stdio::read_fd(this->self().sync_fd(), as_bytes_mut(buf));
    }
    auto read_buf(io::BorrowedCursor buf) -> io::Result<empty> {
#if RSTD_OS_WINDOWS
        if (this->self().has_async_handle())
            return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::Unsupported }));
#endif
        auto result = sys::io::stdio::read_fd(this->self().sync_fd(), buf.as_uninit());
        if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
        [[unsafe]] {
            if (! buf.advance_unchecked(*result))
                return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::InvalidData }));
        }
        return Ok(empty {});
    }
};

template<>
struct Impl<io::Read, process::ChildStderr> : DefaultInImpl<io::Read, process::ChildStderr> {
    auto read(mut_ref<u8[]> buf) -> io::Result<usize> {
#if RSTD_OS_WINDOWS
        if (this->self().has_async_handle())
            return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::Unsupported }));
#endif
        return sys::io::stdio::read_fd(this->self().sync_fd(), as_bytes_mut(buf));
    }
    auto read_buf(io::BorrowedCursor buf) -> io::Result<empty> {
#if RSTD_OS_WINDOWS
        if (this->self().has_async_handle())
            return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::Unsupported }));
#endif
        auto result = sys::io::stdio::read_fd(this->self().sync_fd(), buf.as_uninit());
        if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
        [[unsafe]] {
            if (! buf.advance_unchecked(*result))
                return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::InvalidData }));
        }
        return Ok(empty {});
    }
};

} // namespace rstd

export namespace rstd::process
{

/// A child process handle.
struct Child {
private:
    friend sys::process_impl::Spawn;
#if RSTD_OS_UNIX
    friend os::unix::process::ChildExt;
#endif
#if RSTD_OS_LINUX
    friend os::linux::process::ChildExt;
    Option<os::linux::process::PidFd> pidfd_;
#endif
#if RSTD_OS_UNIX
    auto send_signal(i32 signal, bool group) const -> io::Result<empty>;
#endif

public:
    int pid { -1 };
#if RSTD_OS_WINDOWS
    void* process_handle { nullptr };
    auto  as_handle() const noexcept [[clang::lifetimebound]] -> os::handle::BorrowedHandle {
        [[unsafe]] { return os::handle::BorrowedHandle::borrow_raw(process_handle); }
    }
#endif
    Option<ChildStdin>  stdin_pipe;
    Option<ChildStdout> stdout_pipe;
    Option<ChildStderr> stderr_pipe;
    Option<ExitStatus>  status;

    /// Returns the OS-assigned process ID.
    auto id() const noexcept -> u32 { return u32(pid); }

    /// Takes ownership of the child's stdin pipe handle.
    auto take_stdin() -> Option<ChildStdin> { return stdin_pipe.take(); }
    /// Takes ownership of the child's stdout pipe handle.
    auto take_stdout() -> Option<ChildStdout> { return stdout_pipe.take(); }
    /// Takes ownership of the child's stderr pipe handle.
    auto take_stderr() -> Option<ChildStderr> { return stderr_pipe.take(); }

    /// Waits for the child to exit and returns its status.
    auto wait() -> io::Result<ExitStatus>;

    /// Checks whether the child has exited without blocking.
    auto try_wait() -> io::Result<Option<ExitStatus>>;

    /// Sends SIGKILL to the child process.
    auto kill() -> io::Result<rstd::empty>;

    /// Waits for the child and collects all remaining stdout/stderr.
    auto wait_with_output() -> io::Result<Output>;

    /// Waits for the child, collects stdout/stderr, and forwards chunks while they arrive.
    /// The observer's context must stay valid for the call and support concurrent notifications.
    [[unsafe]]
    auto wait_with_output(OutputObserver observer) -> io::Result<Output>;

    ~Child();
    Child(Child&& o) noexcept
        :
#if RSTD_OS_LINUX
          pidfd_(o.pidfd_.take()),
#endif
          pid(o.pid),
#if RSTD_OS_WINDOWS
          process_handle(o.process_handle),
#endif
          stdin_pipe(o.stdin_pipe.take()),
          stdout_pipe(o.stdout_pipe.take()),
          stderr_pipe(o.stderr_pipe.take()),
          status(o.status.take()) {
        o.pid = -1;
#if RSTD_OS_WINDOWS
        o.process_handle = nullptr;
#endif
    }
    Child& operator=(Child&&) = delete;
    Child()                   = default;
};

/// A process builder, providing fine-grained control over how a new process
/// should be spawned. Analogous to Rust's `std::process::Command`.
class Command {
    OsString        program_;
    Vec<OsString>   args_ {};
    Vec<EnvAction>  env_actions_ {};
    Option<PathBuf> cwd_ {};
    Stdio           cfg_stdin_ { Stdio::inherit() };
    Option<Stdio>   cfg_stdout_;
    Option<Stdio>   cfg_stderr_;
    bool            env_clear_ { false };
#if RSTD_OS_UNIX
    Option<i32> process_group_;
    friend os::unix::process::CommandExt;
#endif
#if RSTD_OS_LINUX
    bool create_pidfd_ { false };
    friend os::linux::process::CommandExt;
#endif

    friend sys::process_impl::Spawn;

    explicit Command(OsString prog): program_(rstd::move(prog)) {}

public:
    Command(Command&&) noexcept            = default;
    Command& operator=(Command&&) noexcept = default;

    /// Creates a new `Command` for the given program.
    ///
    /// \param program  Path or name of the program to execute.
    static auto make(ref<OsStr> program) -> Command { return Command(program.to_os_string()); }

    /// Adds an argument to pass to the program.
    auto arg(ref<OsStr> value) -> Command& {
        args_.push(value.to_os_string());
        return *this;
    }

    /// Sets an environment variable for the child process.
    auto env(ref<OsStr> key, ref<OsStr> value) -> Command& {
        for (auto& action : env_actions_) {
            if (sys::process_impl::environment_keys_equal(action.key.as_os_str(), key)) {
                action.value = Some(value.to_os_string());
                return *this;
            }
        }
        env_actions_.push(EnvAction { key.to_os_string(), Some(value.to_os_string()) });
        return *this;
    }

    /// Removes an environment variable for the child process.
    auto env_remove(ref<OsStr> key) -> Command& {
        for (auto index = usize(); index < env_actions_.len(); ++index) {
            if (sys::process_impl::environment_keys_equal(env_actions_[index].key.as_os_str(),
                                                          key)) {
                if (env_clear_)
                    (void)env_actions_.remove(index);
                else
                    env_actions_[index].value = None();
                return *this;
            }
        }
        if (! env_clear_) env_actions_.push(EnvAction { key.to_os_string(), None() });
        return *this;
    }

    /// Clears all environment variables for the child process.
    auto env_clear() -> Command& {
        env_clear_ = true;
        env_actions_.clear();
        return *this;
    }

    /// Sets the working directory for the child process.
    auto current_dir(ref<Path> dir) -> Command& {
        cwd_ = Some(PathBuf::from(dir.as_os_str().to_os_string()));
        return *this;
    }

    auto get_program() const noexcept [[clang::lifetimebound]] -> ref<OsStr> {
        return program_.as_os_str();
    }
    auto get_args() const noexcept [[clang::lifetimebound]] -> slice<OsString> {
        return args_.as_slice();
    }
    auto get_envs() const noexcept [[clang::lifetimebound]] -> slice<EnvAction> {
        return env_actions_.as_slice();
    }
    auto get_current_dir() const noexcept [[clang::lifetimebound]] -> Option<ref<Path>> {
        return cwd_.is_some() ? Some(cwd_->as_path()) : None();
    }
    auto args(slice<OsString> values) -> Command& {
        for (const auto& value : values) arg(value.as_os_str());
        return *this;
    }
    auto envs(slice<tuple<OsString, OsString>> values) -> Command& {
        for (const auto& value : values) {
            env(value.template get<0>().as_os_str(), value.template get<1>().as_os_str());
        }
        return *this;
    }

    /// Configures the child process's standard input.
    auto set_stdin(Stdio s) -> Command& {
        cfg_stdin_ = rstd::move(s);
        return *this;
    }
    /// Configures the child process's standard output.
    auto set_stdout(Stdio s) -> Command& {
        cfg_stdout_ = Some(rstd::move(s));
        return *this;
    }
    /// Configures the child process's standard error.
    auto set_stderr(Stdio s) -> Command& {
        cfg_stderr_ = Some(rstd::move(s));
        return *this;
    }

    /// Spawns the child process.
    auto spawn() -> io::Result<Child> {
        return sys::process_impl::Spawn::spawn(*this, Stdio::inherit());
    }

#if RSTD_OS_WINDOWS
    // Piped parent endpoints are overlapped handles for transfer to an asynchronous I/O owner.
    auto spawn_with_async_pipes() -> io::Result<Child> {
        return sys::process_impl::Spawn::spawn(*this, Stdio::inherit(), true);
    }
#endif

    /// Executes the command and waits for it to finish, returning the exit status.
    auto status() -> io::Result<ExitStatus> {
        auto child = spawn();
        if (child.is_err()) return Err(child.unwrap_err());
        return child.unwrap().wait();
    }

    /// Executes the command, waits for it, and collects streams without explicit redirection.
    auto output() -> io::Result<Output> {
        auto child = sys::process_impl::Spawn::spawn(*this, Stdio::piped());
        if (child.is_err()) return Err(child.unwrap_err());
        return child.unwrap().wait_with_output();
    }

    /// Executes the command, collecting output while forwarding chunks to an observer.
    /// The observer's context must stay valid for the call and support concurrent notifications.
    [[unsafe]]
    auto output(OutputObserver observer) -> io::Result<Output> {
        auto child = sys::process_impl::Spawn::spawn(*this, Stdio::piped());
        if (child.is_err()) return Err(child.unwrap_err());
        [[unsafe]] { return child.unwrap().wait_with_output(observer); }
    }
};

} // namespace rstd::process
