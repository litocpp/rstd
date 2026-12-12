module;
#include <rstd/macro.hpp>

module rstd;
import :fs;
#if ! RSTD_OS_UNKNOWN
import :env;
import :process;
#endif
import :sys.fs;

using namespace rstd::prelude;
namespace sys_fs = rstd::sys::fs;

namespace rstd::fs
{

rstd::sync::atomic::Atomic<usize> temp_directory_sequence;

auto TempDir::close_best_effort() noexcept -> void {
    if (m_path.is_none()) return;
    if (remove_dir_all(m_path->as_path()).is_ok()) m_path = None();
}

TempDir::TempDir(TempDir&& other) noexcept: m_path(rstd::move(other.m_path)) {
    other.m_path = None();
}

auto TempDir::operator=(TempDir&& other) noexcept -> TempDir& {
    if (this == rstd::addressof(other)) return *this;
    close_best_effort();
    m_path       = rstd::move(other.m_path);
    other.m_path = None();
    return *this;
}

TempDir::~TempDir() noexcept {
    close_best_effort();
}

auto TempDir::make(ref<str> prefix) -> FsResult<TempDir> {
#if RSTD_OS_UNKNOWN
    (void)prefix;
    return Err(Error::from_kind(ErrorKind { ErrorKind::Unsupported }));
#else
    auto base = rstd::env::temp_dir();
    return make_in(base.as_path(), prefix);
#endif
}

auto TempDir::make_in(ref<Path> parent, ref<str> prefix) -> FsResult<TempDir> {
#if RSTD_OS_UNKNOWN
    (void)parent;
    (void)prefix;
    return Err(Error::from_kind(ErrorKind { ErrorKind::Unsupported }));
#else
    using namespace rstd::literals;
    if (prefix.contains("/"_str) || prefix.contains("\\"_str) || prefix.contains("\0"_str))
        return Err(Error::make_const(ErrorKind { ErrorKind::InvalidInput },
                                     "temporary directory prefix must be a file name"));
    auto base = canonicalize(parent);
    if (base.is_err()) return Err(rstd::move(base).unwrap_err());
    constexpr auto attempt_limit = usize(1024);
    for (auto attempt = usize {}; attempt < attempt_limit; ++attempt) {
        auto sequence =
            temp_directory_sequence.fetch_add(usize(1), rstd::sync::atomic::Ordering::Relaxed);
        auto name    = rstd::format("{}-{}-{}", prefix, rstd::process::id(), sequence);
        auto path    = base->join(rstd::path::PathBuf::from(name.as_str()).as_path());
        auto created = create_dir(path.as_path());
        if (created.is_ok()) return Ok(TempDir(rstd::move(path)));
        auto error = rstd::move(created).unwrap_err();
        if (error.kind() != ErrorKind { ErrorKind::AlreadyExists }) {
            return Err(rstd::move(error));
        }
    }
    return Err(Error::make_const(ErrorKind { ErrorKind::AlreadyExists },
                                 "cannot create a unique temporary directory"));
#endif
}

auto TempDir::close() -> FsResult<empty> {
    if (m_path.is_none()) return Ok(empty {});
    auto removed = remove_dir_all(m_path->as_path());
    if (removed.is_err()) return Err(rstd::move(removed).unwrap_err());
    m_path = None();
    return Ok(empty {});
}

auto TempDir::keep() -> rstd::path::PathBuf {
    auto path = rstd::move(m_path).unwrap();
    m_path    = None();
    return path;
}

class MetadataFactory {
public:
    static auto make(sys_fs::MetadataData data) -> Metadata {
        Metadata value;
        value.m_file_type   = FileType { data.file_type };
        value.m_len         = data.len;
        value.m_permissions = Permissions::from_mode(data.permissions);
        value.m_accessed    = rstd::move(data.accessed);
        value.m_modified    = rstd::move(data.modified);
        value.m_created     = rstd::move(data.created);
        value.m_dev         = data.dev;
        value.m_rdev_major  = data.rdev_major;
        value.m_rdev_minor  = data.rdev_minor;
        value.m_ino         = data.ino;
        value.m_mode        = data.mode;
        value.m_nlink       = data.nlink;
        value.m_uid         = data.uid;
        value.m_gid         = data.gid;
        return value;
    }
};

auto metadata_result(io::Result<sys_fs::MetadataData> result) -> FsResult<Metadata> {
    if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
    return Ok(MetadataFactory::make(rstd::move(result).unwrap_unchecked()));
}

auto OpenOptions::data() const -> sys_fs::OpenOptionsData {
    return { .read         = m_read,
             .write        = m_write,
             .append       = m_append,
             .truncate     = m_truncate,
             .create       = m_create,
             .create_new   = m_create_new,
             .custom_flags = m_custom_flags,
             .mode         = m_mode };
}

auto OpenOptions::open(ref<Path> path) const -> FsResult<File> {
    return sys_fs::open(path, data()).map([](OwnedFd fd) {
        return File(rstd::move(fd));
    });
}

auto File::open(ref<Path> path) -> FsResult<File> {
    auto options = OpenOptions::make();
    options.read(true);
    return options.open(path);
}

auto File::create(ref<Path> path) -> FsResult<File> {
    auto options = OpenOptions::make();
    options.write(true).create(true).truncate(true);
    return options.open(path);
}

auto File::create_new(ref<Path> path) -> FsResult<File> {
    auto options = OpenOptions::make();
    options.read(true).write(true).create_new(true);
    return options.open(path);
}

auto File::read(mut_ref<u8[]> buffer) -> FsResult<usize> {
    return sys_fs::read(m_fd.as_raw_fd(), as_bytes_mut(buffer));
}

auto File::read_buf(io::BorrowedCursor buffer) -> FsResult<empty> {
    auto result = sys_fs::read(m_fd.as_raw_fd(), buffer.as_uninit());
    if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
    [[unsafe]] {
        if (! buffer.advance_unchecked(*result))
            return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::InvalidData }));
    }
    return Ok(empty {});
}

