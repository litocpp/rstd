#include <rstd/macro.hpp>
#if RSTD_OS_UNIX || RSTD_OS_WINDOWS
#include <rstd/test/gtest.hpp>
import rstd;
import rstd.test;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::fs::Dir;
using rstd::fs::WalkDir;
using rstd::path::Path;
using rstd::path::PathBuf;
namespace fs = rstd::fs;

namespace
{
class DirectoryLinks {
    Vec<PathBuf> paths;

public:
    auto add(ref<Path> target, ref<Path> link) -> bool {
        auto result = fs::soft_link(target, link);
#if RSTD_OS_WINDOWS
        if (result.is_err() && result.unwrap_err().raw_os_error() == Some(i32(1314))) return false;
#endif
        result.unwrap();
        paths.push(PathBuf::from(link));
        return true;
    }

    ~DirectoryLinks() {
        for (const auto& link : paths) {
#if RSTD_OS_WINDOWS
            EXPECT_TRUE(fs::remove_dir(link.as_path()).is_ok());
#else
            EXPECT_TRUE(fs::remove_file(link.as_path()).is_ok());
#endif
        }
    }
};
} // namespace

TEST(FsWalkLinks, RootPolicyAndSiblingAliases) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto base      = PathBuf::from(temporary.path());
    auto target    = base.join("target"_str);
    auto root      = base.join("root"_str);
    auto link      = root.join("a"_str);
    fs::create_dir(root.as_path()).unwrap();
    fs::create_dir(target.as_path()).unwrap();
    fs::write(target.join("leaf"_str).as_path(), "data"_bytes).unwrap();
    DirectoryLinks links;
    if (! links.add(target.as_path(), link.as_path())) GTEST_SKIP();
    links.add(target.as_path(), root.join("b"_str).as_path());

    auto defaults = WalkDir::make(link.as_path()).into_iter();
    auto first    = defaults.next().unwrap().unwrap();
    EXPECT_TRUE(first.file_type().is_symlink());
    EXPECT_TRUE(first.metadata().unwrap().is_symlink());
    EXPECT_EQ(defaults.next().unwrap().unwrap().relative_path(), ref<Path>("leaf"_str));
    EXPECT_TRUE(defaults.next().is_none());

    auto disabled =
        WalkDir::make(link.as_path()).follow_links(true).follow_root_links(false).into_iter();
    EXPECT_TRUE(disabled.next().unwrap().unwrap().file_type().is_symlink());
    EXPECT_TRUE(disabled.next().is_none());
    auto shallow = WalkDir::make(root.as_path()).min_depth(usize(1)).into_iter();
    EXPECT_TRUE(shallow.next().unwrap().unwrap().file_type().is_symlink());
    EXPECT_TRUE(shallow.next().unwrap().unwrap().file_type().is_symlink());
    EXPECT_TRUE(shallow.next().is_none());

    auto aliases = WalkDir::make(root.as_path())
                       .min_depth(usize(1))
                       .follow_links(true)
                       .same_file_system(true)
                       .sort_by_file_name()
                       .into_iter();
    for (auto name : array<ref<str>, 2> { "a"_str, "b"_str }) {
        auto alias = aliases.next().unwrap().unwrap();
        EXPECT_TRUE(alias.path_is_symlink());
        EXPECT_TRUE(alias.file_type().is_dir());
        EXPECT_TRUE(alias.metadata().unwrap().is_dir());
        auto leaf = aliases.next().unwrap().unwrap();
        EXPECT_EQ(leaf.relative_path(), PathBuf::from(name).join("leaf"_str).as_path());
        EXPECT_EQ(leaf.metadata().unwrap().len(), u64(4));
    }
    EXPECT_TRUE(aliases.next().is_none());
}

TEST(FsWalkLinks, DanglingLinkOnlyFailsWhenFollowed) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto root      = PathBuf::from(temporary.path());
    auto target    = root.join("target"_str);
    auto link      = root.join("link"_str);
    fs::create_dir(target.as_path()).unwrap();
    DirectoryLinks links;
    if (! links.add(target.as_path(), link.as_path())) GTEST_SKIP();
    fs::remove_dir(target.as_path()).unwrap();
    fs::write(root.join("z"_str).as_path(), "z"_bytes).unwrap();

    auto leaf = WalkDir::make(link.as_path()).follow_root_links(false).into_iter();
    EXPECT_TRUE(leaf.next().unwrap().unwrap().file_type().is_symlink());
    EXPECT_TRUE(leaf.next().is_none());
    auto failed = WalkDir::make(link.as_path()).into_cursor();
    EXPECT_EQ(failed.next().unwrap().unwrap_err().depth(), usize {});
    EXPECT_TRUE(failed.next().is_none());
    auto children = WalkDir::make(root.as_path())
                        .follow_links(true)
                        .min_depth(usize(1))
                        .sort_by_file_name()
                        .into_iter();
    auto error    = children.next().unwrap().unwrap_err();
    EXPECT_EQ(error.path(), link.as_path());
    EXPECT_EQ(error.depth(), usize(1));
    EXPECT_TRUE(error.io_error().is_some());
    EXPECT_EQ(children.next().unwrap().unwrap().file_name(), "z"_str);
    EXPECT_TRUE(children.next().is_none());
}

