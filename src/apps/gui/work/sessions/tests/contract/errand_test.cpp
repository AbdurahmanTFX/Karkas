// A command a page of the window has done for itself (docs/adr/0103); a script stands in for karkas.
#include <doctest/doctest.h>

#include <sys/stat.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/errand.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace std::chrono_literals;

#ifndef _WIN32  // the fake karkas is a shell script (docs/adr/0046)

namespace {

std::filesystem::path fake_cli(const test::TempDir& d, const std::string& body) {
  auto p = d.path() / "karkas";
  REQUIRE(base::write_file(p, "#!/bin/sh\n" + body));
  ::chmod(p.c_str(), 0755);
  return p;
}

}  // namespace

TEST_CASE("errand: the command runs beside the window, its last line of JSON is the answer (ADR 0103)") {
  const test::TempDir d;
  const auto cli = fake_cli(d, "printf '%s|' \"$@\" > \"$(dirname \"$0\")/args\"\necho '· reads the library' >&2\necho '· asks a model' >&2\necho '{\"blocks\": []}'\n");
  std::atomic<int> woken{0};
  gui::Errand e(d.path(), cli, [&] { ++woken; });
  CHECK(e.state().count == 0);
  CHECK_FALSE(e.state().running);
  e.start({"shop", "ask", "keeps pages"});
  CHECK(e.state().count == 1);
  REQUIRE(e.wait(5s));
  const auto s = e.state();
  CHECK(s.answer == "{\"blocks\": []}");
  CHECK(s.error.empty());
  CHECK(s.progress == "asks a model");
  CHECK_FALSE(s.stopped);
  CHECK(s.seconds > 0);
  CHECK(woken > 0);
  CHECK(test::read(d / "args") == "--project|" + d.path().string() + "|shop|ask|keeps pages|");
}

TEST_CASE("errand: what went wrong is said in the words of the command") {
  const test::TempDir d;
  gui::Errand e(d.path(), fake_cli(d, "echo '· reads' >&2\necho 'karkas: no model answers' >&2\nexit 1\n"), {});
  e.start({"x"});
  REQUIRE(e.wait(5s));
  CHECK(e.state().error == "no model answers");
  CHECK(e.state().answer.empty());

  gui::Errand silent(d.path(), fake_cli(d, "exit 3\n"), {});
  silent.start({"x"});
  REQUIRE(silent.wait(5s));
  CHECK(base::contains(silent.state().error, "3"));

  gui::Errand nobody(d.path(), d.path() / "no_such_program", {});
  nobody.start({"x"});
  REQUIRE(nobody.wait(5s));
  CHECK_FALSE(nobody.state().error.empty());
}

TEST_CASE("errand: it is stopped, and a new one takes the place of one that runs") {
  const test::TempDir d;
  const auto cli = fake_cli(d, "[ \"$3\" = quick ] && { echo '{\"n\": 2}'; exit 0; }\nsleep 30 &\nwait $!\necho '{\"n\": 1}'\n");
  gui::Errand e(d.path(), cli, {});
  e.start({"slow"});
  CHECK_FALSE(e.wait(100ms));
  e.stop();
  REQUIRE(e.wait(5s));
  CHECK(e.state().stopped);
  CHECK(e.state().answer.empty());
  CHECK(e.state().error.empty());

  e.start({"slow"});
  e.start({"quick"});
  REQUIRE(e.wait(5s));
  CHECK(e.state().count == 3);
  CHECK(e.state().answer == "{\"n\": 2}");
  CHECK_FALSE(e.state().stopped);
  std::this_thread::sleep_for(100ms);  // what the one before leaves behind changes nothing
  CHECK(e.state().answer == "{\"n\": 2}");
}

TEST_CASE("errand: the window closes while it runs") {
  const test::TempDir d;
  const auto began = std::chrono::steady_clock::now();
  {
    gui::Errand e(d.path(), fake_cli(d, "sleep 30 &\nwait $!\n"), {});
    e.start({"slow"});
    CHECK_FALSE(e.wait(100ms));
  }
  CHECK(std::chrono::steady_clock::now() - began < 10s);
}

#endif