auto File::read_size_hint() -> Option<usize> {
    auto info = metadata();
    if (info.is_err()) return None<usize>();
    auto position = seek(SeekFrom::from_current(i64()));
    if (position.is_err()) return None<usize>();
    auto remaining = info->len().saturating_sub(*position);
    auto converted = try_from<usize>(remaining);
    if (converted.is_err()) return None<usize>();
    return Some(*converted);
}

auto File::write(slice<u8> buffer) -> FsResult<usize> {
    return sys_fs::write(m_fd.as_raw_fd(), as_bytes(buffer));
}

auto File::write_all(slice<u8> buffer) -> FsResult<empty> {
    return io::write_all(*this, buffer);
}

auto File::flush() -> FsResult<empty> {
    return Ok(empty {});
}

auto File::seek(SeekFrom position) -> FsResult<u64> {
    return sys_fs::seek(m_fd.as_raw_fd(), position);
}

auto File::sync_all() -> FsResult<empty> {
    return sys_fs::sync_all(m_fd.as_raw_fd());
}

auto File::sync_data() -> FsResult<empty> {
    return sys_fs::sync_data(m_fd.as_raw_fd());
}

auto File::set_len(u64 size) -> FsResult<empty> {
    return sys_fs::set_len(m_fd.as_raw_fd(), size);
}

auto File::read_at(mut_ref<u8[]> buffer, u64 offset) const -> FsResult<usize> {
    return sys_fs::read_at(m_fd.as_raw_fd(), as_bytes_mut(buffer), offset);
}

auto File::read_buf_at(io::BorrowedCursor buffer, u64 offset) const -> FsResult<empty> {
    auto result = sys_fs::read_at(m_fd.as_raw_fd(), buffer.as_uninit(), offset);
    if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
    [[unsafe]] {
        if (! buffer.advance_unchecked(*result))
            return Err(io::Error::from_kind(io::ErrorKind { io::ErrorKind::InvalidData }));
    }
    return Ok(empty {});
}

