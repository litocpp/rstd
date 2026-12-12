export module rstd:fs;
export import :fs.types;
export import rstd.io;
export import :path;
export import :time;
import rstd.os.fd;
import :sys.fs;

using rstd::ffi::OsStr;
using rstd::io::Error;
using rstd::io::ErrorKind;
using rstd::io::SeekFrom;
using rstd::os::fd::BorrowedFd;
using rstd::os::fd::OwnedFd;
using rstd::os::fd::RawFd;
using rstd::path::Path;
using namespace rstd::prelude;

template<typename T>
using FsResult = rstd::io::Result<T>;

namespace rstd::fs
{

inline constexpr u32 PERMISSION_WRITE_MASK { rstd::uint32_t(0222) };

class MetadataFactory;

export class File;
export class FileLock;
export class Metadata;
export class ReadDir;
export class Dir;
export class DirEntries;

export class TempDir {
    Option<rstd::path::PathBuf> m_path;

    explicit TempDir(rstd::path::PathBuf path): m_path(Some(rstd::move(path))) {}
    auto close_best_effort() noexcept -> void;

public:
    TempDir() noexcept                         = default;
    TempDir(const TempDir&)                    = delete;
    auto operator=(const TempDir&) -> TempDir& = delete;
    TempDir(TempDir&& other) noexcept;
    auto operator=(TempDir&& other) noexcept -> TempDir&;
    ~TempDir() noexcept;

    static auto make(ref<str> prefix) -> FsResult<TempDir>;
    static auto make_in(ref<Path> parent, ref<str> prefix) -> FsResult<TempDir>;
    auto        path() const noexcept -> ref<Path> { return m_path->as_path(); }
    auto        close() -> FsResult<empty>;
    auto        keep() -> rstd::path::PathBuf;
};

export enum class FileLockMode {
    Shared,
    Exclusive,
};

export enum class WriteOutcome {
    Created,
    Replaced,
    Unchanged,
};

export class FileType {
    FileTypeKind m_kind { FileTypeKind::Unknown };

    explicit FileType(FileTypeKind kind) noexcept: m_kind(kind) {}
    friend class MetadataFactory;
    friend class ReadDir;
    friend class DirEntries;

public:
    FileType() noexcept = default;

    auto is_file() const noexcept -> bool { return m_kind == FileTypeKind::File; }
    auto is_dir() const noexcept -> bool { return m_kind == FileTypeKind::Directory; }
    auto is_symlink() const noexcept -> bool { return m_kind == FileTypeKind::Symlink; }
    auto is_fifo() const noexcept -> bool { return m_kind == FileTypeKind::Fifo; }
    auto is_block_device() const noexcept -> bool { return m_kind == FileTypeKind::BlockDevice; }
    auto is_char_device() const noexcept -> bool { return m_kind == FileTypeKind::CharDevice; }
    auto is_socket() const noexcept -> bool { return m_kind == FileTypeKind::Socket; }

    friend auto operator==(FileType, FileType) noexcept -> bool = default;
};

export class Permissions {
    u32 m_mode {};

public:
    Permissions() noexcept = default;

    auto readonly() const noexcept -> bool { return (m_mode & PERMISSION_WRITE_MASK) == u32 {}; }

    void set_readonly(bool readonly) noexcept {
        if (readonly)
            m_mode &= ~PERMISSION_WRITE_MASK;
        else
            m_mode |= PERMISSION_WRITE_MASK;
    }

    auto        mode() const noexcept -> u32 { return m_mode; }
    void        set_mode(u32 mode) noexcept { m_mode = mode; }
    static auto from_mode(u32 mode) noexcept -> Permissions { return Permissions { mode }; }

private:
    explicit Permissions(u32 mode) noexcept: m_mode(mode) {}
};

export class FileTimes {
    Option<rstd::time::SystemTime> m_accessed {};
    Option<rstd::time::SystemTime> m_modified {};

    friend class File;

public:
    static auto make() noexcept -> FileTimes { return {}; }

    auto set_accessed(rstd::time::SystemTime time) noexcept -> FileTimes& {
        m_accessed = Some(time);
        return *this;
    }

    auto set_modified(rstd::time::SystemTime time) noexcept -> FileTimes& {
        m_modified = Some(time);
        return *this;
    }
};

export class Metadata {
    FileType                       m_file_type {};
    u64                            m_len {};
    Permissions                    m_permissions {};
    Option<rstd::time::SystemTime> m_accessed {};
    Option<rstd::time::SystemTime> m_modified {};
    Option<rstd::time::SystemTime> m_created {};
    u64                            m_dev {};
    u32                            m_rdev_major {};
    u32                            m_rdev_minor {};
    u64                            m_ino {};
    u32                            m_mode {};
    u64                            m_nlink {};
    u32                            m_uid {};
    u32                            m_gid {};

