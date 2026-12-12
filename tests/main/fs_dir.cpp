#include <rstd/macro.hpp>
#if RSTD_OS_UNIX || RSTD_OS_WINDOWS
#include <rstd/test/gtest.hpp>
import rstd;
import rstd.test;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::fs::Dir;
using rstd::path::PathBuf;

namespace fs = rstd::fs;

TEST(FsDir, EmptyStream) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto dir       = Dir::open(temporary.path()).unwrap();
    auto opened    = dir.entries();
    ASSERT_TRUE(opened.is_ok())
        << opened.unwrap_err().raw_os_error().unwrap_or(i32 {}).to_primitive();
    auto entries = opened.unwrap();
    EXPECT_TRUE(entries.next().is_none());
    EXPECT_TRUE(entries.next().is_none());
}

TEST(FsDir, StreamsHaveIndependentPositions) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto dir       = Dir::open_for_traversal(temporary.path()).unwrap();
    dir.create_dir("a"_str).unwrap();
    dir.create_dir("b"_str).unwrap();

    auto first  = dir.entries().unwrap();
    auto name   = first.next().unwrap().unwrap().file_name().to_os_string();
    auto other  = dir.entries().unwrap();
    auto seen_a = false;
    auto seen_b = false;
    while (auto item = other.next()) {
        ASSERT_TRUE(item->is_ok());
        auto entry = item->unwrap();
        EXPECT_TRUE(entry.file_type().is_dir());
        if (entry.file_name() == "a"_str) {
            EXPECT_FALSE(seen_a);
            seen_a = true;
        } else {
            EXPECT_EQ(entry.file_name(), "b"_str);
            EXPECT_FALSE(seen_b);
            seen_b = true;
        }
    }
    EXPECT_TRUE(seen_a && seen_b);
    auto moved = rstd::move(first);
    EXPECT_TRUE(first.next().is_none());
    auto target = dir.entries().unwrap();
    target      = rstd::move(moved);
    EXPECT_TRUE(moved.next().is_none());
    EXPECT_NE(target.next().unwrap().unwrap().file_name(), name.as_os_str());
    EXPECT_TRUE(target.next().is_none());
    EXPECT_TRUE(dir.open_dir(name.as_os_str()).is_ok());
}

TEST(FsDir, StreamsAndRelativeOpensSurviveRename) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto root      = PathBuf::from(temporary.path());
    auto original  = root.join("original"_str);
    auto renamed   = root.join("renamed"_str);
    fs::create_dir(original.as_path()).unwrap();
    auto dir = Dir::open_nofollow(original.as_path()).unwrap();
    dir.create_dir("child"_str).unwrap();
    auto before = dir.entries().unwrap();
    fs::rename(original.as_path(), renamed.as_path()).unwrap();
    fs::create_dir(original.as_path()).unwrap();
    Dir::open(original.as_path()).unwrap().create_dir("different"_str).unwrap();

    auto after = dir.entries().unwrap();
    EXPECT_EQ(before.next().unwrap().unwrap().file_name(), "child"_str);
    EXPECT_TRUE(before.next().is_none());
    auto entry = after.next().unwrap().unwrap();
    ASSERT_EQ(entry.file_name(), "child"_str);
    EXPECT_TRUE(entry.file_type().is_dir());
    auto child = dir.open_dir_nofollow(entry.file_name()).unwrap();
    EXPECT_TRUE(after.next().is_none());
    child.create_dir("nested"_str).unwrap();
    auto children = child.entries().unwrap();
    EXPECT_EQ(children.next().unwrap().unwrap().file_name(), "nested"_str);
    EXPECT_TRUE(children.next().is_none());
    EXPECT_TRUE(dir.open_dir_nofollow("different"_str).is_err());
}

TEST(FsDir, StreamOutlivesDirAndReadDirEntriesOwnNames) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto root      = PathBuf::from(temporary.path());
    auto path      = root.join("file"_str);
    fs::write(path.as_path(), "data"_bytes).unwrap();

    auto entries = Dir::open(root.as_path()).unwrap().entries().unwrap();
    auto entry   = entries.next().unwrap().unwrap();
    EXPECT_EQ(entry.file_name(), "file"_str);
    EXPECT_TRUE(entry.file_type().is_file());
    EXPECT_TRUE(entries.next().is_none());
    EXPECT_TRUE(Dir::open_nofollow(path.as_path()).is_err());
    EXPECT_TRUE(Dir::open(root.as_path()).unwrap().open_dir_nofollow("file"_str).is_err());

    auto source = fs::read_dir(root.as_path()).unwrap();
    auto owned  = source.next().unwrap().unwrap();
    EXPECT_TRUE(source.next().is_none());
    EXPECT_EQ(owned.path().as_path(), path.as_path());
    EXPECT_TRUE(owned.metadata().unwrap().is_file());
}