auto File::write_at(slice<u8> buffer, u64 offset) const -> FsResult<usize> {
    return sys_fs::write_at(m_fd.as_raw_fd(), as_bytes(buffer), offset);
}

auto File::read_exact_at(mut_ref<u8[]> buffer, u64 offset) const -> FsResult<empty> {
    return io::read_exact_at(*this, buffer, offset);
}

auto File::write_all_at(slice<u8> buffer, u64 offset) const -> FsResult<empty> {
    return io::write_all_at(*this, buffer, offset);
}

auto File::lock() -> FsResult<empty> {
    return sys_fs::lock(m_fd.as_raw_fd(), sys_fs::LockMode::Exclusive);
}

auto File::lock_shared() -> FsResult<empty> {
    return sys_fs::lock(m_fd.as_raw_fd(), sys_fs::LockMode::Shared);
}

auto File::try_lock() -> FsResult<empty> {
    return sys_fs::lock(m_fd.as_raw_fd(), sys_fs::LockMode::TryExclusive);
}

auto File::try_lock_shared() -> FsResult<empty> {
    return sys_fs::lock(m_fd.as_raw_fd(), sys_fs::LockMode::TryShared);
}

auto File::unlock() -> FsResult<empty> {
    return sys_fs::lock(m_fd.as_raw_fd(), sys_fs::LockMode::Unlock);
}

auto File::metadata() const -> FsResult<Metadata> {
    return metadata_result(sys_fs::metadata(m_fd.as_raw_fd()));
}

auto File::set_permissions(Permissions permissions) -> FsResult<empty> {
    return sys_fs::set_permissions(m_fd.as_raw_fd(), permissions.mode());
}

auto File::set_times(FileTimes times) -> FsResult<empty> {
    return sys_fs::set_times(m_fd.as_raw_fd(),
                             sys_fs::FileTimesData { times.m_accessed, times.m_modified });
}

auto File::set_modified(rstd::time::SystemTime time) -> FsResult<empty> {
    return set_times(FileTimes::make().set_modified(time));
}

auto File::try_clone() const -> FsResult<File> {
    auto result = m_fd.try_clone();
    if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
    return Ok(File { rstd::move(result).unwrap_unchecked() });
}

auto FileLock::acquire(File file, FileLockMode mode) -> FsResult<FileLock> {
    auto result = mode == FileLockMode::Exclusive ? file.lock() : file.lock_shared();
    if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
    return Ok(FileLock { rstd::move(file) });
}

auto FileLock::try_acquire(File file, FileLockMode mode) -> FsResult<Option<FileLock>> {
    auto result = mode == FileLockMode::Exclusive ? file.try_lock() : file.try_lock_shared();
    if (result.is_err()) {
        auto error = rstd::move(result).unwrap_err_unchecked();
        if (error.kind() == ErrorKind { ErrorKind::WouldBlock }) {
            return Ok(Option<FileLock> {});
        }
        return Err(rstd::move(error));
    }
    return Ok(Some(FileLock { rstd::move(file) }));
}

auto FileLock::unlock() && -> FsResult<File> {
    auto result = m_file.unlock();
    if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
    return Ok(rstd::move(m_file));
}

auto read(ref<Path> path) -> FsResult<Vec<u8>> {
    return read_in(path, ::alloc::Global {});
}

auto read_to_string(ref<Path> path) -> FsResult<String> {
    auto result = read(path);
    if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
    auto bytes = rstd::move(result).unwrap_unchecked();
    if (rstd::str_::validate_utf8(bytes.as_slice()).is_err()) {
        return Err(Error::from_kind(ErrorKind { ErrorKind::InvalidData }));
    }
    [[unsafe]] { return Ok(String::from_utf8_unchecked(rstd::move(bytes))); }
}

auto write(ref<Path> path, slice<u8> contents) -> FsResult<empty> {
    auto file_result = File::create(path);
    if (file_result.is_err()) return Err(rstd::move(file_result).unwrap_err_unchecked());
    auto file = rstd::move(file_result).unwrap_unchecked();
    return io::write_all(file, contents);
}