TEST(FsWalkLinks, LoopsAtDepthLimitRetainAncestorAndResumeSiblings) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto root      = PathBuf::from(temporary.path()).join("root"_str);
    auto back      = root.join("back"_str);
    auto up        = root.join("up"_str);
    fs::create_dir(root.as_path()).unwrap();
    fs::write(root.join("z"_str).as_path(), "z"_bytes).unwrap();
    DirectoryLinks links;
    if (! links.add(root.as_path(), back.as_path())) GTEST_SKIP();
    links.add(temporary.path(), up.as_path());

    auto walk  = WalkDir::make(root.as_path())
                     .follow_links(true)
                     .min_depth(usize(1))
                     .max_depth(usize(1))
                     .sort_by_file_name()
                     .into_iter();
    auto check = [&](ref<Path> link, ref<Path> ancestor) {
        auto entry = walk.next().unwrap().unwrap();
        EXPECT_EQ(entry.path(), link);
        EXPECT_TRUE(entry.path_is_symlink());
        auto error = walk.next().unwrap().unwrap_err();
        EXPECT_EQ(error.depth(), usize(1));
        EXPECT_EQ(error.path(), link);
        EXPECT_EQ(error.loop_ancestor().unwrap(), ancestor);
        EXPECT_TRUE(error.io_error().is_none());
    };
    check(back.as_path(), root.as_path());
    check(up.as_path(), fs::canonicalize(temporary.path()).unwrap().as_path());
    EXPECT_EQ(walk.next().unwrap().unwrap().file_name(), "z"_str);
    EXPECT_TRUE(walk.next().is_none());

    auto at = WalkDir::make_at(Dir::open(temporary.path()).unwrap(), "root"_str)
                  .follow_links(true)
                  .contents_first(true)
                  .max_depth(usize(1))
                  .sort_by_file_name()
                  .into_iter();
    EXPECT_EQ(at.next().unwrap().unwrap_err().loop_ancestor().unwrap(), ref<Path>("root"_str));
    EXPECT_EQ(at.next().unwrap().unwrap().file_name(), "back"_str);
    EXPECT_EQ(at.next().unwrap().unwrap_err().loop_ancestor().unwrap(), ref<Path>("."_str));
    EXPECT_EQ(at.next().unwrap().unwrap().file_name(), "up"_str);
    EXPECT_EQ(at.next().unwrap().unwrap().file_name(), "z"_str);
}

TEST(FsWalkLinks, ReplacementBetweenYieldAndDescent) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto root      = PathBuf::from(temporary.path());
    auto child     = root.join("child"_str);
    fs::write(root.join("z"_str).as_path(), "z"_bytes).unwrap();
    for (auto follow : array<bool, 2> { false, true }) {
        fs::create_dir(child.as_path()).unwrap();
        DirectoryLinks links;
        auto           walk = WalkDir::make(root.as_path())
                                  .min_depth(usize(1))
                                  .follow_links(follow)
                                  .sort_by_file_name()
                                  .into_cursor();
        EXPECT_EQ(walk.next().unwrap().unwrap().path(), child.as_path());
        fs::remove_dir(child.as_path()).unwrap();
        if (! links.add(root.as_path(), child.as_path())) GTEST_SKIP();
        auto error = walk.next().unwrap().unwrap_err();
        EXPECT_EQ(error.path(), child.as_path());
        if (follow)
            EXPECT_EQ(error.loop_ancestor().unwrap(), root.as_path());
        else
            EXPECT_TRUE(error.io_error().is_some());
        EXPECT_EQ(walk.next().unwrap().unwrap().file_name(), "z"_str);
        EXPECT_TRUE(walk.next().is_none());
    }
}

