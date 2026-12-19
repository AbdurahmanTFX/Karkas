#include <doctest/doctest.h>

#include "kk/core/config.hpp"
#include "kk/core/editor.hpp"
#include "kk/core/platform.hpp"

using namespace kk::core;

TEST_CASE("editor: the old default of karkas.toml does not hide the editor of the user's own file") {
  Config cfg;
  CHECK(cfg.editor_command.empty());
  REQUIRE(apply_config_text(cfg, "[gui]\neditor_command = \"nano {file}\"\n", "config.toml"));  // the user's own
  REQUIRE(apply_config_text(cfg, "[gui]\neditor_command = \"xdg-open {file}\"\n", "karkas.toml"));
  CHECK(cfg.editor_command == "nano {file}");
  REQUIRE(apply_config_text(cfg, "[gui]\neditor_command = \"kate {file}\"\n", "karkas.toml"));
  CHECK(cfg.editor_command == "kate {file}");
}