auto write_atomic(ref<Path> path, slice<u8> contents) -> FsResult<empty> {
    auto parent = path.parent();
    auto name   = path.file_name();
    if (parent.is_none() || name.is_none()) {
        return Err(Error::from_kind(ErrorKind { ErrorKind::InvalidInput }));
    }

    auto temp_file = Option<File> {};
    auto temp_path = rstd::path::PathBuf::make();
    for (usize index {}; index < usize(64); ++index) {
        auto temp_name = rstd::ffi::OsString::from(*name);
        auto suffix    = rstd::format(".tmp.{}", index);
        temp_name.push(rstd::ref<rstd::ffi::OsStr>(suffix.as_str()));
        auto candidate = rstd::path::PathBuf::from(*parent).join(
            rstd::path::PathBuf::from(rstd::move(temp_name)).as_path());
        auto created = File::create_new(candidate.as_path());
        if (created.is_ok()) {
            temp_path = rstd::move(candidate);
            temp_file = Some(rstd::move(created).unwrap_unchecked());
            break;
        }
        auto error = rstd::move(created).unwrap_err_unchecked();
        if (error.kind() != ErrorKind { ErrorKind::AlreadyExists }) {
            return Err(rstd::move(error));
        }
    }
    if (temp_file.is_none()) {
        return Err(Error::make_const(ErrorKind { ErrorKind::AlreadyExists },
                                     "cannot allocate a sibling temporary file"));
    }

    auto written = io::write_all(*temp_file, contents);
    if (written.is_err()) {
        auto error = rstd::move(written).unwrap_err_unchecked();
        temp_file  = None();
        (void)remove_file(temp_path.as_path());
        return Err(rstd::move(error));
    }
    auto flushed = (*temp_file).flush();
    if (flushed.is_err()) {
        auto error = rstd::move(flushed).unwrap_err_unchecked();
        temp_file  = None();
        (void)remove_file(temp_path.as_path());
        return Err(rstd::move(error));
    }
    auto synced = (*temp_file).sync_all();
    if (synced.is_err()) {
        auto error = rstd::move(synced).unwrap_err_unchecked();
        temp_file  = None();
        (void)remove_file(temp_path.as_path());
        return Err(rstd::move(error));
    }

    temp_file     = None();
    auto replaced = rename(temp_path.as_path(), path);
    if (replaced.is_err()) {
        auto error = rstd::move(replaced).unwrap_err_unchecked();
        (void)remove_file(temp_path.as_path());
        return Err(rstd::move(error));
    }
    return Ok(empty {});
}

auto write_atomic_if_changed(ref<Path> path, slice<u8> contents) -> FsResult<WriteOutcome> {
    auto current = read(path);
    if (current.is_ok()) {
        auto bytes = rstd::move(current).unwrap_unchecked();
        if (bytes.len() == contents.len()) {
            auto equal = true;
            for (auto index = usize(); index < bytes.len(); ++index) {
                if (bytes[index] == contents[index]) continue;
                equal = false;
                break;
            }
            if (equal) return Ok(WriteOutcome::Unchanged);
        }

        auto written = write_atomic(path, contents);
        if (written.is_err()) return Err(rstd::move(written).unwrap_err_unchecked());
        return Ok(WriteOutcome::Replaced);
    }

    auto error = rstd::move(current).unwrap_err_unchecked();
    if (error.kind() != ErrorKind { ErrorKind::NotFound }) return Err(rstd::move(error));
    auto written = write_atomic(path, contents);
    if (written.is_err()) return Err(rstd::move(written).unwrap_err_unchecked());
    return Ok(WriteOutcome::Created);
}

auto metadata(ref<Path> path) -> FsResult<Metadata> {
    return metadata_result(sys_fs::metadata(path, true));
}

auto metadata(BorrowedFd fd) -> FsResult<Metadata> {
    return metadata_result(sys_fs::metadata(fd.as_raw_fd()));
}