TEST(FsWalkLinks, ParentRenameKeepsCursorAndOwnedEntriesAnchored) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto base      = PathBuf::from(temporary.path());
    auto root      = base.join("root"_str);
    auto child     = root.join("child"_str);
    fs::create_dir_all(child.as_path()).unwrap();
    fs::write(child.join("leaf"_str).as_path(), "data"_bytes).unwrap();

    auto by_path = WalkDir::make(root.as_path()).min_depth(usize(1)).into_cursor();
    EXPECT_EQ(by_path.next().unwrap().unwrap().path(), child.as_path());
    auto at = WalkDir::make_at(Dir::open(root.as_path()).unwrap(), "child"_str).into_cursor();
    fs::rename(root.as_path(), base.join("moved"_str).as_path()).unwrap();
    fs::create_dir_all(child.as_path()).unwrap();
    fs::write(child.join("wrong"_str).as_path(), "replacement"_bytes).unwrap();

    auto leaf = by_path.next().unwrap().unwrap();
    EXPECT_EQ(leaf.path(), child.join("leaf"_str).as_path());
    EXPECT_EQ(leaf.metadata().unwrap().len(), u64(4));
    EXPECT_TRUE(leaf.parent().unwrap()->open_file(leaf.file_name()).is_ok());
    EXPECT_TRUE(by_path.next().is_none());

    auto first = at.next().unwrap().unwrap();
    EXPECT_TRUE(first.parent().unwrap()->metadata(first.file_name()).unwrap().is_dir());
    auto owned = at.next().unwrap().unwrap().into_owned();
    EXPECT_TRUE(at.next().is_none());
    EXPECT_EQ(owned.path(), ref<Path>("child/leaf"_str));
    EXPECT_EQ(owned.relative_path(), ref<Path>("leaf"_str));
    EXPECT_EQ(owned.metadata().unwrap().len(), u64(4));
}

TEST(FsWalkLinks, DescendsBeyondFullPathLimit) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto current   = Dir::open(temporary.path()).unwrap();
    auto parents   = Vec<Dir>::make();
    auto component = String::make();
    for (usize n {}; n < usize(20); ++n) component.push_str("abcdefghij"_str);
    constexpr auto levels = usize(21);
    for (usize i {}; i < levels; ++i) {
        current.create_dir(component.as_str()).unwrap();
        auto next = current.open_dir(component.as_str()).unwrap();
        parents.push(rstd::move(current));
        current = rstd::move(next);
    }
    {
        auto walk = WalkDir::make(temporary.path()).min_depth(levels).into_cursor();
        auto last = walk.next().unwrap().unwrap();
        EXPECT_EQ(last.depth(), levels);
        EXPECT_TRUE(last.relative_path().len() > usize(4096));
        EXPECT_TRUE(last.metadata().unwrap().is_dir());
        EXPECT_TRUE(walk.next().is_none());
    }
    while (auto parent = parents.pop()) {
        current = parent.unwrap();
        current.remove_dir(component.as_str()).unwrap();
    }
}

#if RSTD_OS_LINUX
TEST(FsWalkLinks, SameFileSystemYieldsMountWithoutDescending) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto target    = fs::metadata("/dev/pts"_str);
    if (target.is_err() || target->dev() == fs::metadata(temporary.path()).unwrap().dev() ||
        fs::metadata("/dev/pts/ptmx"_str).is_err())
        GTEST_SKIP();
    auto           link = PathBuf::from(temporary.path()).join("mount"_str);
    DirectoryLinks links;
    links.add("/dev/pts"_str, link.as_path());
    auto walk = WalkDir::make(temporary.path())
                    .min_depth(usize(1))
                    .max_depth(usize(2))
                    .follow_links(true)
                    .same_file_system(true)
                    .into_cursor();
    EXPECT_TRUE(walk.next().unwrap().unwrap().file_type().is_dir());
    EXPECT_TRUE(walk.next().is_none());
}

TEST(FsWalkLinks, EarlyDropReleasesOpenDirectories) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto nested    = PathBuf::from(temporary.path()).join("a/b/c"_str);
    fs::create_dir_all(nested.as_path()).unwrap();
    auto descriptors = [] {
        return fs::read_dir("/proc/self/fd"_str).unwrap().count();
    };
    auto before = descriptors();
    {
        auto walk =
            WalkDir::make(temporary.path()).follow_links(true).min_depth(usize(3)).into_iter();
        EXPECT_EQ(walk.next().unwrap().unwrap().path(), nested.as_path());
        EXPECT_TRUE(descriptors() > before);
    }
    EXPECT_EQ(descriptors(), before);
}
#endif
#endif
