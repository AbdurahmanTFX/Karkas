#include <doctest/doctest.h>

#include <filesystem>
#include <thread>

#include "kk/core/cancel.hpp"
#include "kk/core/config.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/project_files.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"

using namespace kk::core;

TEST_CASE("paths: is_within rejects escapes") {
  kk::test::TempDir d{"paths"};
  kk::test::write(d / "blk/impl/a.cpp", "x");
  CHECK(is_within(d / "blk", d / "blk/impl/a.cpp"));
  CHECK(is_within(d / "blk", d / "blk/impl/../impl/new.cpp"));
  CHECK_FALSE(is_within(d / "blk", d / "blk/../other.cpp"));
  CHECK_FALSE(is_within(d / "blk", "/etc/passwd"));
#ifndef _WIN32  // a symlink needs a privilege on Windows (docs/adr/0046)
  std::filesystem::create_directory_symlink("/tmp", d / "blk/link");
  CHECK_FALSE(is_within(d / "blk", d / "blk/link/x"));
#endif
}

TEST_CASE("paths: atomic write and target names") {
  kk::test::TempDir d{"write"};
  REQUIRE(write_file(d / "a/b/c.txt", "hello"));
  CHECK(read_file(d / "a/b/c.txt").value() == "hello");
  CHECK(target_name("stream.ring") == "stream_ring");
  CHECK(is_code_file("x/impl/a.cpp"));
  CHECK_FALSE(is_code_file("x/block.ksl"));
}

#ifndef _WIN32  // POSIX modes
TEST_CASE("paths: write_file keeps the mode of the file it replaces, so a script stays executable (bugs.txt 23)") {
  namespace fs = std::filesystem;
  kk::test::TempDir d{"mode"};
  const auto script = d / "run.sh";
  REQUIRE(write_file(script, "#!/bin/sh\n"));
  fs::permissions(script, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read |
                              fs::perms::others_exec,
                  fs::perm_options::replace);
  REQUIRE(write_file(script, "#!/bin/sh\necho hi\n"));
  CHECK(read_file(script).value() == "#!/bin/sh\necho hi\n");
  const auto mode = fs::status(script).permissions();
  CHECK((mode & fs::perms::owner_exec) != fs::perms::none);
  CHECK((mode & fs::perms::others_exec) != fs::perms::none);
  // A new file gets the default mode: nothing to keep.
  REQUIRE(write_file(d / "new.txt", "x"));
  CHECK((fs::status(d / "new.txt").permissions() & fs::perms::owner_exec) == fs::perms::none);
}
#endif

TEST_CASE("cancel: process flag and per-thread scopes (ADR 0019)") {
  reset_cancel();
  CHECK_FALSE(cancelled());
  bool stop = false;
  {
    CancelScope outer([&] { return stop; });
    CHECK_FALSE(cancelled());
    {
      CancelScope inner([] { return false; });
      stop = true;
      CHECK(cancelled());  // an outer scope counts inside an inner one
    }
    stop = false;
    CHECK_FALSE(cancelled());
    bool other_thread = true;
    std::thread([&] {
      stop = true;
      other_thread = cancelled();  // scopes belong to their thread
    }).join();
    CHECK_FALSE(other_thread);
    CHECK(cancelled());
  }
  CHECK_FALSE(cancelled());
  request_cancel();
  CHECK(cancel_requested());
  CHECK(cancelled());
  reset_cancel();
  CHECK_FALSE(cancelled());
}