auto symlink_metadata(ref<Path> path) -> FsResult<Metadata> {
    return metadata_result(sys_fs::metadata(path, false));
}

auto exists(ref<Path> path) -> FsResult<bool> {
    auto result = metadata(path);
    if (result.is_ok()) return Ok(true);
    auto error = rstd::move(result).unwrap_err_unchecked();
    if (error.kind() == ErrorKind { ErrorKind::NotFound }) return Ok(false);
    return Err(rstd::move(error));
}

auto remove_file(ref<Path> path) -> FsResult<empty> {
    return sys_fs::remove_file(path);
}

auto remove_dir(ref<Path> path) -> FsResult<empty> {
    return sys_fs::remove_dir(path);
}

auto rename(ref<Path> from, ref<Path> to) -> FsResult<empty> {
    return sys_fs::rename(from, to);
}

auto hard_link(ref<Path> original, ref<Path> link) -> FsResult<empty> {
    return sys_fs::hard_link(original, link);
}

auto soft_link(ref<Path> original, ref<Path> link) -> FsResult<empty> {
    return sys_fs::soft_link(original, link);
}

auto read_link(ref<Path> path) -> FsResult<rstd::path::PathBuf> {
    return sys_fs::read_link(path);
}

auto canonicalize(ref<Path> path) -> FsResult<rstd::path::PathBuf> {
    return sys_fs::canonicalize(path);
}

auto create_dir(ref<Path> path) -> FsResult<empty> {
    return sys_fs::create_dir(path);
}

auto create_dir_all(ref<Path> path) -> FsResult<empty> {
    if (path.is_empty()) return Ok(empty {});
    auto current = metadata(path);
    if (current.is_ok()) {
        if (rstd::move(current).unwrap_unchecked().is_dir()) return Ok(empty {});
        return Err(Error::from_kind(ErrorKind { ErrorKind::AlreadyExists }));
    }
    auto parent = path.parent();
    if (parent.is_some()) {
        auto result = create_dir_all(*parent);
        if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
    }
    auto result = create_dir(path);
    if (result.is_err()) {
        auto error = rstd::move(result).unwrap_err_unchecked();
        if (error.kind() == ErrorKind { ErrorKind::AlreadyExists }) return Ok(empty {});
        return Err(rstd::move(error));
    }
    return Ok(empty {});
}

auto set_permissions(ref<Path> path, Permissions permissions) -> FsResult<empty> {
    return sys_fs::set_permissions(path, permissions.mode());
}

auto copy(ref<Path> from, ref<Path> to) -> FsResult<u64> {
    auto source_result = File::open(from);
    if (source_result.is_err()) return Err(rstd::move(source_result).unwrap_err_unchecked());
    auto source = rstd::move(source_result).unwrap_unchecked();

    auto metadata = source.metadata();
    if (metadata.is_err()) return Err(rstd::move(metadata).unwrap_err_unchecked());
    auto permissions = rstd::move(metadata).unwrap_unchecked().permissions();

    auto destination_result = OpenOptions::make()
                                  .write(true)
                                  .create(true)
                                  .truncate(true)
                                  .mode(permissions.mode())
                                  .open(to);
    if (destination_result.is_err()) {
        return Err(rstd::move(destination_result).unwrap_err_unchecked());
    }
    auto destination = rstd::move(destination_result).unwrap_unchecked();

    return io::copy(source, destination);
}

auto DirEntry::path() const -> rstd::path::PathBuf {
    return m_parent.join(rstd::ref<rstd::path::Path>(m_name.as_os_str()));
}

auto DirEntry::file_name() const -> rstd::ffi::OsString {
    return rstd::ffi::OsString::from(m_name.as_os_str());
}

auto DirEntry::file_type() const -> FsResult<FileType> {
    if (m_file_type != FileType {}) return Ok(m_file_type);
    auto full_path = path();
    auto result    = symlink_metadata(rstd::ref<rstd::path::Path>(full_path.as_path()));
    if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
    return Ok(rstd::move(result).unwrap_unchecked().file_type());
}