TEST(FsDir, RejectsReplacementSymlinkWhenOpening) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto root      = PathBuf::from(temporary.path());
    auto child     = root.join("child"_str);
    auto target    = root.join("target"_str);
    auto dir       = Dir::open(root.as_path()).unwrap();
    dir.create_dir("child"_str).unwrap();
    auto entries = dir.entries().unwrap();
    auto entry   = entries.next().unwrap().unwrap();
    ASSERT_TRUE(entry.file_type().is_dir());
    auto name = entry.file_name().to_os_string();
    dir.rename(name.as_os_str(), dir, "target"_str).unwrap();
    auto linked = fs::soft_link(target.as_path(), child.as_path());
#if RSTD_OS_WINDOWS
    if (linked.is_err() && linked.unwrap_err().raw_os_error() == Some(i32(1314)))
        GTEST_SKIP() << "Creating symbolic links needs developer mode or a privilege";
#endif
    ASSERT_TRUE(linked.is_ok());
    EXPECT_TRUE(Dir::open(child.as_path()).is_ok());
    EXPECT_TRUE(dir.open_dir(name.as_os_str()).is_ok());
    EXPECT_TRUE(Dir::open_nofollow(child.as_path()).is_err());
    EXPECT_TRUE(dir.open_dir_nofollow(name.as_os_str()).is_err());
#if RSTD_OS_WINDOWS
    EXPECT_TRUE(dir.open_dir_nofollow("child\\"_str).is_err());
#else
    EXPECT_TRUE(dir.open_dir_nofollow("child/"_str).is_err());
#endif
    auto updated = dir.entries().unwrap();
    auto found   = false;
    while (auto item = updated.next()) {
        auto current = item->unwrap();
        if (current.file_name() == name.as_os_str()) {
            EXPECT_TRUE(current.file_type().is_symlink());
            found = true;
        }
    }
    EXPECT_TRUE(found);
#if RSTD_OS_WINDOWS
    fs::remove_dir(child.as_path()).unwrap();
#endif
}

TEST(FsDir, PreservesNativeName) {
    auto temporary = rstd::test::TempDir::make().unwrap();
    auto dir       = Dir::open(temporary.path()).unwrap();
#if RSTD_OS_UNIX && ! RSTD_VENDOR_APPLE
    auto name = rstd::os::unix::ffi::OsStrExt::from_bytes("name-\xff"_bytes);
#else
    auto name = ref<rstd::ffi::OsStr>("目录-🌱"_str);
#endif
    dir.create_dir(name).unwrap();
    auto entries = dir.entries().unwrap();
    auto entry   = entries.next().unwrap().unwrap();
    EXPECT_EQ(entry.file_name(), name);
    EXPECT_TRUE(dir.open_dir_nofollow(entry.file_name()).is_ok());
    auto owned = fs::read_dir(temporary.path()).unwrap().next().unwrap().unwrap();
    EXPECT_EQ(owned.file_name().as_os_str(), name);
}

#if RSTD_OS_WINDOWS
TEST(FsDir, ReadsMultipleWindowsBatches) {
    auto           temporary = rstd::test::TempDir::make().unwrap();
    auto           dir       = Dir::open(temporary.path()).unwrap();
    constexpr auto count     = usize(192);
    for (auto index = usize(); index < count; ++index) {
        auto name = rstd::format(
            "directory-012345678901234567890123456789012345678901234567890123456789-{}", index);
        dir.create_dir(name.as_str()).unwrap();
    }
    auto entries = dir.entries().unwrap();
    auto seen    = usize();
    while (auto item = entries.next()) {
        ASSERT_TRUE(item->is_ok());
        auto child = item->unwrap();
        EXPECT_TRUE(child.file_type().is_dir());
        ASSERT_TRUE(dir.open_dir_nofollow(child.file_name()).is_ok());
        ASSERT_TRUE(++seen <= count);
    }
    EXPECT_EQ(seen, count);
}
#endif
#endif