    friend class MetadataFactory;

    static auto time_result(Option<rstd::time::SystemTime> const& value)
        -> FsResult<rstd::time::SystemTime> {
        if (value.is_none()) {
            return Err(Error::from_kind(ErrorKind { ErrorKind::Unsupported }));
        }
        auto copied = *value;
        return Ok(rstd::move(copied));
    }

public:
    auto file_type() const noexcept -> FileType { return m_file_type; }
    auto is_dir() const noexcept -> bool { return m_file_type.is_dir(); }
    auto is_file() const noexcept -> bool { return m_file_type.is_file(); }
    auto is_symlink() const noexcept -> bool { return m_file_type.is_symlink(); }
    auto len() const noexcept -> u64 { return m_len; }
    auto permissions() const noexcept -> Permissions { return m_permissions; }
    auto modified() const -> FsResult<rstd::time::SystemTime> { return time_result(m_modified); }
    auto accessed() const -> FsResult<rstd::time::SystemTime> { return time_result(m_accessed); }
    auto created() const -> FsResult<rstd::time::SystemTime> { return time_result(m_created); }
    auto dev() const noexcept -> u64 { return m_dev; }
    auto rdev_major() const noexcept -> u32 { return m_rdev_major; }
    auto rdev_minor() const noexcept -> u32 { return m_rdev_minor; }
    auto ino() const noexcept -> u64 { return m_ino; }
    auto mode() const noexcept -> u32 { return m_mode; }
    auto nlink() const noexcept -> u64 { return m_nlink; }
    auto uid() const noexcept -> u32 { return m_uid; }
    auto gid() const noexcept -> u32 { return m_gid; }
    auto size() const noexcept -> u64 { return m_len; }
};

export class OpenOptions {
    bool m_read { false };
    bool m_write { false };
    bool m_append { false };
    bool m_truncate { false };
    bool m_create { false };
    bool m_create_new { false };
    bool m_nofollow {};
    bool m_nonblock {};
    i32  m_custom_flags {};
    u32  m_mode { rstd::uint32_t(0666) };

    auto data() const -> rstd::sys::fs::OpenOptionsData;
    friend class Dir;

public:
    static auto make() noexcept -> OpenOptions { return {}; }

    auto read(bool value) noexcept -> OpenOptions& {
        m_read = value;
        return *this;
    }
    auto write(bool value) noexcept -> OpenOptions& {
        m_write = value;
        return *this;
    }
    auto append(bool value) noexcept -> OpenOptions& {
        m_append = value;
        return *this;
    }
    auto truncate(bool value) noexcept -> OpenOptions& {
        m_truncate = value;
        return *this;
    }
    auto create(bool value) noexcept -> OpenOptions& {
        m_create = value;
        return *this;
    }
    auto create_new(bool value) noexcept -> OpenOptions& {
        m_create_new = value;
        return *this;
    }
    /// Reject a final symbolic link, including all Windows reparse points.
    auto nofollow(bool value) noexcept -> OpenOptions& {
        m_nofollow = value;
        return *this;
    }
    /// Request O_NONBLOCK on Unix. Ignored on Windows. Regular file I/O may still block.
    auto nonblock(bool value) noexcept -> OpenOptions& {
        m_nonblock = value;
        return *this;
    }
    auto custom_flags(i32 flags) noexcept -> OpenOptions& {
        m_custom_flags = flags;
        return *this;
    }
    auto mode(u32 mode) noexcept -> OpenOptions& {
        m_mode = mode;
        return *this;
    }

    auto open(ref<Path> path) const -> FsResult<File>;
};

export class File {
    OwnedFd m_fd;

public:
    File() noexcept = default;
    explicit File(OwnedFd fd) noexcept: m_fd(rstd::move(fd)) {}

    static auto open(ref<Path> path) -> FsResult<File>;
    static auto create(ref<Path> path) -> FsResult<File>;
    static auto create_new(ref<Path> path) -> FsResult<File>;
    static auto options() noexcept -> OpenOptions { return OpenOptions::make(); }

