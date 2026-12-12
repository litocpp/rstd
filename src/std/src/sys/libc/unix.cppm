module;
#include <rstd/macro.hpp>
#include <netinet/in.h>
#include <netinet/tcp.h>
#if RSTD_VENDOR_APPLE
#include <arpa/inet.h>
#endif
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#if defined(__linux__)
#include <sys/sysmacros.h>
#endif
#include <unistd.h>
#include <sched.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <fcntl.h>
#include <dirent.h>

#if defined(__GLIBC__)
#include <gnu/libc-version.h>

extern "C" int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t*,
                                                    const char*) noexcept __attribute__((weak));
extern "C" int posix_spawn_file_actions_addchdir(posix_spawn_file_actions_t*, const char*) noexcept
    __attribute__((weak));
#endif

export module rstd.sys.libc:unix;

#if RSTD_VENDOR_APPLE
inline constexpr auto _RSTD_CLOCK_MONOTONIC = CLOCK_MONOTONIC;
inline constexpr auto _RSTD_CLOCK_REALTIME  = CLOCK_REALTIME;
#else
inline constexpr auto _CLOCK_MONOTONIC = CLOCK_MONOTONIC;
inline constexpr auto _CLOCK_REALTIME  = CLOCK_REALTIME;
#endif

inline constexpr auto _ENOENT        = ENOENT;
inline constexpr auto _EBADF         = EBADF;
inline constexpr auto _EACCES        = EACCES;
inline constexpr auto _EPERM         = EPERM;
inline constexpr auto _ECONNREFUSED  = ECONNREFUSED;
inline constexpr auto _ECONNRESET    = ECONNRESET;
inline constexpr auto _EHOSTUNREACH  = EHOSTUNREACH;
inline constexpr auto _ENETUNREACH   = ENETUNREACH;
inline constexpr auto _ECONNABORTED  = ECONNABORTED;
inline constexpr auto _ENOTCONN      = ENOTCONN;
inline constexpr auto _EADDRINUSE    = EADDRINUSE;
inline constexpr auto _EADDRNOTAVAIL = EADDRNOTAVAIL;
inline constexpr auto _ENETDOWN      = ENETDOWN;
inline constexpr auto _EPIPE         = EPIPE;
inline constexpr auto _EEXIST        = EEXIST;
inline constexpr auto _EAGAIN        = EAGAIN;
inline constexpr auto _EWOULDBLOCK   = EWOULDBLOCK;
inline constexpr auto _ENOTDIR       = ENOTDIR;
inline constexpr auto _EISDIR        = EISDIR;
inline constexpr auto _ENOTEMPTY     = ENOTEMPTY;
inline constexpr auto _EROFS         = EROFS;
inline constexpr auto _ELOOP         = ELOOP;
#ifdef ESTALE
inline constexpr auto _ESTALE     = ESTALE;
inline constexpr bool _HAS_ESTALE = true;
#else
inline constexpr auto _ESTALE     = -1;
inline constexpr bool _HAS_ESTALE = false;
#endif
inline constexpr auto _EINVAL    = EINVAL;
inline constexpr auto _ETIMEDOUT = ETIMEDOUT;
inline constexpr auto _ENOSPC    = ENOSPC;
inline constexpr auto _ESPIPE    = ESPIPE;
#ifdef EDQUOT
inline constexpr auto _EDQUOT     = EDQUOT;
inline constexpr bool _HAS_EDQUOT = true;
#else
inline constexpr auto _EDQUOT     = -2;
inline constexpr bool _HAS_EDQUOT = false;
#endif
inline constexpr auto _EFBIG        = EFBIG;
inline constexpr auto _EMSGSIZE     = EMSGSIZE;
inline constexpr auto _EBUSY        = EBUSY;
inline constexpr auto _ETXTBSY      = ETXTBSY;
inline constexpr auto _EDEADLK      = EDEADLK;
inline constexpr auto _EXDEV        = EXDEV;
inline constexpr auto _EMLINK       = EMLINK;
inline constexpr auto _ENAMETOOLONG = ENAMETOOLONG;
inline constexpr auto _E2BIG        = E2BIG;
inline constexpr auto _EINTR        = EINTR;
inline constexpr auto _ESRCH        = ESRCH;
inline constexpr auto _ECHILD       = ECHILD;
inline constexpr auto _ENOSYS       = ENOSYS;
inline constexpr auto _EOPNOTSUPP   = EOPNOTSUPP;
inline constexpr auto _EAFNOSUPPORT = EAFNOSUPPORT;
inline constexpr auto _ENOMEM       = ENOMEM;
inline constexpr auto _ENOBUFS      = ENOBUFS;
inline constexpr auto _EIO          = EIO;
inline constexpr auto _EINPROGRESS  = EINPROGRESS;
inline constexpr auto _EALREADY     = EALREADY;
inline constexpr auto _EISCONN      = EISCONN;
inline constexpr auto _ECANCELED    = ECANCELED;

