module;
#include <rstd/macro.hpp>
module rstd;
import :sys.fs.unix;
import :sys.fs.contract;
import :fs.types;
import rstd.io;
import rstd.os.fd;
import :path;
import rstd.sys.libc;
import :time;
import rstd.alloc;

using rstd::mem::MaybeUninit;
#if RSTD_VENDOR_APPLE
#define _RSTD_STAT_ATIM st_atimespec
#define _RSTD_STAT_MTIM st_mtimespec
#else
#define _RSTD_STAT_ATIM st_atim
#define _RSTD_STAT_MTIM st_mtim
#endif

using rstd::io::ErrorKind;
using rstd::io::SeekFrom;
using rstd::io::error::Error;
using rstd::os::fd::OwnedFd;
using rstd::os::fd::RawFd;
using rstd::path::Path;
using rstd::path::PathBuf;
using rstd::ffi::CStr;
using rstd::ffi::OsStr;
using rstd::ffi::OsString;
using ::alloc::ffi::CString;
using ::alloc::vec::Vec;
namespace libc = rstd::sys::libc;

template<typename T>
using IOResult = rstd::io::Result<T>;

using rstd::sys::libc::DIR;

namespace rstd::sys::fs::unix
{

Directory::Directory(libc::DIR* handle) noexcept: m_handle(handle) {
}

auto path_cstring(ref<Path> path) -> IOResult<CString> {
    auto result = path.to_cstring();
    if (result.is_err()) return Err(Error::from_kind(ErrorKind { ErrorKind::InvalidInput }));
    return Ok(rstd::move(result).unwrap_unchecked());
}

auto last_error() noexcept -> Error {
    return Error::from_raw_os_error(i32(libc::get_errno()));
}

auto file_type_from_mode(libc::mode_t mode) noexcept -> rstd::fs::FileTypeKind {
    switch (mode & libc::S_IFMT) {
    case libc::S_IFREG: return rstd::fs::FileTypeKind::File;
    case libc::S_IFDIR: return rstd::fs::FileTypeKind::Directory;
    case libc::S_IFLNK: return rstd::fs::FileTypeKind::Symlink;
    case libc::S_IFIFO: return rstd::fs::FileTypeKind::Fifo;
    case libc::S_IFBLK: return rstd::fs::FileTypeKind::BlockDevice;
    case libc::S_IFCHR: return rstd::fs::FileTypeKind::CharDevice;
    case libc::S_IFSOCK: return rstd::fs::FileTypeKind::Socket;
    default: return rstd::fs::FileTypeKind::Unknown;
    }
}

auto file_type_from_dirent(unsigned char type) noexcept -> rstd::fs::FileTypeKind {
    switch (type) {
    case libc::DT_REG: return rstd::fs::FileTypeKind::File;
    case libc::DT_DIR: return rstd::fs::FileTypeKind::Directory;
    case libc::DT_LNK: return rstd::fs::FileTypeKind::Symlink;
    case libc::DT_FIFO: return rstd::fs::FileTypeKind::Fifo;
    case libc::DT_BLK: return rstd::fs::FileTypeKind::BlockDevice;
    case libc::DT_CHR: return rstd::fs::FileTypeKind::CharDevice;
    case libc::DT_SOCK: return rstd::fs::FileTypeKind::Socket;
    default: return rstd::fs::FileTypeKind::Unknown;
    }
}

auto metadata_from_stat(libc::stat_t const& stat) -> MetadataData {
    auto mode = static_cast<libc::mode_t>(stat.st_mode);
    return MetadataData {
        .file_type   = file_type_from_mode(mode),
        .len         = u64(stat.st_size),
        .permissions = u32(mode & 0777u),
        .accessed    = rstd::time::SystemTime::from_unix_time(i64(stat._RSTD_STAT_ATIM.tv_sec),
                                                              u32(stat._RSTD_STAT_ATIM.tv_nsec)),
        .modified    = rstd::time::SystemTime::from_unix_time(i64(stat._RSTD_STAT_MTIM.tv_sec),
                                                              u32(stat._RSTD_STAT_MTIM.tv_nsec)),
        .created     = None(),
        .dev         = u64(stat.st_dev),
        .rdev_major  = u32(libc::major(stat.st_rdev)),
        .rdev_minor  = u32(libc::minor(stat.st_rdev)),
        .ino         = u64(stat.st_ino),
        .mode        = u32(mode),
        .nlink       = u64(stat.st_nlink),
        .uid         = u32(stat.st_uid),
        .gid         = u32(stat.st_gid),
    };
}

auto access_mode(OpenOptionsData const& options) -> IOResult<int> {
    if (options.read && ! options.write && ! options.append) return Ok(libc::O_RDONLY);
    if (! options.read && options.write && ! options.append) return Ok(libc::O_WRONLY);
    if (options.read && options.write && ! options.append) return Ok(libc::O_RDWR);
    if (! options.read && options.append) return Ok(libc::O_WRONLY | libc::O_APPEND);
    if (options.read && options.append) return Ok(libc::O_RDWR | libc::O_APPEND);
    return Err(Error::from_raw_os_error(i32(libc::EINVAL)));
}

auto creation_mode(OpenOptionsData const& options) -> IOResult<int> {
    if (! options.write && ! options.append &&
        (options.truncate || options.create || options.create_new)) {
        return Err(Error::from_raw_os_error(i32(libc::EINVAL)));
    }
    if (options.append && options.truncate && ! options.create_new) {
        return Err(Error::from_raw_os_error(i32(libc::EINVAL)));
    }
    if (options.create_new) return Ok(libc::O_CREAT | libc::O_EXCL);
    if (options.create && options.truncate) return Ok(libc::O_CREAT | libc::O_TRUNC);
    if (options.create) return Ok(libc::O_CREAT);
    if (options.truncate) return Ok(libc::O_TRUNC);
    return Ok(0);
}

constexpr auto off_t_max() noexcept -> rstd::uint64_t {
    static_assert(sizeof(libc::off_t) <= sizeof(rstd::uint64_t));
    constexpr auto bits = static_cast<rstd::uint32_t>(sizeof(libc::off_t) * 8);
    if constexpr (libc::off_t(-1) < libc::off_t(0)) {
        return static_cast<rstd::uint64_t>((rstd::uint128_t(1) << (bits - 1)) - 1);
    } else {
        return static_cast<rstd::uint64_t>(~rstd::uint128_t(0) >> (128 - bits));
    }
}

auto checked_off_t(u64 value) -> IOResult<libc::off_t> {
    auto native = value.to_primitive();
    if (native > off_t_max()) {
        return Err(Error::from_kind(ErrorKind { ErrorKind::InvalidInput }));
    }
    return Ok(static_cast<libc::off_t>(native));
}

auto open_flags(const OpenOptionsData& options) -> IOResult<int> {
    auto access   = rstd_try(access_mode(options));
    auto creation = rstd_try(creation_mode(options));
    auto flags    = access | creation | (options.custom_flags.to_primitive() & ~libc::O_ACCMODE) |
                    libc::O_CLOEXEC;
    if (options.nofollow) flags |= libc::O_NOFOLLOW;
    if (options.nonblock) flags |= libc::O_NONBLOCK;
    return Ok(flags);
}

auto open_impl(Option<RawFd> parent, ref<Path> path, const OpenOptionsData& options, bool directory)
    -> IOResult<OwnedFd> {
    auto flags = rstd_try(open_flags(options));
    if (options.nofollow) {
        // A trailing slash would make the final name an intermediate component for O_NOFOLLOW.
        auto bytes = ref<OsStr>::encoded_bytes(path.as_os_str());
        auto end   = bytes.len();
        while (end > usize {} && bytes[end - usize(1)] == u8('/')) --end;
        if (end > usize {} && end != bytes.len()) {
            if (flags & libc::O_CREAT)
                return Err(Error::from_kind(ErrorKind { ErrorKind::InvalidInput }));
            directory = true;
            [[unsafe]] {
                path = ref<Path>(
                    ref<OsStr>::from_encoded_bytes_unchecked(bytes.subslice(usize {}, end)));
            }
        }
    }
    if (directory) flags |= libc::O_DIRECTORY;
    auto value = rstd_try(path_cstring(path));
    auto mode  = static_cast<libc::mode_t>(options.mode.to_primitive());
    while (true) {
        auto fd = parent.is_some() ? libc::openat(*parent, value.as_ptr(), flags, mode)
                                   : libc::open(value.as_ptr(), flags, mode);
        if (fd < 0) {
            if (libc::get_errno() == libc::EINTR) continue;
            return Err(last_error());
        }
        OwnedFd handle;
        [[unsafe]] { handle = OwnedFd::from_raw_fd(fd); }
        // Custom flags such as O_PATH can return a handle to the link itself.
        if (options.nofollow && options.custom_flags != i32 {}) {
            auto info = rstd_try(metadata(fd));
            if (info.file_type == rstd::fs::FileTypeKind::Symlink)
                return Err(Error::from_kind(ErrorKind { ErrorKind::FilesystemLoop }));
        }
        return Ok(rstd::move(handle));
    }
}

auto open(ref<Path> path, const OpenOptionsData& options) -> IOResult<OwnedFd> {
    return open_impl(None(), path, options, false);
}

auto open_directory(ref<Path> path, const OpenOptionsData& options) -> IOResult<OwnedFd> {
    return open_impl(None(), path, options, true);
}

auto open_directory_for_traversal(ref<Path> path) -> IOResult<OwnedFd> {
    auto value = rstd_try(path_cstring(path));
    auto flags = libc::O_CLOEXEC | libc::O_DIRECTORY | libc::DIRECTORY_TRAVERSE;
    while (true) {
        auto fd = libc::open(value.as_ptr(), flags, 0);
        if (fd >= 0) {
            [[unsafe]] { return Ok(OwnedFd::from_raw_fd(fd)); }
        }
        if (libc::get_errno() != libc::EINTR) return Err(last_error());
    }
}

auto open_at(RawFd parent, ref<Path> path, const OpenOptionsData& options, bool directory)
    -> IOResult<OwnedFd> {
    return open_impl(Some(parent), path, options, directory);
}

auto metadata_at(RawFd parent, ref<Path> path, bool follow) -> IOResult<MetadataData> {
    auto         value = rstd_try(path_cstring(path));
    libc::stat_t info {};
    while (libc::fstatat(parent, value.as_ptr(), &info, follow ? 0 : libc::AT_SYMLINK_NOFOLLOW) !=
           0) {
        if (libc::get_errno() != libc::EINTR) return Err(last_error());
    }
    return Ok(metadata_from_stat(info));
}

auto create_dir_at(RawFd parent, ref<Path> path) -> IOResult<empty> {
    auto value = rstd_try(path_cstring(path));
    if (libc::mkdirat(parent, value.as_ptr(), 0777) != 0) return Err(last_error());
    return Ok(empty {});
}

auto remove_at(RawFd parent, ref<Path> path, bool directory) -> IOResult<empty> {
    auto value = rstd_try(path_cstring(path));
    if (libc::unlinkat(parent, value.as_ptr(), directory ? libc::AT_REMOVEDIR : 0) != 0)
        return Err(last_error());
    return Ok(empty {});
}

auto rename_at(RawFd parent, ref<Path> from, RawFd destination, ref<Path> to) -> IOResult<empty> {
    auto source = rstd_try(path_cstring(from));
    auto target = rstd_try(path_cstring(to));
    if (libc::renameat(parent, source.as_ptr(), destination, target.as_ptr()) != 0)
        return Err(last_error());
    return Ok(empty {});
}

template<typename Byte>
auto read_impl(RawFd fd, mut_ref<Byte[]> buffer) -> IOResult<usize> {
    while (true) {
        auto count = libc::read(fd, buffer.as_raw_ptr(), buffer.len().to_primitive());
        if (count >= 0) return Ok(usize(count));
        if (libc::get_errno() != libc::EINTR) return Err(last_error());
    }
}

auto read(RawFd fd, mut_ref<MaybeUninit<byte>[]> buffer) -> IOResult<usize> {
    return read_impl(fd, buffer);
}

auto read(RawFd fd, mut_ref<byte[]> buffer) -> IOResult<usize> {
    return read_impl(fd, buffer);
}

auto write(RawFd fd, slice<byte> buffer) -> IOResult<usize> {
    while (true) {
        auto count = libc::write(fd, buffer.as_raw_ptr(), buffer.len().to_primitive());
        if (count >= 0) return Ok(usize(count));
        if (libc::get_errno() != libc::EINTR) return Err(last_error());
    }
}

auto seek(RawFd fd, SeekFrom position) -> IOResult<u64> {
    int         whence = libc::SEEK_SET;
    libc::off_t offset = 0;
    switch (position.which) {
    case SeekFrom::Which::Start:
        whence = libc::SEEK_SET;
        {
            auto converted = checked_off_t(position.start);
            if (converted.is_err()) return Err(converted.unwrap_err_unchecked());
            offset = converted.unwrap_unchecked();
        }
        break;
    case SeekFrom::Which::End:
        whence = libc::SEEK_END;
        offset = static_cast<libc::off_t>(position.offset.to_primitive());
        break;
    case SeekFrom::Which::Current:
        whence = libc::SEEK_CUR;
        offset = static_cast<libc::off_t>(position.offset.to_primitive());
        break;
    }
    auto result = libc::lseek(fd, offset, whence);
    if (result < 0) return Err(last_error());
    return Ok(u64(result));
}

auto sync_all(RawFd fd) -> IOResult<empty> {
    if (libc::fsync(fd) < 0) return Err(last_error());
    return Ok(empty {});
}

auto sync_data(RawFd fd) -> IOResult<empty> {
    if (libc::fdatasync(fd) < 0) return Err(last_error());
    return Ok(empty {});
}

auto set_len(RawFd fd, u64 size) -> IOResult<empty> {
    auto converted = checked_off_t(size);
    if (converted.is_err()) return Err(converted.unwrap_err_unchecked());
    while (libc::ftruncate(fd, converted.unwrap_unchecked()) < 0) {
        if (libc::get_errno() != libc::EINTR) return Err(last_error());
    }
    return Ok(empty {});
}

template<typename Byte>
auto read_at_impl(RawFd fd, mut_ref<Byte[]> buffer, u64 offset) -> IOResult<usize> {
    auto converted = checked_off_t(offset);
    if (converted.is_err()) return Err(converted.unwrap_err_unchecked());
    while (true) {
        auto count = libc::pread(
            fd, buffer.as_raw_ptr(), buffer.len().to_primitive(), converted.unwrap_unchecked());
        if (count >= 0) return Ok(usize(count));
        if (libc::get_errno() != libc::EINTR) return Err(last_error());
    }
}

auto read_at(RawFd fd, mut_ref<MaybeUninit<byte>[]> buffer, u64 offset) -> IOResult<usize> {
    return read_at_impl(fd, buffer, offset);
}

auto read_at(RawFd fd, mut_ref<byte[]> buffer, u64 offset) -> IOResult<usize> {
    return read_at_impl(fd, buffer, offset);
}

auto write_at(RawFd fd, slice<byte> buffer, u64 offset) -> IOResult<usize> {
    auto converted = checked_off_t(offset);
    if (converted.is_err()) return Err(converted.unwrap_err_unchecked());
    while (true) {
        auto count = libc::pwrite(
            fd, buffer.as_raw_ptr(), buffer.len().to_primitive(), converted.unwrap_unchecked());
        if (count >= 0) return Ok(usize(count));
        if (libc::get_errno() != libc::EINTR) return Err(last_error());
    }
}

auto lock(RawFd fd, LockMode mode) -> IOResult<empty> {
    int operation = libc::LOCK_EX;
    switch (mode) {
    case LockMode::Exclusive: operation = libc::LOCK_EX; break;
    case LockMode::Shared: operation = libc::LOCK_SH; break;
    case LockMode::TryExclusive: operation = libc::LOCK_EX | libc::LOCK_NB; break;
    case LockMode::TryShared: operation = libc::LOCK_SH | libc::LOCK_NB; break;
    case LockMode::Unlock: operation = libc::LOCK_UN; break;
    }
    while (libc::flock(fd, operation) < 0) {
        auto error = libc::get_errno();
        if (error == libc::EINTR && (mode == LockMode::Exclusive || mode == LockMode::Shared)) {
            continue;
        }
        if (error == libc::EWOULDBLOCK &&
            (mode == LockMode::TryExclusive || mode == LockMode::TryShared)) {
            return Err(Error::from_kind(ErrorKind { ErrorKind::WouldBlock }));
        }
        return Err(Error::from_raw_os_error(i32(error)));
    }
    return Ok(empty {});
}

auto metadata(RawFd fd) -> IOResult<MetadataData> {
    libc::stat_t value {};
    if (libc::fstat(fd, &value) < 0) return Err(last_error());
    return Ok(metadata_from_stat(value));
}

auto metadata(ref<Path> path, bool follow) -> IOResult<MetadataData> {
    auto path_value = path_cstring(path);
    if (path_value.is_err()) return Err(path_value.unwrap_err_unchecked());
    auto         value    = rstd::move(path_value).unwrap_unchecked();
    auto         raw_path = value.as_ptr();
    libc::stat_t stat {};
    auto         result = follow ? libc::stat(raw_path, &stat) : libc::lstat(raw_path, &stat);
    if (result < 0) return Err(last_error());
    return Ok(metadata_from_stat(stat));
}

auto set_permissions(RawFd fd, u32 mode) -> IOResult<empty> {
    if (libc::fchmod(fd, static_cast<libc::mode_t>(mode.to_primitive())) < 0) {
        return Err(last_error());
    }
    return Ok(empty {});
}

auto set_permissions(ref<Path> path, u32 mode) -> IOResult<empty> {
    auto path_value = path_cstring(path);
    if (path_value.is_err()) return Err(path_value.unwrap_err_unchecked());
    auto value    = rstd::move(path_value).unwrap_unchecked();
    auto raw_path = value.as_ptr();
    if (libc::chmod(raw_path, static_cast<libc::mode_t>(mode.to_primitive())) < 0) {
        return Err(last_error());
    }
    return Ok(empty {});
}

auto set_times(RawFd fd, FileTimesData times) -> IOResult<empty> {
    libc::timespec_t values[2];
    auto fill = [](Option<rstd::time::SystemTime> const& source, libc::timespec_t& target) {
        if (source.is_some()) {
            auto value     = (*source).as_unix_time();
            target.tv_sec  = static_cast<libc::time_t>(value.seconds.to_primitive());
            target.tv_nsec = static_cast<long>(value.nanoseconds.to_primitive());
        } else {
            target.tv_sec  = 0;
            target.tv_nsec = libc::UTIME_OMIT;
        }
    };
    [[unsafe]] {
        fill(times.accessed, values[0]);
        fill(times.modified, values[1]);
    }
    if (libc::futimens(fd, values) < 0) return Err(last_error());
    return Ok(empty {});
}

auto run_path(ref<Path> path, int (*operation)(const char*)) -> IOResult<empty> {
    auto path_value = path_cstring(path);
    if (path_value.is_err()) return Err(path_value.unwrap_err_unchecked());
    auto value = rstd::move(path_value).unwrap_unchecked();
    [[unsafe]] {
        if (operation(value.as_ptr()) < 0) return Err(last_error());
    }
    return Ok(empty {});
}

auto run_paths(ref<Path> first, ref<Path> second, int (*operation)(const char*, const char*))
    -> IOResult<empty> {
    auto first_value = path_cstring(first);
    if (first_value.is_err()) return Err(first_value.unwrap_err_unchecked());
    auto second_value = path_cstring(second);
    if (second_value.is_err()) return Err(second_value.unwrap_err_unchecked());
    auto first_path  = rstd::move(first_value).unwrap_unchecked();
    auto second_path = rstd::move(second_value).unwrap_unchecked();
    [[unsafe]] {
        if (operation(first_path.as_ptr(), second_path.as_ptr()) < 0) return Err(last_error());
    }
    return Ok(empty {});
}

auto remove_file(ref<Path> path) -> IOResult<empty> {
    return run_path(path, libc::unlink);
}

auto remove_dir(ref<Path> path) -> IOResult<empty> {
    return run_path(path, libc::rmdir);
}

auto rename(ref<Path> from, ref<Path> to) -> IOResult<empty> {
    return run_paths(from, to, libc::rename);
}

auto hard_link(ref<Path> original, ref<Path> link) -> IOResult<empty> {
    return run_paths(original, link, libc::link);
}

auto soft_link(ref<Path> original, ref<Path> link) -> IOResult<empty> {
    return run_paths(original, link, libc::symlink);
}

auto read_link(ref<Path> path) -> IOResult<PathBuf> {
    auto path_value = path_cstring(path);
    if (path_value.is_err()) return Err(path_value.unwrap_err_unchecked());
    auto value    = rstd::move(path_value).unwrap_unchecked();
    auto raw_path = value.as_ptr();

    rstd::size_t capacity = 256;
    while (true) {
        auto bytes = Vec<u8>::with_capacity(usize(capacity));
        bytes.resize(usize(capacity), u8 {});
        auto count = [&] {
            [[unsafe]] {
                auto raw = as_bytes_mut(bytes.as_mut_slice().as_mut_ref());
                return libc::readlink(
                    raw_path, reinterpret_cast<char*>(raw.as_raw_ptr()), capacity);
            }
        }();
        if (count < 0) return Err(last_error());
        auto length = static_cast<rstd::size_t>(count);
        if (length < capacity) {
            while (bytes.len().to_primitive() > length) (void)bytes.pop();
            [[unsafe]] {
                return Ok(PathBuf::from(OsString::from_encoded_bytes_unchecked(rstd::move(bytes))));
            }
        }
        capacity *= 2;
    }
}

auto canonicalize(ref<Path> path) -> IOResult<PathBuf> {
    auto path_value = path_cstring(path);
    if (path_value.is_err()) return Err(path_value.unwrap_err_unchecked());
    auto value = rstd::move(path_value).unwrap_unchecked();
    auto raw   = libc::realpath(value.as_ptr(), nullptr);
    if (! raw) return Err(last_error());
    [[unsafe]] {
        auto bytes = Vec<u8>::from(CStr::from_ptr(raw).to_bytes());
        libc::free(raw);
        return Ok(PathBuf::from(OsString::from_encoded_bytes_unchecked(rstd::move(bytes))));
    }
}

auto create_dir(ref<Path> path) -> IOResult<empty> {
    auto path_value = path_cstring(path);
    if (path_value.is_err()) return Err(path_value.unwrap_err_unchecked());
    auto value = rstd::move(path_value).unwrap_unchecked();
    if (libc::mkdir(value.as_ptr(), 0777) < 0) {
        return Err(last_error());
    }
    return Ok(empty {});
}

void Directory::close() noexcept {
    if (m_handle) (void)libc::closedir(m_handle);
    m_handle = nullptr;
}

Directory::Directory(Directory&& other) noexcept: m_handle(other.m_handle) {
    other.m_handle = nullptr;
}

auto Directory::operator=(Directory&& other) noexcept -> Directory& {
    if (this != &other) {
        close();
        m_handle       = other.m_handle;
        other.m_handle = nullptr;
    }
    return *this;
}

Directory::~Directory() {
    close();
}

auto Directory::open(ref<Path> path) -> IOResult<Directory> {
    auto path_value = path_cstring(path);
    if (path_value.is_err()) return Err(path_value.unwrap_err_unchecked());
    auto value  = rstd::move(path_value).unwrap_unchecked();
    auto handle = libc::opendir(value.as_ptr());
    if (! handle) return Err(last_error());
    return Ok(Directory { handle });
}

auto Directory::open_at(RawFd dir) -> IOResult<Directory> {
    using namespace rstd::literals;
    // A duplicated descriptor would share the caller's directory offset.
    auto fd     = rstd_try(unix::open_at(dir, "."_str, { .read = true, .nofollow = true }, true));
    auto handle = libc::fdopendir(fd.as_raw_fd());
    if (! handle) return Err(last_error());
    (void)rstd::move(fd).into_raw_fd();
    return Ok(Directory { handle });
}

auto Directory::as_raw_fd() const noexcept -> RawFd {
    return m_handle ? libc::directory_fd(m_handle) : rstd::os::fd::INVALID_RAW_FD;
}

auto Directory::next() -> Option<IOResult<DirectoryEntryData>> {
    if (! m_handle) return None();
    while (true) {
        libc::get_errno() = 0;
        auto entry        = libc::readdir(m_handle);
        if (! entry) {
            auto error = libc::get_errno();
            if (error == libc::EINTR) continue;
            close();
            if (error == 0) return None();
            return Some(IOResult<DirectoryEntryData>(Err(Error::from_raw_os_error(i32(error)))));
        }
        [[unsafe]] {
            auto name = entry->d_name;
            if (name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0))) continue;
            auto c_name = CStr::from_ptr(name);
            return Some(IOResult<DirectoryEntryData>(Ok(DirectoryEntryData {
                .name      = ref<OsStr>::from_encoded_bytes_unchecked(c_name.to_bytes()),
                .file_type = file_type_from_dirent(entry->d_type),
            })));
        }
    }
}

} // namespace rstd::sys::fs::unix
