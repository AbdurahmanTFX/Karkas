#include <doctest/doctest.h>

#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

#include "kk/core/paths.hpp"
#include "kk/core/platform.hpp"
#include "kk/core/project_files.hpp"
#include "kk/test/support.hpp"
#include "kk/test/programs.hpp"

using namespace kk;
using namespace kk::test;

TEST_CASE("platform: the karkas program is found next to karkas-gui and in a build tree, and never as a bare name (ADR 0084)") {
  test::TempDir d{"karkas_cli"};
  const std::string exe = std::string("karkas") + kExe;
  const std::string gui = std::string("karkas-gui") + kExe;
  // The package: both programs in one folder. The folder is not on PATH.
  const auto cli = make_program(d.path() / "package" / exe);
  CHECK(core::karkas_cli(d.path() / "package" / gui) == cli);
  CHECK(core::karkas_cli(cli) == cli);  // karkas itself
  // A build tree: apps/gui/karkas-gui and apps/cli/karkas.
  const auto built = make_program(d.path() / "apps" / "cli" / exe);
  CHECK(core::karkas_cli(d.path() / "apps" / "gui" / gui) == built);
  // Nowhere: nothing, not "karkas", which an MCP client could not start.
  const char* path = std::getenv("PATH");
  const std::string was = path != nullptr ? path : "";
  core::set_env("PATH", (d.path() / "empty").string());
  CHECK(core::karkas_cli(d.path() / "alone" / gui).empty());
  core::set_env("PATH", (d.path() / "package").string());
  CHECK(core::karkas_cli(d.path() / "alone" / gui) == cli);
  core::set_env("PATH", was);
}
