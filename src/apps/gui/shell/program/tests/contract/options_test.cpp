// The command line of karkas-gui (14): what opens, and the headless checks and recorded demos (ADR 0074).
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "options.hpp"

using kk::gui::parse_options;

TEST_CASE("options: without arguments the window opens the project of the folder, at 1600x950, for a person") {
  auto o = parse_options({});
  REQUIRE(o);
  CHECK(o->project.empty());
  CHECK(o->win_w == 1600);
  CHECK(o->win_h == 950);
  CHECK(o->frames == 0);
  CHECK(o->max_seconds == 30);
  CHECK(o->script_text.empty());
  CHECK_FALSE(o->version);
}

TEST_CASE("options: what opens - the project, the level, the block, the pages") {
  auto o = parse_options({"-C", "/p", "--scope", "dsp", "--select", "dsp.fx", "--all-levels", "--lang", "ru", "--block-scale", "1.25",
                          "--settings", "--project-settings", "--chat", "--prototype", "--layout", "l.ini"});
  REQUIRE(o);
  CHECK(o->project == "/p");
  CHECK(o->scope == "dsp");
  CHECK(o->select == "dsp.fx");
  CHECK(o->all_levels);
  CHECK(o->lang == "ru");
  CHECK(o->block_scale == doctest::Approx(1.25));
  CHECK(o->open_settings);
  CHECK(o->open_project_settings);
  CHECK(o->open_chat);
  CHECK(o->open_proto);
  CHECK(o->layout_file == "l.ini");
}

TEST_CASE("options: a headless check - frames, script and drags in their order, the picture, the size, the scale") {
  auto o = parse_options({"--frames", "40", "--script", "wait 10", "--drag", "10,20,30,40", "--script", "key enter", "--screenshot", "a.png",
                          "--size", "900x600", "--scale", "9", "--max-seconds", "0", "--show", "--record", "-"});
  REQUIRE(o);
  CHECK(o->frames == 40);
  CHECK(o->script_text == "wait 10;drag 10 20 30 40;key enter;");
  CHECK(o->screenshot == "a.png");
  CHECK(o->win_w == 900);
  CHECK(o->win_h == 600);
  CHECK(o->forced_scale == doctest::Approx(4.0));  // at most 4
  CHECK(o->max_seconds == 1);                      // at least a second
  CHECK(o->show);
  CHECK(o->record == "-");
}

TEST_CASE("options: a window is never smaller than 320x240, a size without x keeps the default") {
  auto small = parse_options({"--size", "100x50"});
  REQUIRE(small);
  CHECK(small->win_w == 320);
  CHECK(small->win_h == 240);
  auto odd = parse_options({"--size", "800"});
  REQUIRE(odd);
  CHECK(odd->win_w == 1600);
  CHECK(odd->win_h == 950);
}

TEST_CASE("options: an unknown argument is no command line, --version ends the reading") {
  CHECK_FALSE(parse_options({"--frobnicate"}));
  CHECK_FALSE(parse_options({"--frames", "3", "extra"}));
  auto v = parse_options({"--version", "--frobnicate"});
  REQUIRE(v);
  CHECK(v->version);
  CHECK(std::string(kk::gui::usage_text()).starts_with("usage: karkas-gui"));
}

TEST_CASE("options: more projects open beside the first, each in a tab of its own (ADR 0111)") {
  auto o = parse_options({"--project", "/a", "--beside", "/b", "--beside", "/c"});
  REQUIRE(o);
  CHECK(o->project == "/a");
  CHECK(o->beside == std::vector<std::string>{"/b", "/c"});
}
