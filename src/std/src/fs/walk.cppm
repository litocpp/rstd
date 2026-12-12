export module rstd:fs.walk;
export import :fs;
import rstd.error;
import rstd.alloc;

using namespace rstd::prelude;
using ::alloc::sync::Arc;
using rstd::ffi::OsStr;
using rstd::ffi::OsString;
using rstd::path::Path;
using rstd::path::PathBuf;

namespace rstd::fs
{

export class WalkError {
    enum class Kind
    {
        Io,
        Loop
    };
    using Cause = Choice<choice_case<Kind::Io, io::Error>, choice_case<Kind::Loop, PathBuf>>;
    PathBuf m_path;
    usize   m_depth;
    Cause   m_cause;

    WalkError(ref<Path> path, usize depth, Cause cause)
        : m_path(PathBuf::from(path)), m_depth(depth), m_cause(rstd::move(cause)) {}

public:
    static auto from_io(ref<Path> path, usize depth, io::Error error) -> WalkError;
    static auto from_loop(ref<Path> path, usize depth, ref<Path> ancestor) -> WalkError;
    auto path() const noexcept [[clang::lifetimebound]] -> ref<Path> { return m_path.as_path(); }
    auto depth() const noexcept -> usize { return m_depth; }
    auto io_error() const noexcept [[clang::lifetimebound]] -> Option<ref<io::Error>>;
    auto loop_ancestor() const noexcept [[clang::lifetimebound]] -> Option<ref<Path>>;
    auto into_io_error() && -> Option<io::Error>;
};

struct WalkInfo {
    FileType type;
    bool     followed {};
    usize    depth {};
    usize    name_start {};
    usize    relative_start {};
};

class WalkState;
export class WalkCursorEntry;

/// An independent entry. An entry from make_at retains the starting directory for metadata queries.
export class WalkEntry {
    PathBuf          m_path;
    Option<Arc<Dir>> m_anchor;
    WalkInfo         m_info;

    WalkEntry(PathBuf path, Option<Arc<Dir>> anchor, WalkInfo info)
        : m_path(rstd::move(path)), m_anchor(rstd::move(anchor)), m_info(info) {}
    friend class WalkState;
    friend class WalkCursorEntry;

public:
    auto path() const noexcept [[clang::lifetimebound]] -> ref<Path> { return m_path.as_path(); }
    auto relative_path() const noexcept [[clang::lifetimebound]] -> ref<Path>;
    auto into_path() && -> PathBuf { return rstd::move(m_path); }
    auto file_name() const noexcept [[clang::lifetimebound]] -> ref<OsStr>;
    auto file_type() const noexcept -> FileType { return m_info.type; }
    auto depth() const noexcept -> usize { return m_info.depth; }
    auto path_is_symlink() const noexcept -> bool {
        return m_info.followed || m_info.type.is_symlink();
    }
    auto metadata() const -> Result<Metadata, WalkError>;
    auto clone() const -> WalkEntry;
};

export class [[safety::borrowed]] WalkCursorEntry {
    ref<WalkEntry>   m_entry;
    Option<ref<Dir>> m_parent;

    WalkCursorEntry(ref<WalkEntry> entry, Option<ref<Dir>> parent) noexcept
        : m_entry(entry), m_parent(parent) {}
    friend class WalkState;

public:
    auto parent() const noexcept -> Option<ref<Dir>> { return m_parent; }
    auto path() const noexcept -> ref<Path> { return m_entry->path(); }
    auto relative_path() const noexcept -> ref<Path> { return m_entry->relative_path(); }
    auto file_name() const noexcept -> ref<OsStr> { return m_entry->file_name(); }
    auto file_type() const noexcept -> FileType { return m_entry->file_type(); }
    auto depth() const noexcept -> usize { return m_entry->depth(); }
    auto path_is_symlink() const noexcept -> bool { return m_entry->path_is_symlink(); }
    auto metadata() const -> Result<Metadata, WalkError>;
    auto into_owned() const -> WalkEntry { return m_entry->clone(); }
};

struct WalkOptions {
    usize min_depth {};
    usize max_depth { usize::MAX };
    bool  contents_first {};
    bool  follow_links {};
    bool  follow_root_links { true };
    bool  same_file_system {};
    bool  sorted {};
};

struct WalkIdentity {
    u64         device {};
    u64         inode {};
    friend auto operator==(WalkIdentity, WalkIdentity) noexcept -> bool = default;
};

struct WalkAncestor {
    PathBuf      path;
    Dir          dir;
    WalkIdentity identity;
};

struct WalkChild {
    OsString name;
    FileType type;
};

struct WalkFrame {
    Dir            dir;
    DirEntries     entries;
    WalkInfo       info;
    usize          path_length;
    WalkIdentity   identity;
    Vec<WalkChild> buffered;
    usize          index {};
    bool           collected {};