inline constexpr auto _SIGKILL = SIGKILL;

inline constexpr auto _O_CLOEXEC           = O_CLOEXEC;
inline constexpr auto _O_NONBLOCK          = O_NONBLOCK;
inline constexpr auto _O_RDONLY            = O_RDONLY;
inline constexpr auto _O_WRONLY            = O_WRONLY;
inline constexpr auto _O_RDWR              = O_RDWR;
inline constexpr auto _O_CREAT             = O_CREAT;
inline constexpr auto _O_EXCL              = O_EXCL;
inline constexpr auto _O_TRUNC             = O_TRUNC;
inline constexpr auto _O_APPEND            = O_APPEND;
inline constexpr auto _O_NOFOLLOW          = O_NOFOLLOW;
inline constexpr auto _O_DIRECTORY         = O_DIRECTORY;
inline constexpr auto _AT_SYMLINK_NOFOLLOW = AT_SYMLINK_NOFOLLOW;
inline constexpr auto _AT_REMOVEDIR        = AT_REMOVEDIR;
inline constexpr auto _O_ACCMODE           = O_ACCMODE;
#if defined(__linux__)
inline constexpr auto _DIRECTORY_TRAVERSE = O_PATH;
#elif defined(__FreeBSD__) || defined(_AIX)
inline constexpr auto _DIRECTORY_TRAVERSE = O_EXEC;
#elif defined(__illumos__)
inline constexpr auto _DIRECTORY_TRAVERSE = O_SEARCH;
#else
inline constexpr auto _DIRECTORY_TRAVERSE = O_RDONLY;
#endif
inline constexpr auto _F_DUPFD_CLOEXEC = F_DUPFD_CLOEXEC;
inline constexpr auto _F_GETFL         = F_GETFL;
inline constexpr auto _F_SETFL         = F_SETFL;
inline constexpr auto _F_GETFD         = F_GETFD;
inline constexpr auto _F_SETFD         = F_SETFD;
inline constexpr auto _FD_CLOEXEC      = FD_CLOEXEC;
inline constexpr auto _SEEK_SET        = SEEK_SET;
inline constexpr auto _SEEK_CUR        = SEEK_CUR;
inline constexpr auto _SEEK_END        = SEEK_END;

inline constexpr auto _AF_UNIX         = AF_UNIX;
inline constexpr auto _INADDR_LOOPBACK = INADDR_LOOPBACK;
inline constexpr auto _AF_INET         = AF_INET;
inline constexpr auto _AF_INET6        = AF_INET6;
inline constexpr auto _SOCK_STREAM     = SOCK_STREAM;
#if RSTD_VENDOR_APPLE
inline constexpr auto _SOCK_CLOEXEC  = 0;
inline constexpr auto _SOCK_NONBLOCK = 0;
#else
inline constexpr auto _SOCK_CLOEXEC  = SOCK_CLOEXEC;
inline constexpr auto _SOCK_NONBLOCK = SOCK_NONBLOCK;
#endif
inline constexpr auto _SOL_SOCKET   = SOL_SOCKET;
inline constexpr auto _SO_REUSEADDR = SO_REUSEADDR;
inline constexpr auto _SO_KEEPALIVE = SO_KEEPALIVE;
inline constexpr auto _SO_ERROR     = SO_ERROR;
inline constexpr auto _IPPROTO_TCP  = IPPROTO_TCP;
inline constexpr auto _TCP_NODELAY  = TCP_NODELAY;
#if defined(TCP_KEEPIDLE)
inline constexpr auto _TCP_KEEP_IDLE = TCP_KEEPIDLE;
#elif defined(TCP_KEEPALIVE)
inline constexpr auto _TCP_KEEP_IDLE = TCP_KEEPALIVE;
#else
inline constexpr auto _TCP_KEEP_IDLE = 0;
#endif
#ifdef TCP_KEEPINTVL
inline constexpr auto _TCP_KEEP_INTERVAL = TCP_KEEPINTVL;
#else
inline constexpr auto _TCP_KEEP_INTERVAL = 0;
#endif
inline constexpr auto _SHUT_RDWR = SHUT_RDWR;
inline constexpr auto _SHUT_WR   = SHUT_WR;
#ifdef MSG_NOSIGNAL
inline constexpr auto _MSG_NOSIGNAL = MSG_NOSIGNAL;
#else
inline constexpr auto _MSG_NOSIGNAL = 0;
#endif