auto DirEntry::metadata() const -> FsResult<Metadata> {
    auto full_path = path();
    return symlink_metadata(rstd::ref<rstd::path::Path>(full_path.as_path()));
}

ReadDir::ReadDir(ReadDir&& other) noexcept
    : m_directory(rstd::move(other.m_directory)), m_parent(rstd::move(other.m_parent)) {
}

auto ReadDir::operator=(ReadDir&& other) noexcept -> ReadDir& {
    if (this != &other) {
        m_directory = rstd::move(other.m_directory);
        m_parent    = rstd::move(other.m_parent);
    }
    return *this;
}

ReadDir::~ReadDir() = default;

auto ReadDir::next() -> Option<FsResult<DirEntry>> {
    return m_directory.next().map([this](auto item) -> FsResult<DirEntry> {
        auto entry = rstd_try(rstd::move(item));
        return Ok(
            DirEntry { m_parent.clone(), entry.name.to_os_string(), FileType { entry.file_type } });
    });
}

auto DirEntries::next() & -> Option<FsResult<DirEntryRef>> {
    return m_directory.next().map([this](auto item) -> FsResult<DirEntryRef> {
        auto entry = rstd_try(rstd::move(item));
        if (entry.file_type == FileTypeKind::Unknown) {
            auto info = rstd_try(sys_fs::metadata_at(m_directory.as_raw_fd(), entry.name, false));
            entry.file_type = info.file_type;
        }
        return Ok(DirEntryRef { FileType { entry.file_type }, entry.name });
    });
}

auto Dir::open(ref<Path> path) -> FsResult<Dir> {
    return open_with(path, OpenOptions::make().read(true));
}

auto Dir::open_nofollow(ref<Path> path) -> FsResult<Dir> {
    return sys_fs::open_directory_nofollow(None(), path).map([](OwnedFd fd) {
        return Dir(rstd::move(fd));
    });
}

auto Dir::open_with(ref<Path> path, const OpenOptions& options) -> FsResult<Dir> {
    return sys_fs::open_directory(path, options.data()).map([](OwnedFd fd) {
        return Dir(rstd::move(fd));
    });
}

auto Dir::open_for_traversal(ref<Path> path) -> FsResult<Dir> {
    return sys_fs::open_directory_for_traversal(path).map([](OwnedFd fd) {
        return Dir(rstd::move(fd));
    });
}

auto Dir::entries() const -> FsResult<DirEntries> {
    return sys_fs::Directory::open_at(m_fd.as_raw_fd()).map([](sys_fs::Directory directory) {
        return DirEntries(rstd::move(directory));
    });
}

auto Dir::open_dir(ref<Path> path) const -> FsResult<Dir> {
    return open_dir_with(path, OpenOptions::make().read(true));
}

auto Dir::open_dir_nofollow(ref<Path> path) const -> FsResult<Dir> {
    return sys_fs::open_directory_nofollow(Some(m_fd.as_raw_fd()), path).map([](OwnedFd fd) {
        return Dir(rstd::move(fd));
    });
}

auto Dir::open_dir_with(ref<Path> path, const OpenOptions& options) const -> FsResult<Dir> {
    return sys_fs::open_at(m_fd.as_raw_fd(), path, options.data(), true).map([](OwnedFd fd) {
        return Dir(rstd::move(fd));
    });
}

auto Dir::open_file(ref<Path> path) const -> FsResult<File> {
    return open_file_with(path, OpenOptions::make().read(true));
}

auto Dir::open_file_with(ref<Path> path, const OpenOptions& options) const -> FsResult<File> {
    return sys_fs::open_at(m_fd.as_raw_fd(), path, options.data(), false).map([](OwnedFd fd) {
        return File(rstd::move(fd));
    });
}

auto Dir::self_metadata() const -> FsResult<Metadata> {
    return metadata_result(sys_fs::metadata(m_fd.as_raw_fd()));
}

