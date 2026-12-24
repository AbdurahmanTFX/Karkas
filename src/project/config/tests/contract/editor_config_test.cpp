#include <doctest/doctest.h>

#include "kk/project/config.hpp"

using namespace kk;

TEST_CASE("editor: the old default of karkas.toml does not hide the editor of the user's own file") {
  project::Config cfg;
  CHECK(cfg.editor_command.empty());
  REQUIRE(project::apply_config_text(cfg, "[gui]\neditor_command = \"nano {file}\"\n", "config.toml"));  // the user's own
  REQUIRE(project::apply_config_text(cfg, "[gui]\neditor_command = \"xdg-open {file}\"\n", "karkas.toml"));
  CHECK(cfg.editor_command == "nano {file}");
  REQUIRE(project::apply_config_text(cfg, "[gui]\neditor_command = \"kate {file}\"\n", "karkas.toml"));
  CHECK(cfg.editor_command == "kate {file}");
}