inline constexpr auto _PROT_READ   = PROT_READ;
inline constexpr auto _PROT_WRITE  = PROT_WRITE;
inline constexpr auto _MAP_SHARED  = MAP_SHARED;
inline constexpr auto _MAP_PRIVATE = MAP_PRIVATE;
#if defined(MAP_ANONYMOUS)
inline constexpr auto _MAP_ANONYMOUS = MAP_ANONYMOUS;
#else
inline constexpr auto _MAP_ANONYMOUS = MAP_ANON;
#endif
inline constexpr auto _RSTD_SC_PAGESIZE = _SC_PAGESIZE;
inline void* const    _MAP_FAILED       = [] {
    [[unsafe]] { return MAP_FAILED; }
}();

inline constexpr auto _S_IFMT   = S_IFMT;
inline constexpr auto _S_IFREG  = S_IFREG;
inline constexpr auto _S_IFDIR  = S_IFDIR;
inline constexpr auto _S_IFLNK  = S_IFLNK;
inline constexpr auto _S_IFIFO  = S_IFIFO;
inline constexpr auto _S_IFBLK  = S_IFBLK;
inline constexpr auto _S_IFCHR  = S_IFCHR;
inline constexpr auto _S_IFSOCK = S_IFSOCK;

inline constexpr auto _DT_REG  = DT_REG;
inline constexpr auto _DT_DIR  = DT_DIR;
inline constexpr auto _DT_LNK  = DT_LNK;
inline constexpr auto _DT_FIFO = DT_FIFO;
inline constexpr auto _DT_BLK  = DT_BLK;
inline constexpr auto _DT_CHR  = DT_CHR;
inline constexpr auto _DT_SOCK = DT_SOCK;

inline constexpr auto _LOCK_SH = LOCK_SH;
inline constexpr auto _LOCK_EX = LOCK_EX;
inline constexpr auto _LOCK_NB = LOCK_NB;
inline constexpr auto _LOCK_UN = LOCK_UN;

inline constexpr auto _UTIME_OMIT = UTIME_OMIT;

inline auto _rstd_online_processor_count() noexcept -> long {
    return ::sysconf(_SC_NPROCESSORS_ONLN);
}