    auto read_buf(io::BorrowedCursor buffer) -> FsResult<empty>;
    auto read_size_hint() -> Option<usize>;
    auto read(mut_ref<u8[]> buffer) -> FsResult<usize>;
    auto write(slice<u8> buffer) -> FsResult<usize>;
    auto write_all(slice<u8> buffer) -> FsResult<empty>;
    auto flush() -> FsResult<empty>;
    auto seek(SeekFrom position) -> FsResult<u64>;
    auto sync_all() -> FsResult<empty>;
    auto sync_data() -> FsResult<empty>;
    auto set_len(u64 size) -> FsResult<empty>;
    /// Windows reopens the file for positional reads; restrictive sharing modes may reject them.
    auto read_buf_at(io::BorrowedCursor buffer, u64 offset) const -> FsResult<empty>;
    auto read_at(mut_ref<u8[]> buffer, u64 offset) const -> FsResult<usize>;
    auto write_at(slice<u8> buffer, u64 offset) const -> FsResult<usize>;
    auto read_exact_at(mut_ref<u8[]> buffer, u64 offset) const -> FsResult<empty>;
    auto write_all_at(slice<u8> buffer, u64 offset) const -> FsResult<empty>;
    auto lock() -> FsResult<empty>;
    auto lock_shared() -> FsResult<empty>;
    auto try_lock() -> FsResult<empty>;
    auto try_lock_shared() -> FsResult<empty>;
    auto unlock() -> FsResult<empty>;
    auto metadata() const -> FsResult<Metadata>;
    auto set_permissions(Permissions permissions) -> FsResult<empty>;
    auto set_times(FileTimes times) -> FsResult<empty>;
    auto set_modified(rstd::time::SystemTime time) -> FsResult<empty>;
    auto try_clone() const -> FsResult<File>;

    auto as_raw_fd() const noexcept -> RawFd { return m_fd.as_raw_fd(); }
    auto as_fd() const noexcept [[clang::lifetimebound]] -> BorrowedFd { return m_fd.as_fd(); }
    auto into_owned_fd() && noexcept -> OwnedFd { return rstd::move(m_fd); }
    auto into_raw_fd() && noexcept -> RawFd { return rstd::move(m_fd).into_raw_fd(); }

    /// Takes ownership of an open file descriptor.
    [[unsafe]]
    static auto from_raw_fd(RawFd fd) noexcept -> File {
        [[unsafe]] { return File { OwnedFd::from_raw_fd(fd) }; }
    }
};

export class [[safety::borrowed]] DirEntryRef {
    ref<OsStr> m_name;
    FileType   m_type;

    DirEntryRef(FileType type, ref<OsStr> name [[clang::lifetimebound]]
                ) noexcept
        : m_name(name), m_type(type) {}
    friend class DirEntries;

public:
    auto file_name() const noexcept -> ref<OsStr> { return m_name; }
    auto file_type() const noexcept -> FileType { return m_type; }
};

export class DirEntries {
    rstd::sys::fs::Directory m_directory;

    explicit DirEntries(rstd::sys::fs::Directory directory) noexcept
        : m_directory(rstd::move(directory)) {}
    friend class Dir;

public:
    DirEntries(DirEntries const&)                        = delete;
    auto operator=(DirEntries const&) -> DirEntries&     = delete;
    DirEntries(DirEntries&&) noexcept                    = default;
    auto operator=(DirEntries&&) noexcept -> DirEntries& = default;

    /// The name is borrowed until the next advance, move or destruction of this stream.
    auto next() & [[clang::lifetimebound]] -> Option<FsResult<DirEntryRef>>;
};

// Paths use native resolution relative to this handle, not a confined directory boundary.
// Windows relative operations use NT paths (backslash separators, no DOS normalization).
// Only open_file/open_file_with also accept absolute DOS paths on Windows.
// Windows open_with opens existing directories; use create_dir for creation.
// Relative Windows opens support reparse/backup flags, rejecting other custom flags.
export class Dir {
    OwnedFd m_fd;
    explicit Dir(OwnedFd fd) noexcept: m_fd(rstd::move(fd)) {}

public:
    Dir(const Dir&)                               = delete;
    Dir(Dir&&) noexcept                           = default;
    auto        operator=(Dir&&) noexcept -> Dir& = default;
    static auto open(ref<Path> path) -> FsResult<Dir>;
    /// Reject a final symbolic link, including all Windows reparse points.
    static auto open_nofollow(ref<Path> path) -> FsResult<Dir>;
    static auto open_with(ref<Path> path, const OpenOptions& options) -> FsResult<Dir>;
    static auto open_for_traversal(ref<Path> path) -> FsResult<Dir>;
    auto        try_clone() const -> FsResult<Dir> {
        return m_fd.try_clone().map([](OwnedFd fd) {
            return Dir(rstd::move(fd));
        });
    }
    /// Opens an independent stream, requesting permission to list this directory.
    auto entries() const -> FsResult<DirEntries>;
    auto open_dir(ref<Path> path) const -> FsResult<Dir>;
    /// Applies open_nofollow's final-component check relative to this directory.
    auto open_dir_nofollow(ref<Path> path) const -> FsResult<Dir>;
    auto open_dir_with(ref<Path> path, const OpenOptions& options) const -> FsResult<Dir>;
    auto open_file(ref<Path> path) const -> FsResult<File>;
    auto open_file_with(ref<Path> path, const OpenOptions& options) const -> FsResult<File>;
    auto self_metadata() const -> FsResult<Metadata>;
    auto metadata(ref<Path> path) const -> FsResult<Metadata>;
    auto symlink_metadata(ref<Path> path) const -> FsResult<Metadata>;
    auto create_dir(ref<Path> path) const -> FsResult<empty>;
    auto remove_file(ref<Path> path) const -> FsResult<empty>;
    auto remove_dir(ref<Path> path) const -> FsResult<empty>;
    auto rename(ref<Path> from, const Dir& to_dir, ref<Path> to) const -> FsResult<empty>;