auto Dir::metadata(ref<Path> path) const -> FsResult<Metadata> {
    return metadata_result(sys_fs::metadata_at(m_fd.as_raw_fd(), path, true));
}

auto Dir::symlink_metadata(ref<Path> path) const -> FsResult<Metadata> {
    return metadata_result(sys_fs::metadata_at(m_fd.as_raw_fd(), path, false));
}

auto Dir::create_dir(ref<Path> path) const -> FsResult<empty> {
    return sys_fs::create_dir_at(m_fd.as_raw_fd(), path);
}

auto Dir::remove_file(ref<Path> path) const -> FsResult<empty> {
    return sys_fs::remove_at(m_fd.as_raw_fd(), path, false);
}

auto Dir::remove_dir(ref<Path> path) const -> FsResult<empty> {
    return sys_fs::remove_at(m_fd.as_raw_fd(), path, true);
}

auto Dir::rename(ref<Path> from, const Dir& to_dir, ref<Path> to) const -> FsResult<empty> {
    return sys_fs::rename_at(m_fd.as_raw_fd(), from, to_dir.m_fd.as_raw_fd(), to);
}

auto read_dir(ref<Path> path) -> FsResult<ReadDir> {
    auto result = sys_fs::Directory::open(path);
    if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());

    auto parent = rstd::path::PathBuf::from(rstd::ffi::OsString::from(path.as_os_str()));
    return Ok(ReadDir { rstd::move(result).unwrap_unchecked(), rstd::move(parent) });
}

auto remove_dir_all(ref<Path> path) -> FsResult<empty> {
    auto metadata_result = symlink_metadata(path);
    if (metadata_result.is_err()) {
        return Err(rstd::move(metadata_result).unwrap_err_unchecked());
    }
    if (! rstd::move(metadata_result).unwrap_unchecked().is_dir()) return remove_file(path);

    auto directory_result = read_dir(path);
    if (directory_result.is_err()) {
        return Err(rstd::move(directory_result).unwrap_err_unchecked());
    }
    auto directory = rstd::move(directory_result).unwrap_unchecked();
    while (true) {
        auto next = directory.next();
        if (next.is_none()) break;
        auto entry_result = rstd::move(next).unwrap_unchecked();
        if (entry_result.is_err()) return Err(rstd::move(entry_result).unwrap_err_unchecked());
        auto entry       = rstd::move(entry_result).unwrap_unchecked();
        auto child       = entry.path();
        auto type_result = entry.file_type();
        if (type_result.is_err()) return Err(rstd::move(type_result).unwrap_err_unchecked());

        auto type = type_result.unwrap_unchecked();
#if defined(_WIN32)
        if (! type.is_dir()) {
            auto child_metadata = symlink_metadata(child.as_path());
            if (child_metadata.is_err()) {
                return Err(rstd::move(child_metadata).unwrap_err_unchecked());
            }
            auto permissions = child_metadata.unwrap_unchecked().permissions();
            if (permissions.readonly()) {
                permissions.set_readonly(false);
                auto changed = set_permissions(child.as_path(), permissions);
                if (changed.is_err()) return Err(rstd::move(changed).unwrap_err_unchecked());
            }
        }
#endif
        FsResult<empty> result = type.is_dir()
                                     ? remove_dir_all(rstd::ref<rstd::path::Path>(child.as_path()))
                                     : remove_file(rstd::ref<rstd::path::Path>(child.as_path()));
        if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
    }
#if defined(_WIN32)
    auto directory_metadata = symlink_metadata(path);
    if (directory_metadata.is_err()) {
        return Err(rstd::move(directory_metadata).unwrap_err_unchecked());
    }
    auto permissions = directory_metadata.unwrap_unchecked().permissions();
    if (permissions.readonly()) {
        permissions.set_readonly(false);
        auto changed = set_permissions(path, permissions);
        if (changed.is_err()) return Err(rstd::move(changed).unwrap_err_unchecked());
    }
#endif
    return remove_dir(path);
}

} // namespace rstd::fs