    auto next(bool sorted) -> io::Result<Option<tuple<ref<OsStr>, FileType>>>;
};

class WalkState {
    enum class Stage
    {
        Start,
        Read,
        Descend,
        AfterFile,
        AfterDir,
        FinishDir,
        YieldDir,
        Done
    };
    WalkOptions       m_options;
    WalkEntry         m_current;
    Vec<WalkFrame>    m_stack;
    Vec<WalkAncestor> m_ancestors;
    Stage             m_stage { Stage::Start };

    auto parent() const -> Option<ref<Dir>>;
    auto io_failure(io::Error error) const -> WalkError;
    auto prepare_root() -> Result<bool, WalkError>;
    auto prepare_child(ref<OsStr> name, FileType type) -> Result<bool, WalkError>;
    void remember_ancestors();
    auto check_loop(WalkIdentity identity) const -> Result<empty, WalkError>;
    auto descend() -> Result<bool, WalkError>;
    auto advance() -> Result<bool, WalkError>;

public:
    WalkState(PathBuf root, Option<Arc<Dir>> parent, WalkOptions options)
        : m_options(options), m_current(rstd::move(root), rstd::move(parent), {}) {}
    auto next() -> Option<Result<WalkCursorEntry, WalkError>>;
    void skip_current_dir();
    void prune();
};

export class WalkDir;
export class WalkIter;

/// A streaming traversal. Entries and parent handles borrow until the next advance, move or drop.
export class WalkCursor {
    Option<WalkState> m_state;

    explicit WalkCursor(WalkState state): m_state(Some(rstd::move(state))) {}
    friend class WalkDir;
    friend class WalkIter;
    void prune() {
        if (m_state.is_some()) m_state->prune();
    }

public:
    WalkCursor(WalkCursor&& other) noexcept: m_state(other.m_state.take()) {}
    auto operator=(WalkCursor&& other) noexcept -> WalkCursor&;
    auto next() & [[clang::lifetimebound]] -> Option<Result<WalkCursorEntry, WalkError>>;
    void skip_current_dir();
};

template<typename Iter, typename Predicate, typename E>
class WalkFilter;

template<typename Iter>
class WalkAdapters : public DefaultInClass<Iter, iter::Iterator> {
public:
    /// In preorder a rejected directory is pruned before it is opened.
    template<typename Predicate>
    auto filter_entry(Predicate predicate) && {
        using E = typename Iter::Item::error_type;
        auto check =
            [predicate = rstd::move(predicate)](const WalkEntry& entry) mutable -> Result<bool, E> {
            return Ok(predicate(entry));
        };
        return WalkFilter<Iter, decltype(check), E>(rstd::move(static_cast<Iter&>(*this)),
                                                    rstd::move(check));
    }

    template<typename Predicate>
    auto try_filter_entry(Predicate predicate) && {
        using Decision = mtp::invoke_result_t<Predicate&, const WalkEntry&>;
        using E        = typename Decision::error_type;
        return WalkFilter<Iter, Predicate, E>(rstd::move(static_cast<Iter&>(*this)),
                                              rstd::move(predicate));
    }
};

export class WalkIter : public WalkAdapters<WalkIter> {
    WalkCursor m_cursor;

    explicit WalkIter(WalkCursor cursor): m_cursor(rstd::move(cursor)) {}
    friend class WalkDir;
    template<typename, typename, typename>
    friend class WalkFilter;
    void prune() { m_cursor.prune(); }

public:
    using Item                         = Result<WalkEntry, WalkError>;
    static constexpr bool PROVEN_FUSED = true;
    auto                  next() -> Option<Item>;
    void                  skip_current_dir() { m_cursor.skip_current_dir(); }
};

template<typename Iter, typename Predicate, typename E>
class WalkFilter : public WalkAdapters<WalkFilter<Iter, Predicate, E>> {
    Iter      m_iter;
    Predicate m_predicate;

