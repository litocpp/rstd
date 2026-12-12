#include <rstd/macro.hpp>
#if RSTD_OS_UNIX || RSTD_OS_WINDOWS
#include <rstd/test/gtest.hpp>
import rstd;
import rstd.test;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::fs::WalkDir;
using rstd::fs::WalkEntry;
using rstd::fs::WalkError;
using rstd::io::ErrorKind;
using rstd::path::Path;
using rstd::path::PathBuf;
namespace fs = rstd::fs;

namespace
{

auto walk_tree() -> rstd::test::TempDir {
    auto tree = rstd::test::TempDir::make().unwrap();
    auto root = PathBuf::from(tree.path());
    auto dir  = root.join("dir"_str);
    fs::write(root.join("tail"_str).as_path(), "end"_bytes).unwrap();
    fs::create_dir(dir.as_path()).unwrap();
    fs::write(dir.join("b"_str).as_path(), "b"_bytes).unwrap();
    fs::write(dir.join("a"_str).as_path(), "a"_bytes).unwrap();
    return tree;
}

template<typename Stream, typename... Names>
void expect_paths(Stream&& stream, Names... names) {
    for (auto name : array<ref<str>, sizeof...(Names)> { names... }) {
        auto item = stream.next();
        ASSERT_TRUE(item.is_some());
        ASSERT_TRUE(item->is_ok());
        EXPECT_EQ(item->unwrap().relative_path(), ref<Path>(name));
    }
    EXPECT_TRUE(stream.next().is_none());
    EXPECT_TRUE(stream.next().is_none());
}

} // namespace

TEST(FsWalk, CursorAndIteratorAgree) {
    auto tree   = walk_tree();
    auto root   = PathBuf::from(tree.path());
    auto cursor = WalkDir::make(tree.path()).sort_by_file_name().into_cursor();
    auto iter   = WalkDir::make(tree.path()).sort_by_file_name().into_iter();
    auto saved  = Vec<WalkEntry>::make();
    for (auto item : iter) {
        ASSERT_TRUE(item.is_ok());
        auto owned = item.unwrap();
        auto view  = cursor.next().unwrap().unwrap();
        EXPECT_EQ(view.path(), owned.path());
        EXPECT_EQ(view.relative_path(), owned.relative_path());
        EXPECT_EQ(view.file_name(), owned.file_name());
        EXPECT_EQ(view.depth(), owned.depth());
        EXPECT_EQ(view.file_type(), owned.file_type());
        EXPECT_EQ(view.parent().is_some(), view.depth() != usize());
        EXPECT_FALSE(view.path_is_symlink());
        EXPECT_EQ(view.metadata().unwrap().file_type(), owned.file_type());
        saved.push(view.into_owned());
    }
    EXPECT_TRUE(cursor.next().is_none());
    ASSERT_EQ(saved.len(), usize(5));
    EXPECT_EQ(saved[usize()].path(), root.as_path());
    EXPECT_TRUE(saved[usize()].relative_path().is_empty());
    EXPECT_EQ(saved[usize()].depth(), usize());
    EXPECT_EQ(saved[usize(1)].relative_path(), ref<Path>("dir"_str));
    EXPECT_TRUE(saved[usize(1)].file_type().is_dir());
    EXPECT_EQ(saved[usize(2)].relative_path(), ref<Path>("dir/a"_str));
    EXPECT_EQ(saved[usize(2)].depth(), usize(2));
    EXPECT_EQ(saved[usize(3)].file_name(), "b"_str);
    EXPECT_EQ(saved[usize(4)].metadata().unwrap().len(), u64(3));
    EXPECT_EQ(rstd::move(saved[usize(4)]).into_path().as_path(), root.join("tail"_str).as_path());
}

