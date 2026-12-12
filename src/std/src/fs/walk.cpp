module;
#include <rstd/macro.hpp>

module rstd;
import :fs.walk;
import rstd.alloc;
import rstd.error;

using namespace rstd::prelude;
using namespace rstd::literals;
using ::alloc::sync::Arc;
using rstd::ffi::OsStr;
using rstd::path::Path;
using rstd::path::PathBuf;

namespace rstd::fs
{

auto WalkError::from_io(ref<Path> path, usize depth, io::Error error) -> WalkError {
    return WalkError(path, depth, Cause::with<Kind::Io>(rstd::move(error)));
}

auto WalkError::from_loop(ref<Path> path, usize depth, ref<Path> ancestor) -> WalkError {
    return WalkError(path, depth, Cause::with<Kind::Loop>(PathBuf::from(ancestor)));
}

auto WalkError::io_error() const noexcept -> Option<ref<io::Error>> {
    if (! m_cause.is<Kind::Io>()) return None();
    return Some(ref<io::Error>::from_ref(m_cause.as<Kind::Io>()));
}

auto WalkError::loop_ancestor() const noexcept -> Option<ref<Path>> {
    if (! m_cause.is<Kind::Loop>()) return None();
    return Some(m_cause.as<Kind::Loop>().as_path());
}

auto WalkError::into_io_error() && -> Option<io::Error> {
    if (! m_cause.is<Kind::Io>()) return None();
    return Some(rstd::move(m_cause.as<Kind::Io>()));
}

auto walk_path_part(ref<Path> path, usize start, usize end) noexcept -> ref<Path> {
    auto bytes = ref<OsStr>::encoded_bytes(path.as_os_str());
    // Both offsets are saved at component boundaries when pushing a name.
    [[unsafe]] {
        return ref<Path>(
            ref<OsStr>::from_encoded_bytes_unchecked(bytes.subslice(start, end - start)));
    }
}

auto WalkEntry::relative_path() const noexcept -> ref<Path> {
    if (depth() == usize {}) return {};
    return walk_path_part(path(), m_info.relative_start, m_path.len());
}

auto WalkEntry::file_name() const noexcept -> ref<OsStr> {
    if (depth() == usize {}) return path().file_name().unwrap_or(path().as_os_str());
    return walk_path_part(path(), m_info.name_start, m_path.len()).as_os_str();
}

auto walk_metadata(Option<ref<Dir>> parent, ref<Path> name, bool follow) -> io::Result<Metadata> {
    if (parent.is_some())
        return follow ? (*parent)->metadata(name) : (*parent)->symlink_metadata(name);
    return follow ? fs::metadata(name) : fs::symlink_metadata(name);
}

auto WalkEntry::metadata() const -> Result<Metadata, WalkError> {
    Option<ref<Dir>> anchor;
    if (m_anchor.is_some()) anchor = Some(m_anchor->deref());
    return walk_metadata(anchor, path(), m_info.followed).map_err([this](io::Error error) {
        return WalkError::from_io(path(), depth(), rstd::move(error));
    });
}

auto WalkEntry::clone() const -> WalkEntry {
    Option<Arc<Dir>> anchor;
    if (m_anchor.is_some()) anchor = Some(m_anchor->clone());
    return WalkEntry(m_path.clone(), rstd::move(anchor), m_info);
}

auto WalkCursorEntry::metadata() const -> Result<Metadata, WalkError> {
    if (m_parent.is_none()) return m_entry->metadata();
    return walk_metadata(m_parent, file_name(), m_entry->m_info.followed)
        .map_err([this](io::Error error) {
            return WalkError::from_io(path(), depth(), rstd::move(error));
        });
}

auto WalkFrame::next(bool sorted) -> io::Result<Option<tuple<ref<OsStr>, FileType>>> {
    using Child = tuple<ref<OsStr>, FileType>;
    if (! collected) {
        while (auto item = entries.next()) {
            auto entry = rstd_try(rstd::move(*item));
            if (! sorted) return Ok(Some(Child(entry.file_name(), entry.file_type())));
            buffered.push(WalkChild { entry.file_name().to_os_string(), entry.file_type() });
        }
        if (sorted) {
            slice_::sort_unstable_by(buffered.deref_mut(),
                                     [](const WalkChild& a, const WalkChild& b) {
                                         return a.name.as_os_str() < b.name.as_os_str();
                                     });
        }
        collected = true;
    }
    if (index == buffered.len()) return Ok(None());
    auto& child = buffered[index++];
    return Ok(Some(Child(child.name.as_os_str(), child.type)));
}

auto WalkState::parent() const -> Option<ref<Dir>> {
    if (! m_stack.is_empty())
        return Some(ref<Dir>::from_ref(m_stack[m_stack.len() - usize(1)].dir));
    if (m_current.m_anchor.is_some()) return Some(m_current.m_anchor->deref());
    return None();
}

auto WalkState::io_failure(io::Error error) const -> WalkError {
    return WalkError::from_io(m_current.path(), m_current.depth(), rstd::move(error));
}

auto WalkState::prepare_root() -> Result<bool, WalkError> {
    auto root = m_current.path();
    auto base = parent();
    if (base.is_some() && ! root.is_file_name()) {
        return Err(io_failure(io::Error::from_kind(io::ErrorKind { io::ErrorKind::InvalidInput })));
    }
    auto& info = m_current.m_info;
    auto  meta = rstd_try(walk_metadata(base, root, false), io_failure(rstd::move(_e)));
    info.type  = meta.file_type();
    if (! info.type.is_symlink() || ! m_options.follow_root_links) return Ok(info.type.is_dir());
    auto target = rstd_try(walk_metadata(base, root, true), io_failure(rstd::move(_e)));
    if (m_options.follow_links) {
        info.type     = target.file_type();
        info.followed = true;
    }
    return Ok(target.is_dir());
}

auto WalkState::prepare_child(ref<OsStr> name, FileType type) -> Result<bool, WalkError> {
    m_current.m_path.push(name);
    auto  start    = m_current.m_path.len() - name.len();
    auto  depth    = m_stack.len();
    auto  relative = depth == usize(1) ? start : m_current.m_info.relative_start;
    auto& info     = m_current.m_info;
    info           = WalkInfo { type, false, depth, start, relative };
    if (type.is_symlink() && m_options.follow_links) {
        auto target   = rstd_try(walk_metadata(parent(), name, true), io_failure(rstd::move(_e)));
        info.type     = target.file_type();
        info.followed = true;
    }
    return Ok(info.type.is_dir());
}

void WalkState::remember_ancestors() {
    auto root = fs::canonicalize(m_current.path());
    if (root.is_err()) return;
    auto path = root->as_path().parent();
    while (path.is_some()) {
        auto dir = Dir::open_for_traversal(*path);
        if (dir.is_ok()) {
            auto meta = dir->self_metadata();
            if (meta.is_ok()) {
                m_ancestors.push(WalkAncestor {
                    PathBuf::from(*path), dir.unwrap(), { meta->dev(), meta->ino() } });
            }
        }
        path = path->parent();
    }
}

auto WalkState::check_loop(WalkIdentity identity) const -> Result<empty, WalkError> {
    auto path  = m_current.path();
    auto depth = m_current.depth();
    for (auto i = m_stack.len(); i > usize {}; --i) {
        auto& frame = m_stack[i - usize(1)];
        if (frame.identity == identity)
            return Err(
                WalkError::from_loop(path, depth, walk_path_part(path, {}, frame.path_length)));
    }
    for (auto& ancestor : m_ancestors) {
        if (ancestor.identity == identity)
            return Err(WalkError::from_loop(path, depth, ancestor.path.as_path()));
    }
    if (m_current.m_anchor.is_some()) {
        auto meta =
            rstd_try(m_current.m_anchor->deref()->self_metadata(), io_failure(rstd::move(_e)));
        if (identity == WalkIdentity { meta.dev(), meta.ino() })
            return Err(WalkError::from_loop(path, depth, "."_str));
    }
    return Ok(empty {});
}

auto WalkState::descend() -> Result<bool, WalkError> {
    bool root = m_stack.is_empty();
    auto base = parent();
    auto name = root ? m_current.path() : ref<Path>(m_current.file_name());
    auto open = [&](bool follow) {
        if (base.is_some())
            return follow ? (*base)->open_dir(name) : (*base)->open_dir_nofollow(name);
        return follow ? Dir::open(name) : Dir::open_nofollow(name);
    };
    bool follow = root ? m_options.follow_root_links : m_current.m_info.followed;
    auto opened = open(follow);
    // An ordinary directory may have become a link since it was enumerated.
    if (! root && ! follow && opened.is_err() && m_options.follow_links) {
        follow = true;
        opened = open(true);
    }
    auto         dir = rstd_try(rstd::move(opened), io_failure(rstd::move(_e)));
    WalkIdentity identity;
    if (m_options.follow_links || m_options.same_file_system) {
        auto meta = rstd_try(dir.self_metadata(), io_failure(rstd::move(_e)));
        identity  = { meta.dev(), meta.ino() };
        if (root && m_options.follow_links && base.is_none()) remember_ancestors();
        if (! root && follow) rstd_try(check_loop(identity));
        if (! root && m_options.same_file_system &&
            identity.device != m_stack[usize {}].identity.device)
            return Ok(false);
    }
    if (m_current.depth() >= m_options.max_depth) return Ok(false);
    auto entries = rstd_try(dir.entries(), io_failure(rstd::move(_e)));
    m_stack.push(WalkFrame { rstd::move(dir),
                             rstd::move(entries),
                             m_current.m_info,
                             m_current.m_path.len(),
                             identity,
                             {} });
    return Ok(true);
}

auto WalkState::advance() -> Result<bool, WalkError> {
    for (;;) {
        bool directory;
        switch (m_stage) {
        case Stage::Start:
            m_stage   = Stage::Done;
            directory = rstd_try(prepare_root());
            break;
        case Stage::Read: {
            auto& frame = m_stack[m_stack.len() - usize(1)];
            auto  child =
                rstd_try(frame.next(m_options.sorted),
                         WalkError::from_io(m_current.path(), m_stack.len(), rstd::move(_e)));
            if (child.is_none()) {
                m_stage = Stage::FinishDir;
                continue;
            }
            m_stage           = Stage::AfterFile;
            auto [name, type] = *child;
            directory         = rstd_try(prepare_child(name, type));
            break;
        }
        case Stage::Descend:
            m_stage = Stage::AfterDir;
            if (rstd_try(descend())) m_stage = Stage::Read;
            continue;
        case Stage::AfterFile:
        case Stage::AfterDir: {
            if (m_stack.is_empty()) {
                m_stage = Stage::Done;
                continue;
            }
            auto& frame = m_stack[m_stack.len() - usize(1)];
            m_current.m_path.truncate(frame.path_length);
            m_current.m_info = frame.info;
            m_stage          = Stage::Read;
            continue;
        }
        case Stage::FinishDir: {
            auto frame = m_stack.pop().unwrap();
            m_current.m_path.truncate(frame.path_length);
            m_current.m_info = frame.info;
            m_stage          = Stage::AfterDir;
            if (m_options.contents_first && m_current.depth() >= m_options.min_depth)
                return Ok(true);
            continue;
        }
        case Stage::YieldDir: m_stage = Stage::AfterDir; return Ok(true);
        case Stage::Done: return Ok(false);
        }

        auto depth      = m_current.depth();
        bool emit       = depth >= m_options.min_depth;
        bool check_link = depth != usize {} && m_current.m_info.followed;
        if (directory && (depth < m_options.max_depth || check_link)) {
            if (emit && ! m_options.contents_first) {
                m_stage = Stage::Descend;
                return Ok(true);
            }
            m_stage = emit ? Stage::YieldDir : Stage::AfterDir;
            if (rstd_try(descend())) {
                m_stage = Stage::Read;
                continue;
            }
        }
        m_stage = directory ? Stage::AfterDir : Stage::AfterFile;
        if (emit) return Ok(true);
    }
}

auto WalkState::next() -> Option<Result<WalkCursorEntry, WalkError>> {
    using Item    = Result<WalkCursorEntry, WalkError>;
    auto advanced = advance();
    if (advanced.is_err()) return Some(Item(Err(advanced.unwrap_err())));
    if (! *advanced) return None();
    return Some(Item(Ok(WalkCursorEntry(ref<WalkEntry>::from_ref(m_current), parent()))));
}

void WalkState::prune() {
    if (m_stage == Stage::Descend) m_stage = Stage::AfterDir;
}

void WalkState::skip_current_dir() {
    if ((m_stage == Stage::AfterFile || m_stage == Stage::Read) && ! m_stack.is_empty())
        m_stage = Stage::FinishDir;
    else
        prune();
}

auto WalkCursor::operator=(WalkCursor&& other) noexcept -> WalkCursor& {
    if (this != rstd::addressof(other)) m_state = other.m_state.take();
    return *this;
}

auto WalkCursor::next() & -> Option<Result<WalkCursorEntry, WalkError>> {
    if (m_state.is_none()) return None();
    auto item = m_state->next();
    if (item.is_none()) m_state = None();
    return item;
}

void WalkCursor::skip_current_dir() {
    if (m_state.is_some()) m_state->skip_current_dir();
}

auto WalkIter::next() -> Option<Item> {
    return m_cursor.next().map([](auto item) {
        return item.map([](WalkCursorEntry entry) {
            return entry.into_owned();
        });
    });
}

} // namespace rstd::fs

namespace rstd
{

auto Impl<fmt::Display, fs::WalkError>::fmt(fmt::Formatter& f) const -> bool {
    auto& error = this->self();
    auto  cause = error.io_error();
    if (cause.is_some())
        return f.write_fmt(fmt::Arguments::make(
            "cannot walk '{}' at depth {} ({})", error.path(), error.depth(), **cause));
    return f.write_fmt(fmt::Arguments::make("directory '{}' at depth {} loops to '{}'",
                                            error.path(),
                                            error.depth(),
                                            error.loop_ancestor().unwrap()));
}

} // namespace rstd