#undef CLOCK_MONOTONIC
#undef CLOCK_REALTIME
#undef ENOENT
#undef EBADF
#undef EACCES
#undef EPERM
#undef ECONNREFUSED
#undef ECONNRESET
#undef EHOSTUNREACH
#undef ENETUNREACH
#undef ECONNABORTED
#undef ENOTCONN
#undef EADDRINUSE
#undef EADDRNOTAVAIL
#undef ENETDOWN
#undef EPIPE
#undef EEXIST
#undef EAGAIN
#undef EWOULDBLOCK
#undef ENOTDIR
#undef EISDIR
#undef ENOTEMPTY
#undef EROFS
#undef ELOOP
#undef ESTALE
#undef EDQUOT
#undef ETIMEDOUT
#undef EINVAL
#undef ENOSPC
#undef ESPIPE
#undef EFBIG
#undef EMSGSIZE
#undef EBUSY
#undef ETXTBSY
#undef EDEADLK
#undef EXDEV
#undef EMLINK
#undef ENAMETOOLONG
#undef E2BIG
#undef EINTR
#undef ESRCH
#undef ECHILD
#undef ENOSYS
#undef EOPNOTSUPP
#undef EAFNOSUPPORT
#undef ENOMEM
#undef ENOBUFS
#undef EIO
#undef EINPROGRESS
#undef EALREADY
#undef EISCONN
#undef ECANCELED
#undef SIGKILL
#undef _SC_NPROCESSORS_ONLN
#undef O_CLOEXEC
#undef O_NONBLOCK
#undef O_RDONLY
#undef O_WRONLY
#undef O_RDWR
#undef O_CREAT
#undef O_EXCL
#undef O_TRUNC
#undef O_APPEND
#undef O_NOFOLLOW
#undef O_DIRECTORY
#undef AT_SYMLINK_NOFOLLOW
#undef AT_REMOVEDIR
#undef O_ACCMODE
#undef F_DUPFD_CLOEXEC
#undef F_GETFL
#undef F_SETFL
#undef F_GETFD
#undef F_SETFD
#undef FD_CLOEXEC
#undef SEEK_SET
#undef SEEK_CUR
#undef SEEK_END
#undef AF_UNIX
#undef INADDR_LOOPBACK
#undef AF_INET
#undef AF_INET6
#undef SOCK_STREAM
#undef SOCK_CLOEXEC
#undef SOCK_NONBLOCK
#undef SOL_SOCKET
#undef SO_REUSEADDR
#undef SO_KEEPALIVE
#undef SO_ERROR
#undef IPPROTO_TCP
#undef TCP_NODELAY
#undef SHUT_RDWR
#undef SHUT_WR
#undef MSG_NOSIGNAL
#undef PROT_READ
#undef PROT_WRITE
#undef MAP_SHARED
#undef MAP_PRIVATE
#undef MAP_ANONYMOUS
#undef _SC_PAGESIZE
#undef MAP_FAILED
#undef S_IFMT
#undef S_IFREG
#undef S_IFDIR
#undef S_IFLNK
#undef S_IFIFO
#undef S_IFBLK
#undef S_IFCHR
#undef S_IFSOCK
#undef DT_REG
#undef DT_DIR
#undef DT_LNK
#undef DT_FIFO
#undef DT_BLK
#undef DT_CHR
#undef DT_SOCK
#undef LOCK_SH
#undef LOCK_EX
#undef LOCK_NB
#undef LOCK_UN
#undef UTIME_OMIT

inline auto _rstd_make_dev(unsigned int ma, unsigned int mi) noexcept -> ::dev_t {
    return makedev(ma, mi);
}
inline auto _rstd_dev_major(::dev_t d) noexcept -> unsigned int {
    return major(d);
}
inline auto _rstd_dev_minor(::dev_t d) noexcept -> unsigned int {
    return minor(d);
}
#undef makedev
#undef major
#undef minor