TEST(FsWalk, DepthBoundsAndContentsFirst) {
    auto tree = walk_tree();
    auto post = WalkDir::make(tree.path()).contents_first(true).sort_by_file_name().into_cursor();
    expect_paths(post, "dir/a"_str, "dir/b"_str, "dir"_str, "tail"_str, ""_str);

    auto limited = WalkDir::make(tree.path())
                       .sort_by_file_name()
                       .min_depth(usize(1))
                       .max_depth(usize(1))
                       .into_iter();
    ASSERT_EQ(limited.next().unwrap().unwrap().file_name(), "dir"_str);
    limited.skip_current_dir();
    expect_paths(limited, "tail"_str);
    expect_paths(WalkDir::make(tree.path()).max_depth(usize()).into_iter(), ""_str);
    expect_paths(WalkDir::make(tree.path()).min_depth(usize(2)).sort_by_file_name().into_cursor(),
                 "dir/a"_str,
                 "dir/b"_str);
    auto empty = WalkDir::make(tree.path()).min_depth(usize(2)).max_depth(usize(1)).into_iter();
    EXPECT_TRUE(empty.next().is_none());
}

TEST(FsWalk, FileRootAndInvalidNames) {
    auto tree = walk_tree();
    auto file = PathBuf::from(tree.path()).join("tail"_str);
    auto walk = WalkDir::make(file.as_path()).into_iter();
    auto leaf = walk.next().unwrap().unwrap();
    EXPECT_TRUE(leaf.file_type().is_file());
    EXPECT_TRUE(leaf.relative_path().is_empty());
    EXPECT_EQ(leaf.depth(), usize());
    EXPECT_TRUE(walk.next().is_none());

    auto parent = fs::Dir::open(tree.path()).unwrap();
    for (auto name : array<ref<str>, 8> { ""_str,
                                          "."_str,
                                          ".."_str,
                                          "./tail"_str,
                                          "dir/"_str,
                                          "dir/a"_str,
                                          "x\0y"_str,
                                          file.as_path().to_str().unwrap() }) {
        auto cursor = WalkDir::make_at(parent.try_clone().unwrap(), name).into_cursor();
        auto error  = cursor.next().unwrap().unwrap_err();
        EXPECT_EQ(error.path().as_os_str(), name);
        EXPECT_EQ(error.depth(), usize());
        EXPECT_EQ(error.io_error().unwrap()->kind(), ErrorKind { ErrorKind::InvalidInput });
        EXPECT_TRUE(cursor.next().is_none());
    }
}

TEST(FsWalk, MissingRootReportsErrorBelowMinimumDepth) {
    auto tree    = rstd::test::TempDir::make().unwrap();
    auto missing = PathBuf::from(tree.path()).join("missing"_str);
    auto iter    = WalkDir::make(missing.as_path()).min_depth(usize(1)).into_iter();
    auto error   = iter.next().unwrap().unwrap_err();
    EXPECT_EQ(error.path(), missing.as_path());
    EXPECT_EQ(error.depth(), usize());
    EXPECT_TRUE(error.loop_ancestor().is_none());
    EXPECT_EQ(error.io_error().unwrap()->kind(), ErrorKind { ErrorKind::NotFound });
    EXPECT_TRUE(rstd::as<rstd::error::Error>(error).source().is_some());
    EXPECT_TRUE(rstd::format("{}", error).as_str().contains("missing"_str));
    EXPECT_EQ(rstd::move(error).into_io_error().unwrap().kind(), ErrorKind { ErrorKind::NotFound });
    EXPECT_TRUE(iter.next().is_none());
}

TEST(FsWalk, SkipBeforeDescentAndAfterFile) {
    auto tree   = walk_tree();
    auto cursor = WalkDir::make(tree.path()).sort_by_file_name().min_depth(usize(1)).into_cursor();
    ASSERT_EQ(cursor.next().unwrap().unwrap().file_name(), "dir"_str);
    auto moved = rstd::move(cursor);
    EXPECT_TRUE(cursor.next().is_none());
    moved.skip_current_dir();
    moved.skip_current_dir();
    expect_paths(moved, "tail"_str);

    auto iter = WalkDir::make(tree.path()).sort_by_file_name().contents_first(true).into_iter();
    ASSERT_EQ(iter.next().unwrap().unwrap().file_name(), "a"_str);
    iter.skip_current_dir();
    ASSERT_EQ(iter.next().unwrap().unwrap().file_name(), "dir"_str);
    iter.skip_current_dir();
    expect_paths(iter, "tail"_str, ""_str);
}