    template<typename, typename, typename>
    friend class WalkFilter;
    void prune() { m_iter.prune(); }

public:
    using Item                         = Result<WalkEntry, E>;
    static constexpr bool PROVEN_FUSED = true;
    WalkFilter(Iter iter, Predicate predicate)
        : m_iter(rstd::move(iter)), m_predicate(rstd::move(predicate)) {}

    auto next() -> Option<Item> {
        while (auto item = m_iter.next()) {
            if (item->is_err()) {
                auto error = item->unwrap_err();
                if constexpr (mtp::same_as<decltype(error), E>)
                    return Some(Item(Err(rstd::move(error))));
                else
                    return Some(Item(Err(rstd::into<E>(rstd::move(error)))));
            }
            auto entry    = item->unwrap();
            auto decision = m_predicate(static_cast<const WalkEntry&>(entry));
            if (decision.is_ok() && *decision) return Some(Item(Ok(rstd::move(entry))));
            prune();
            if (decision.is_err()) return Some(Item(Err(decision.unwrap_err())));
        }
        return None();
    }
    void skip_current_dir() { m_iter.skip_current_dir(); }
};

/// Depth-first traversal. I/O starts on the first advance, including validation of make_at names.
export class WalkDir {
    PathBuf          m_root;
    Option<Arc<Dir>> m_parent;
    WalkOptions      m_options;

    WalkDir(ref<Path> root, Option<Arc<Dir>> parent)
        : m_root(PathBuf::from(root)), m_parent(rstd::move(parent)) {}

public:
    static auto make(ref<Path> root) -> WalkDir { return WalkDir(root, None()); }
    static auto make_at(Dir parent, ref<Path> name) -> WalkDir {
        return WalkDir(name, Some(Arc<Dir>::make(rstd::move(parent))));
    }

    auto min_depth(usize value) & -> WalkDir& {
        m_options.min_depth = value;
        return *this;
    }
    auto min_depth(usize value) && -> WalkDir { return rstd::move(min_depth(value)); }

    auto max_depth(usize value) & -> WalkDir& {
        m_options.max_depth = value;
        return *this;
    }
    auto max_depth(usize value) && -> WalkDir { return rstd::move(max_depth(value)); }

    auto contents_first(bool value) & -> WalkDir& {
        m_options.contents_first = value;
        return *this;
    }
    auto contents_first(bool value) && -> WalkDir { return rstd::move(contents_first(value)); }

    auto follow_links(bool value) & -> WalkDir& {
        m_options.follow_links = value;
        return *this;
    }
    auto follow_links(bool value) && -> WalkDir { return rstd::move(follow_links(value)); }

    auto follow_root_links(bool value) & -> WalkDir& {
        m_options.follow_root_links = value;
        return *this;
    }
    auto follow_root_links(bool value) && -> WalkDir {
        return rstd::move(follow_root_links(value));
    }

    auto same_file_system(bool value) & -> WalkDir& {
        m_options.same_file_system = value;
        return *this;
    }
    auto same_file_system(bool value) && -> WalkDir { return rstd::move(same_file_system(value)); }

    auto sort_by_file_name() & -> WalkDir& {
        m_options.sorted = true;
        return *this;
    }
    auto sort_by_file_name() && -> WalkDir { return rstd::move(sort_by_file_name()); }
    auto into_cursor() && -> WalkCursor {
        return WalkCursor(WalkState(rstd::move(m_root), rstd::move(m_parent), m_options));
    }
    auto into_iter() && -> WalkIter { return WalkIter(rstd::move(*this).into_cursor()); }
};

} // namespace rstd::fs

namespace rstd
{

template<>
struct Impl<fmt::Display, fs::WalkError> : ImplBase<fs::WalkError> {
    auto fmt(fmt::Formatter& f) const -> bool;
};

template<>
struct Impl<fmt::Debug, fs::WalkError> : Impl<fmt::Display, fs::WalkError> {};

template<>
struct Impl<error::Error, fs::WalkError> : DefaultInImpl<error::Error, fs::WalkError> {
    auto source() const noexcept [[clang::lifetimebound]] -> Option<error::ErrorRef> {
        auto cause = this->self().io_error();
        if (cause.is_some()) return Some(dyn<error::Error>::from_ref(**cause));
        return None();
    }
};

} // namespace rstd