export namespace rstd::sys::libc
{

using ::sigset_t;
using ::sigemptyset;
using ::sigaddset;
using ::sigismember;
using ::sigpending;
using ::sigwait;
using ::pthread_sigmask;
inline constexpr int signal_block   = SIG_BLOCK;
inline constexpr int signal_setmask = SIG_SETMASK;
inline constexpr int signal_pipe    = SIGPIPE;

using ::sched_yield;
inline auto online_processor_count() noexcept -> long {
    return _rstd_online_processor_count();
}
using ::posix_memalign;
#if RSTD_VENDOR_APPLE
// macOS exposes these as byte-swap macros in <machine/endian.h>; provide
// functions so call sites in socket.cppm can use `libc::htons(...)`.
#undef htons
#undef htonl
#undef ntohs
#undef ntohl
inline auto htons(uint16_t value) noexcept -> uint16_t {
    return __builtin_bswap16(value);
}
inline auto htonl(uint32_t value) noexcept -> uint32_t {
    return __builtin_bswap32(value);
}
inline auto ntohs(uint16_t value) noexcept -> uint16_t {
    return __builtin_bswap16(value);
}
inline auto ntohl(uint32_t value) noexcept -> uint32_t {
    return __builtin_bswap32(value);
}
#else
using ::htons;
using ::htonl;
using ::ntohs;
using ::ntohl;
#endif

using ::clock_gettime;
using ::nanosleep;
using ::gmtime_r;
#if RSTD_VENDOR_APPLE
using ::clockid_t;
inline constexpr ::clockid_t CLOCK_MONOTONIC = static_cast<::clockid_t>(_RSTD_CLOCK_MONOTONIC);
inline constexpr ::clockid_t CLOCK_REALTIME  = static_cast<::clockid_t>(_RSTD_CLOCK_REALTIME);
#else
inline constexpr auto CLOCK_MONOTONIC = _CLOCK_MONOTONIC;
inline constexpr auto CLOCK_REALTIME  = _CLOCK_REALTIME;
#endif
inline constexpr auto EAGAIN        = _EAGAIN;
inline constexpr auto ENOENT        = _ENOENT;
inline constexpr auto EBADF         = _EBADF;
inline constexpr auto EACCES        = _EACCES;
inline constexpr auto EPERM         = _EPERM;
inline constexpr auto ECONNREFUSED  = _ECONNREFUSED;
inline constexpr auto ECONNRESET    = _ECONNRESET;
inline constexpr auto EHOSTUNREACH  = _EHOSTUNREACH;
inline constexpr auto ENETUNREACH   = _ENETUNREACH;
inline constexpr auto ECONNABORTED  = _ECONNABORTED;
inline constexpr auto ENOTCONN      = _ENOTCONN;
inline constexpr auto EADDRINUSE    = _EADDRINUSE;
inline constexpr auto EADDRNOTAVAIL = _EADDRNOTAVAIL;
inline constexpr auto ENETDOWN      = _ENETDOWN;
inline constexpr auto EPIPE         = _EPIPE;
inline constexpr auto EEXIST        = _EEXIST;
inline constexpr auto EWOULDBLOCK   = _EWOULDBLOCK;
inline constexpr auto ENOTDIR       = _ENOTDIR;
inline constexpr auto EISDIR        = _EISDIR;
inline constexpr auto ENOTEMPTY     = _ENOTEMPTY;
inline constexpr auto EROFS         = _EROFS;
inline constexpr auto ELOOP         = _ELOOP;
inline constexpr auto ESTALE        = _ESTALE;
inline constexpr auto HAS_ESTALE    = _HAS_ESTALE;
inline constexpr auto EINVAL        = _EINVAL;
inline constexpr auto ETIMEDOUT     = _ETIMEDOUT;
inline constexpr auto ENOSPC        = _ENOSPC;
inline constexpr auto ESPIPE        = _ESPIPE;
inline constexpr auto EDQUOT        = _EDQUOT;
inline constexpr auto HAS_EDQUOT    = _HAS_EDQUOT;
inline constexpr auto EFBIG         = _EFBIG;
inline constexpr auto EMSGSIZE      = _EMSGSIZE;
inline constexpr auto EBUSY         = _EBUSY;
inline constexpr auto ETXTBSY       = _ETXTBSY;
inline constexpr auto EDEADLK       = _EDEADLK;
inline constexpr auto EXDEV         = _EXDEV;
inline constexpr auto EMLINK        = _EMLINK;
inline constexpr auto ENAMETOOLONG  = _ENAMETOOLONG;
inline constexpr auto E2BIG         = _E2BIG;
inline constexpr auto EINTR         = _EINTR;
inline constexpr auto ESRCH         = _ESRCH;
inline constexpr auto ECHILD        = _ECHILD;
inline constexpr auto ENOSYS        = _ENOSYS;
inline constexpr auto EOPNOTSUPP    = _EOPNOTSUPP;
inline constexpr auto EAFNOSUPPORT  = _EAFNOSUPPORT;
inline constexpr auto ENOMEM        = _ENOMEM;
inline constexpr auto ENOBUFS       = _ENOBUFS;
inline constexpr auto EIO           = _EIO;
inline constexpr auto EINPROGRESS   = _EINPROGRESS;
inline constexpr auto EALREADY      = _EALREADY;
inline constexpr auto EISCONN       = _EISCONN;
inline constexpr auto ECANCELED     = _ECANCELED;

inline auto gmtime_utc(::time_t secs) noexcept -> ::tm {
    ::tm out {};
    ::gmtime_r(&secs, &out);
    return out;
}

inline auto localtime_into(::time_t secs, ::tm& out) noexcept -> bool {
    return ::localtime_r(&secs, &out) != nullptr;
}

using ::isatty;

// ── Process ──────────────────────────────────────────────────────────────
using ::pid_t;
using ::posix_spawn;
using ::posix_spawnp;
using ::posix_spawn_file_actions_t;
using ::posix_spawn_file_actions_init;
using ::posix_spawn_file_actions_destroy;
using ::posix_spawn_file_actions_addclose;
using ::posix_spawn_file_actions_adddup2;
using ::posix_spawn_file_actions_addopen;
using ::posix_spawnattr_t;
using ::posix_spawnattr_init;
using ::posix_spawnattr_destroy;
using ::posix_spawnattr_setpgroup;
using ::posix_spawnattr_setflags;
inline constexpr auto POSIX_SPAWN_SETPGROUP_ = POSIX_SPAWN_SETPGROUP;
using ::setpgid;
using ::fork;
using ::chdir;
using ::execvp;
#if RSTD_VENDOR_APPLE
extern "C" char** environ;
#else
using ::environ;
#endif
using ::mkstemp;
using ::mkdtemp;
using ::waitpid;
inline constexpr auto WNOHANG_ = WNOHANG;
using ::pipe;
#if ! RSTD_VENDOR_APPLE
using ::pipe2;
#endif
using ::close;
using ::dup;
using ::dup2;
using ::read;
using ::write;
using ::kill;
using ::killpg;
using ::lseek;
using ::pread;
using ::pwrite;
using ::fsync;
#if RSTD_VENDOR_APPLE
inline auto fdatasync(int fd) noexcept -> int {
    return ::fsync(fd);
}
#else
using ::fdatasync;
#endif
using ::ftruncate;
using ::mmap;
using ::munmap;
#if RSTD_OS_LINUX
using ::madvise;
inline constexpr auto MADV_DONTNEED_ = MADV_DONTNEED;
#endif
using ::sysconf;
using ::unlink;
using ::rmdir;
using ::link;
using ::symlink;
using ::readlink;
using ::realpath;
using ::open;
using ::openat;
using ::mkdirat;
using ::unlinkat;
using ::renameat;
using ::fcntl;

using PosixSpawnAddChdir = int (*)(posix_spawn_file_actions_t*, const char*);

inline auto get_posix_spawn_addchdir() noexcept -> PosixSpawnAddChdir {
#if defined(__GLIBC__)
    if (::posix_spawn_file_actions_addchdir_np != nullptr) {
        return ::posix_spawn_file_actions_addchdir_np;
    }
    if (::posix_spawn_file_actions_addchdir != nullptr) {
        return ::posix_spawn_file_actions_addchdir;
    }
#endif
    return nullptr;
}

inline auto posix_spawn_reports_exec_error() noexcept -> bool {
#if defined(__GLIBC__)
    const auto* version = ::gnu_get_libc_version();
    auto        major   = 0U;
    auto        minor   = 0U;
    [[unsafe]] {
        while (*version >= '0' && *version <= '9') {
            major = major * 10U + static_cast<unsigned>(*version - '0');
            ++version;
        }
        if (*version == '.') {
            ++version;
            while (*version >= '0' && *version <= '9') {
                minor = minor * 10U + static_cast<unsigned>(*version - '0');
                ++version;
            }
        }
    }
    return major > 2U || (major == 2U && minor >= 24U);
#else
    return true;
#endif
}
using ::chmod;
using ::fchmod;
using ::mkdir;
using ::futimens;
using ::utimensat;
using ::flock;
using ::stat;
using ::fstat;
using ::fstatat;
using ::lstat;
using ::opendir;
using ::fdopendir;
inline auto directory_fd(::DIR* directory) noexcept -> int {
    [[unsafe]] { return dirfd(directory); }
}
using ::readdir;
using ::closedir;
using ::rename;
using ::free;
using ::getuid;
using ::geteuid;
using ::sockaddr_un;
using ::socket;
using ::socketpair;
using ::ioctl;
using ::setsockopt;
using ::bind;
using ::listen;
using ::connect;
using ::accept;
using ::msghdr;
using ::recvmsg;
using ::sendmsg;
using ::recv;
using ::send;
using ::shutdown;
using ::getsockopt;
using ::getsockname;
using ::getpeername;

// ── Type aliases ─────────────────────────────────────────────────────────
using ::mode_t;
using ::off_t;
using ::ssize_t;
using ::time_t;
using ::dev_t;
using ::DIR;
using ::dirent;
using ::sockaddr;
using ::sockaddr_storage;
using ::sockaddr_in;
using ::sockaddr_in6;
using ::socklen_t;

inline auto in6_addr_octet(::in6_addr const& addr, unsigned int index) noexcept -> unsigned char {
    if (index >= sizeof(addr.s6_addr)) ::abort();
    [[unsafe]] { return addr.s6_addr[index]; }
}

inline void set_in6_addr_octet(::in6_addr& addr, unsigned int index, unsigned char value) noexcept {
    if (index >= sizeof(addr.s6_addr)) ::abort();
    [[unsafe]] { addr.s6_addr[index] = value; }
}

/// `struct stat` aliased to avoid clash with the `::stat()` function.
using stat_t = struct ::stat;
/// `struct timespec` aliased to avoid the `struct` keyword leaking into call sites.
using timespec_t = struct ::timespec;
#if RSTD_VENDOR_APPLE
struct itimerspec {
    ::timespec it_interval;
    ::timespec it_value;
};
using itimerspec_t = itimerspec;
#else
using itimerspec_t = struct ::itimerspec;
#endif

inline constexpr auto SIGKILL    = _SIGKILL;
inline constexpr auto O_CLOEXEC  = _O_CLOEXEC;
inline constexpr auto O_NONBLOCK = _O_NONBLOCK;

// ── Open flags / seek whence ─────────────────────────────────────────────
inline constexpr auto O_RDONLY            = _O_RDONLY;
inline constexpr auto O_WRONLY            = _O_WRONLY;
inline constexpr auto O_RDWR              = _O_RDWR;
inline constexpr auto O_CREAT             = _O_CREAT;
inline constexpr auto O_EXCL              = _O_EXCL;
inline constexpr auto O_TRUNC             = _O_TRUNC;
inline constexpr auto O_APPEND            = _O_APPEND;
inline constexpr auto O_NOFOLLOW          = _O_NOFOLLOW;
inline constexpr auto O_DIRECTORY         = _O_DIRECTORY;
inline constexpr auto AT_SYMLINK_NOFOLLOW = _AT_SYMLINK_NOFOLLOW;
inline constexpr auto AT_REMOVEDIR        = _AT_REMOVEDIR;
inline constexpr auto O_ACCMODE           = _O_ACCMODE;
inline constexpr auto DIRECTORY_TRAVERSE  = _DIRECTORY_TRAVERSE;
inline constexpr auto F_DUPFD_CLOEXEC     = _F_DUPFD_CLOEXEC;
inline constexpr auto F_GETFL             = _F_GETFL;
inline constexpr auto F_SETFL             = _F_SETFL;
inline constexpr auto F_GETFD             = _F_GETFD;
inline constexpr auto F_SETFD             = _F_SETFD;
inline constexpr auto FD_CLOEXEC          = _FD_CLOEXEC;
inline constexpr auto SEEK_SET            = _SEEK_SET;
inline constexpr auto SEEK_CUR            = _SEEK_CUR;
inline constexpr auto SEEK_END            = _SEEK_END;

// ── Sockets ─────────────────────────────────────────────────────────────
inline constexpr auto AF_UNIX         = _AF_UNIX;
inline constexpr auto INADDR_LOOPBACK = _INADDR_LOOPBACK;
inline constexpr auto AF_INET         = _AF_INET;
inline constexpr auto AF_INET6        = _AF_INET6;
inline constexpr auto SOCK_STREAM     = _SOCK_STREAM;
inline constexpr auto SOCK_CLOEXEC    = _SOCK_CLOEXEC;
inline constexpr auto SOCK_NONBLOCK   = _SOCK_NONBLOCK;

#if RSTD_VENDOR_APPLE
/// macOS has no `pipe2` syscall; emulate it with `pipe` + `fcntl`.
inline auto pipe2(int fds[2], int flags) noexcept -> int {
    constexpr int supported_flags = O_CLOEXEC | O_NONBLOCK;
    if ((flags & ~supported_flags) != 0) {
        [[unsafe]] { errno = EINVAL; }
        return -1;
    }
    if (::pipe(fds) != 0) return -1;

    auto fail = [&]() noexcept -> int {
        [[unsafe]] {
            const int error = errno;
            ::close(fds[0]);
            ::close(fds[1]);
            errno = error;
        }
        return -1;
    };

    [[unsafe]] {
        if (flags & O_CLOEXEC) {
            const int fd0_flags = ::fcntl(fds[0], F_GETFD, 0);
            if (fd0_flags < 0 || ::fcntl(fds[0], F_SETFD, fd0_flags | FD_CLOEXEC) < 0)
                return fail();
            const int fd1_flags = ::fcntl(fds[1], F_GETFD, 0);
            if (fd1_flags < 0 || ::fcntl(fds[1], F_SETFD, fd1_flags | FD_CLOEXEC) < 0)
                return fail();
        }
        if (flags & O_NONBLOCK) {
            const int fd0_flags = ::fcntl(fds[0], F_GETFL, 0);
            if (fd0_flags < 0 || ::fcntl(fds[0], F_SETFL, fd0_flags | O_NONBLOCK) < 0)
                return fail();
            const int fd1_flags = ::fcntl(fds[1], F_GETFL, 0);
            if (fd1_flags < 0 || ::fcntl(fds[1], F_SETFL, fd1_flags | O_NONBLOCK) < 0)
                return fail();
        }
    }
    return 0;
}
#endif
inline constexpr auto SOL_SOCKET        = _SOL_SOCKET;
inline constexpr auto SO_REUSEADDR      = _SO_REUSEADDR;
inline constexpr auto SO_KEEPALIVE      = _SO_KEEPALIVE;
inline constexpr auto TCP_KEEP_IDLE     = _TCP_KEEP_IDLE;
inline constexpr auto TCP_KEEP_INTERVAL = _TCP_KEEP_INTERVAL;
inline constexpr auto SO_ERROR          = _SO_ERROR;
[[maybe_unused]]
inline constexpr auto IPPROTO_TCP = _IPPROTO_TCP;
inline constexpr auto TCP_NODELAY = _TCP_NODELAY;
[[maybe_unused]]
inline constexpr auto SHUT_RDWR = _SHUT_RDWR;
inline constexpr auto SHUT_WR   = _SHUT_WR;
[[maybe_unused]]
inline constexpr auto MSG_NOSIGNAL = _MSG_NOSIGNAL;

// ── Memory mapping ──────────────────────────────────────────────────────
inline constexpr auto PROT_READ     = _PROT_READ;
inline constexpr auto PROT_WRITE    = _PROT_WRITE;
inline constexpr auto MAP_SHARED    = _MAP_SHARED;
inline constexpr auto MAP_PRIVATE   = _MAP_PRIVATE;
inline constexpr auto MAP_ANONYMOUS = _MAP_ANONYMOUS;
inline constexpr auto SC_PAGESIZE   = _RSTD_SC_PAGESIZE;
inline void* const    MAP_FAILED    = _MAP_FAILED;

// ── Stat mode masks ──────────────────────────────────────────────────────
inline constexpr auto S_IFMT   = _S_IFMT;
inline constexpr auto S_IFREG  = _S_IFREG;
inline constexpr auto S_IFDIR  = _S_IFDIR;
inline constexpr auto S_IFLNK  = _S_IFLNK;
inline constexpr auto S_IFIFO  = _S_IFIFO;
inline constexpr auto S_IFBLK  = _S_IFBLK;
inline constexpr auto S_IFCHR  = _S_IFCHR;
inline constexpr auto S_IFSOCK = _S_IFSOCK;

// ── Dirent type tags ─────────────────────────────────────────────────────
[[maybe_unused]]
inline constexpr auto DT_REG = _DT_REG;
[[maybe_unused]]
inline constexpr auto DT_DIR = _DT_DIR;
[[maybe_unused]]
inline constexpr auto DT_LNK = _DT_LNK;
[[maybe_unused]]
inline constexpr auto DT_FIFO = _DT_FIFO;
[[maybe_unused]]
inline constexpr auto DT_BLK = _DT_BLK;
[[maybe_unused]]
inline constexpr auto DT_CHR = _DT_CHR;
[[maybe_unused]]
inline constexpr auto DT_SOCK = _DT_SOCK;

// ── flock ────────────────────────────────────────────────────────────────
inline constexpr auto LOCK_SH = _LOCK_SH;
inline constexpr auto LOCK_EX = _LOCK_EX;
inline constexpr auto LOCK_NB = _LOCK_NB;
inline constexpr auto LOCK_UN = _LOCK_UN;

// ── utimensat sentinel ───────────────────────────────────────────────────
inline constexpr auto UTIME_OMIT = _UTIME_OMIT;

/// Returns an lvalue reference to the platform `errno`. Use to read and write.
inline auto get_errno() noexcept -> int& {
    [[unsafe]] { return errno; }
}

inline auto makedev(unsigned int ma, unsigned int mi) noexcept -> ::dev_t {
    return _rstd_make_dev(ma, mi);
}
inline auto major(::dev_t d) noexcept -> unsigned int {
    return _rstd_dev_major(d);
}
inline auto minor(::dev_t d) noexcept -> unsigned int {
    return _rstd_dev_minor(d);
}

inline auto wait_exited(int status) -> bool {
    return WIFEXITED(status);
}
inline auto wait_exitstatus(int status) -> int {
    return WEXITSTATUS(status);
}
inline auto wait_signaled(int status) -> bool {
    return WIFSIGNALED(status);
}
inline auto wait_termsig(int status) -> int {
    return WTERMSIG(status);
}

} // namespace rstd::sys::libc