TEST(FsWalk, FiltersPruneOnlyPendingDirectories) {
    auto tree   = walk_tree();
    auto accept = [](const WalkEntry& entry) {
        return entry.file_name() != "dir"_str && entry.file_name() != "a"_str;
    };
    auto walk = [&](bool post) {
        return WalkDir::make(tree.path())
            .min_depth(usize(1))
            .sort_by_file_name()
            .contents_first(post)
            .into_iter()
            .filter_entry(accept);
    };
    expect_paths(walk(false), "tail"_str);
    expect_paths(walk(true), "dir/b"_str, "tail"_str);
}

TEST(FsWalk, PredicateErrorPrunesAndContinues) {
    auto tree = walk_tree();
    auto iter =
        WalkDir::make(tree.path())
            .min_depth(usize(1))
            .sort_by_file_name()
            .into_iter()
            .try_filter_entry([](const WalkEntry& entry) -> Result<bool, WalkError> {
                if (! entry.file_type().is_dir()) return Ok(true);
                auto cause = rstd::io::Error::from_kind(ErrorKind { ErrorKind::PermissionDenied });
                return Err(WalkError::from_io(entry.path(), entry.depth(), rstd::move(cause)));
            });
    auto error = iter.next().unwrap().unwrap_err();
    EXPECT_EQ(error.path().file_name().unwrap(), "dir"_str);
    EXPECT_EQ(error.depth(), usize(1));
    EXPECT_EQ(error.io_error().unwrap()->kind(), ErrorKind { ErrorKind::PermissionDenied });
    expect_paths(iter, "tail"_str);
}

TEST(FsWalk, ChainedFiltersPruneBeforeOpening) {
    auto tree = walk_tree();
    auto iter = WalkDir::make(tree.path())
                    .min_depth(usize(1))
                    .sort_by_file_name()
                    .into_iter()
                    .filter_entry([](const WalkEntry&) {
                        return true;
                    })
                    .filter_entry([](const WalkEntry& entry) {
                        if (! entry.file_type().is_dir()) return true;
                        fs::remove_dir_all(entry.path()).unwrap();
                        return false;
                    });
    expect_paths(iter, "tail"_str);
}

TEST(FsWalk, DescentFailureKeepsSiblingsInBothOrders) {
    for (bool post : array<bool, 2> { false, true }) {
        auto tree = rstd::test::TempDir::make().unwrap();
        auto root = PathBuf::from(tree.path());
        auto gone = root.join("gone"_str);
        fs::write(root.join("first"_str).as_path(), "a"_bytes).unwrap();
        fs::create_dir(gone.as_path()).unwrap();
        fs::write(root.join("last"_str).as_path(), "z"_bytes).unwrap();
        auto cursor = WalkDir::make(tree.path())
                          .sort_by_file_name()
                          .min_depth(usize(1))
                          .contents_first(post)
                          .into_cursor();
        ASSERT_EQ(cursor.next().unwrap().unwrap().file_name(), "first"_str);
        if (! post) {
            ASSERT_EQ(cursor.next().unwrap().unwrap().path(), gone.as_path());
        }
        fs::remove_dir(gone.as_path()).unwrap();
        auto error = cursor.next().unwrap().unwrap_err();
        EXPECT_EQ(error.depth(), usize(1));
        EXPECT_EQ(error.path(), gone.as_path());
        EXPECT_EQ(error.io_error().unwrap()->kind(), ErrorKind { ErrorKind::NotFound });
        if (post) {
            cursor.skip_current_dir();
            ASSERT_EQ(cursor.next().unwrap().unwrap().path(), gone.as_path());
        }
        expect_paths(cursor, "last"_str);
    }
}
#endif
