#include <doctest/doctest.h>

#include <csignal>
#include <filesystem>
#include <iterator>
#include <thread>

#ifndef _WIN32
#include <sys/resource.h>
#endif

#include "kk/base/cancel.hpp"
#include "kk/base/paths.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("paths: is_within rejects escapes") {
  kk::test::TempDir d{"paths"};
  kk::test::write(d / "blk/impl/a.cpp", "x");
  CHECK(base::is_within(d / "blk", d / "blk/impl/a.cpp"));
  CHECK(base::is_within(d / "blk", d / "blk/impl/../impl/new.cpp"));
  CHECK_FALSE(base::is_within(d / "blk", d / "blk/../other.cpp"));
  CHECK_FALSE(base::is_within(d / "blk", "/etc/passwd"));
#ifndef _WIN32  // a symlink needs a privilege on Windows (docs/adr/0046)
  std::filesystem::create_directory_symlink("/tmp", d / "blk/link");
  CHECK_FALSE(base::is_within(d / "blk", d / "blk/link/x"));
#endif
}

TEST_CASE("paths: a file is written with the folders it lies in") {
  kk::test::TempDir d{"write"};
  REQUIRE(base::write_file(d / "a/b/c.txt", "hello"));
  CHECK(base::read_file(d / "a/b/c.txt").value() == "hello");
}

#ifndef _WIN32  // POSIX modes
TEST_CASE("paths: a folder goes with the files in it that may only be read") {
  test::TempDir d("tree");
  test::write(d / "copy/.git/objects/ab/cd", "an object of git\n");
  std::filesystem::permissions(d / "copy/.git/objects/ab/cd", std::filesystem::perms::owner_read);
  base::remove_tree(d / "copy");
  CHECK_FALSE(std::filesystem::exists(d / "copy"));
  base::remove_tree(d / "copy");  // nothing there: nothing happens
  CHECK(std::filesystem::exists(d.path()));
}

TEST_CASE("paths: a file that did not fit is no file, and the old one stays") {
  kk::test::TempDir d{"full"};
  REQUIRE(base::write_file(d / "a.txt", "old"));
  rlimit was{};
  REQUIRE(getrlimit(RLIMIT_FSIZE, &was) == 0);
  auto* const before = std::signal(SIGXFSZ, SIG_IGN);
  auto small = was;
  small.rlim_cur = 100;
  REQUIRE(setrlimit(RLIMIT_FSIZE, &small) == 0);
  const auto r = base::write_file(d / "a.txt", std::string(1000, 'x'));  // less than a buffer: written at the end
  setrlimit(RLIMIT_FSIZE, &was);
  std::signal(SIGXFSZ, before);
  CHECK_FALSE(r);
  CHECK(kk::test::read(d / "a.txt") == "old");
  CHECK(std::distance(std::filesystem::directory_iterator(d.path()), {}) == 1);  // nor what was begun
}

TEST_CASE("paths: write_file keeps the mode of the file it replaces, so a script stays executable (bugs.txt 23)") {
  namespace fs = std::filesystem;
  kk::test::TempDir d{"mode"};
  const auto script = d / "run.sh";
  REQUIRE(base::write_file(script, "#!/bin/sh\n"));
  fs::permissions(script, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read |
                              fs::perms::others_exec,
                  fs::perm_options::replace);
  REQUIRE(base::write_file(script, "#!/bin/sh\necho hi\n"));
  CHECK(base::read_file(script).value() == "#!/bin/sh\necho hi\n");
  const auto mode = fs::status(script).permissions();
  CHECK((mode & fs::perms::owner_exec) != fs::perms::none);
  CHECK((mode & fs::perms::others_exec) != fs::perms::none);
  // A new file gets the default mode: nothing to keep.
  REQUIRE(base::write_file(d / "new.txt", "x"));
  CHECK((fs::status(d / "new.txt").permissions() & fs::perms::owner_exec) == fs::perms::none);
}
#endif

TEST_CASE("cancel: process flag and per-thread scopes (ADR 0019)") {
  base::reset_cancel();
  CHECK_FALSE(base::cancelled());
  bool stop = false;
  {
    base::CancelScope outer([&] { return stop; });
    CHECK_FALSE(base::cancelled());
    {
      base::CancelScope inner([] { return false; });
      stop = true;
      CHECK(base::cancelled());  // an outer scope counts inside an inner one
    }
    stop = false;
    CHECK_FALSE(base::cancelled());
    bool other_thread = true;
    std::thread([&] {
      stop = true;
      other_thread = base::cancelled();  // scopes belong to their thread
    }).join();
    CHECK_FALSE(other_thread);
    CHECK(base::cancelled());
  }
  CHECK_FALSE(base::cancelled());
  base::request_cancel();
  CHECK(base::cancel_requested());
  CHECK(base::cancelled());
  base::reset_cancel();
  CHECK_FALSE(base::cancelled());
}

TEST_CASE("paths: a text names pictures for an MCP client only under .karkas/design of its project (ADR 0093)") {
  kk::test::TempDir d;
  const auto shot = d.path() / ".karkas" / "design" / "T-0001" / "1-1-390x844.png";
  REQUIRE(base::write_file(shot, std::string("\x89PNG\r\n\x1a\n", 8)));
  REQUIRE(base::write_file(d.path() / "secret.png", "x"));
  const std::string text = "screenshot 1\n[image] " + shot.string() + "\n[image] " + (d.path() / "secret.png").string() +
                           "\n[image] " + (d.path() / ".karkas/design/T-0001/gone.png").string() + "\n[image] /etc/passwd\n" +
                           "not a line: [image] " + shot.string() + "\n";
  const auto got = base::design_images(text, d.path());
  REQUIRE(got.size() == 1);
  CHECK(got[0] == shot);
}