    auto as_raw_fd() const noexcept -> RawFd { return m_fd.as_raw_fd(); }
    auto as_fd() const noexcept [[clang::lifetimebound]] -> BorrowedFd { return m_fd.as_fd(); }
    auto into_raw_fd() && noexcept -> RawFd { return rstd::move(m_fd).into_raw_fd(); }
    /// Takes ownership of an open directory descriptor.
    [[unsafe]]
    static auto from_raw_fd(RawFd fd) noexcept -> Dir {
        [[unsafe]] { return Dir(OwnedFd::from_raw_fd(fd)); }
    }
};

export class FileLock {
    File m_file;

    explicit FileLock(File file) noexcept: m_file(rstd::move(file)) {}

public:
    FileLock(FileLock const&)                        = delete;
    auto operator=(FileLock const&) -> FileLock&     = delete;
    FileLock(FileLock&&) noexcept                    = default;
    auto operator=(FileLock&&) noexcept -> FileLock& = default;
    ~FileLock()                                      = default;

    static auto acquire(File file, FileLockMode mode) -> FsResult<FileLock>;
    static auto try_acquire(File file, FileLockMode mode) -> FsResult<Option<FileLock>>;

    auto file() const noexcept -> ref<File> { return ref<File>::from_ref(m_file); }
    auto file_mut() noexcept -> mut_ref<File> { return mut_ref<File>::from_ref(m_file); }
    auto unlock() && -> FsResult<File>;
};

export template<typename A>
    requires Impled<A, rstd::alloc::Allocator>
auto read_in(ref<Path> path, A allocator) -> FsResult<Vec<u8, A>> {
    auto opened = File::open(path);
    if (opened.is_err()) return Err(opened.unwrap_err_unchecked());
    auto file   = opened.unwrap_unchecked();
    auto output = Vec<u8, A>::make_in(rstd::move(allocator));
    auto result = io::read_to_end(file, output);
    if (result.is_err()) return Err(result.unwrap_err_unchecked());
    return Ok(rstd::move(output));
}

export auto read(ref<Path> path) -> FsResult<Vec<u8>>;
export auto read_to_string(ref<Path> path) -> FsResult<String>;
export auto write(ref<Path> path, slice<u8> contents) -> FsResult<empty>;
export auto write_atomic(ref<Path> path, slice<u8> contents) -> FsResult<empty>;
export auto write_atomic_if_changed(ref<Path> path, slice<u8> contents) -> FsResult<WriteOutcome>;
export auto metadata(ref<Path> path) -> FsResult<Metadata>;
export auto metadata(BorrowedFd fd) -> FsResult<Metadata>;
export auto symlink_metadata(ref<Path> path) -> FsResult<Metadata>;
export auto exists(ref<Path> path) -> FsResult<bool>;
export auto remove_file(ref<Path> path) -> FsResult<empty>;
export auto remove_dir(ref<Path> path) -> FsResult<empty>;
export auto rename(ref<Path> from, ref<Path> to) -> FsResult<empty>;
export auto hard_link(ref<Path> original, ref<Path> link) -> FsResult<empty>;
export auto soft_link(ref<Path> original, ref<Path> link) -> FsResult<empty>;
export auto read_link(ref<Path> path) -> FsResult<rstd::path::PathBuf>;
export auto canonicalize(ref<Path> path) -> FsResult<rstd::path::PathBuf>;
export auto create_dir(ref<Path> path) -> FsResult<empty>;
export auto create_dir_all(ref<Path> path) -> FsResult<empty>;
export auto set_permissions(ref<Path> path, Permissions permissions) -> FsResult<empty>;
export auto copy(ref<Path> from, ref<Path> to) -> FsResult<u64>;

export class DirEntry {
    rstd::path::PathBuf m_parent;
    rstd::ffi::OsString m_name;
    FileType            m_file_type;

    DirEntry(rstd::path::PathBuf parent, rstd::ffi::OsString name, FileType type)
        : m_parent(rstd::move(parent)), m_name(rstd::move(name)), m_file_type(type) {}
    friend class ReadDir;

public:
    auto path() const -> rstd::path::PathBuf;
    auto file_name() const -> rstd::ffi::OsString;
    auto file_type() const -> FsResult<FileType>;
    auto metadata() const -> FsResult<Metadata>;
};

export class ReadDir : public DefaultInClass<ReadDir, iter::Iterator> {
    rstd::sys::fs::Directory m_directory;
    rstd::path::PathBuf      m_parent;

    ReadDir(rstd::sys::fs::Directory directory, rstd::path::PathBuf parent) noexcept
        : m_directory(rstd::move(directory)), m_parent(rstd::move(parent)) {}
    friend auto read_dir(ref<Path> path) -> FsResult<ReadDir>;

public:
    using Item = FsResult<DirEntry>;

    ReadDir() noexcept             = default;
    ReadDir(ReadDir const&)        = delete;
    auto operator=(ReadDir const&) = delete;
    ReadDir(ReadDir&& other) noexcept;
    auto operator=(ReadDir&& other) noexcept -> ReadDir&;
    ~ReadDir();

    auto next() -> Option<FsResult<DirEntry>>;
};

export auto read_dir(ref<Path> path) -> FsResult<ReadDir>;
export auto remove_dir_all(ref<Path> path) -> FsResult<empty>;

} // namespace rstd::fs

namespace rstd
{

template<>
struct Impl<os::fd::IntoRawFd, fs::File> : ImplBase<fs::File> {
    auto into_raw_fd() noexcept -> os::fd::RawFd { return rstd::move(this->self()).into_raw_fd(); }
};

template<>
struct Impl<os::fd::FromRawFd, fs::File> {
    [[unsafe]]
    static auto from_raw_fd(os::fd::RawFd fd) noexcept -> fs::File {
        [[unsafe]] { return fs::File::from_raw_fd(fd); }
    }
};

template<>
struct Impl<io::Read, fs::File> : DefaultInImpl<io::Read, fs::File> {
    auto read(mut_ref<u8[]> buffer) -> io::Result<usize> { return this->self().read(buffer); }
    auto read_buf(io::BorrowedCursor buffer) -> io::Result<empty> {
        return this->self().read_buf(rstd::move(buffer));
    }
};

template<typename A>
    requires Impled<A, alloc::Allocator>
struct Impl<io::ReadToEnd<A>, fs::File> : ImplBase<fs::File> {
    auto read_to_end(::alloc::vec::Vec<u8, A>& output) -> io::Result<usize> {
        return io::default_read_to_end(this->self(), output, this->self().read_size_hint());
    }
};

template<>
struct Impl<io::Write, fs::File> : ImplBase<fs::File> {
    auto write(slice<u8> buffer) -> io::Result<usize> { return this->self().write(buffer); }
    auto flush() -> io::Result<empty> { return this->self().flush(); }
};

template<>
struct Impl<io::Seek, fs::File> : ImplBase<fs::File> {
    auto seek(io::SeekFrom position) -> io::Result<u64> { return this->self().seek(position); }
};

template<>
struct Impl<io::ReadAt, fs::File> : DefaultInImpl<io::ReadAt, fs::File> {
    auto read_at(mut_ref<u8[]> buffer, u64 offset) const -> io::Result<usize> {
        return this->self().read_at(buffer, offset);
    }
    auto read_buf_at(io::BorrowedCursor buffer, u64 offset) const -> io::Result<empty> {
        return this->self().read_buf_at(rstd::move(buffer), offset);
    }
};

template<>
struct Impl<io::WriteAt, fs::File> : ImplBase<fs::File> {
    auto write_at(slice<u8> buffer, u64 offset) const -> io::Result<usize> {
        return this->self().write_at(buffer, offset);
    }
};

} // namespace rstd
