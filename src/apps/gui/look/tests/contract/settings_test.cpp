// The settings of the window and the file with its layout.
#include <doctest/doctest.h>

#include <cstdlib>
#include <string>

#include "kk/base/paths.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/settings.hpp"
#include "kk/test/support.hpp"

using namespace kk::gui;

TEST_CASE("settings are saved and loaded, sizes clamped") {
  kk::test::TempDir dir;
  setenv("XDG_CONFIG_HOME", dir.path().string().c_str(), 1);
  GuiSettings s;
  s.lang = Lang::Ru;
  s.block_scale = 1.75f;
  s.schema_locked = true;
  s.palette = "nord";
  s.light = true;
  s.inspector_tab = 3;
  s.library_saved = {"cache", "router"};
  s.open_projects = {"/one", "/two"};
  s.open_project = "/two";
  REQUIRE(save_settings(s));
  CHECK(settings_path() == dir.path() / "karkas" / "gui.json");
  auto l = load_settings();
  CHECK(l.lang == Lang::Ru);
  CHECK(l.block_scale == doctest::Approx(1.75f));
  CHECK(l.schema_locked);
  CHECK(l.palette == "nord");
  CHECK(l.light);
  CHECK(l.inspector_tab == 3);
  CHECK(l.library_saved == std::vector<std::string>{"cache", "router"});
  CHECK(l.open_projects == std::vector<std::string>{"/one", "/two"});
  CHECK(l.open_project == "/two");
  REQUIRE(kk::base::write_file(settings_path(), R"({"language":"en","block_scale":0.01,"inspector_tab":9})"));
  l = load_settings();
  CHECK(l.lang == Lang::En);
  CHECK(l.palette.empty());  // the first one
  CHECK_FALSE(l.light);
  CHECK(l.inspector_tab == 3);  // there are four
  CHECK_FALSE(l.schema_locked);  // free unless locked on purpose
  CHECK(l.block_scale == doctest::Approx(kMinBlockScale));  // never shrinks to a dot
  unsetenv("XDG_CONFIG_HOME");
}

TEST_CASE("the settings are saved also where a project lies in a folder whose name is no UTF-8 (T-0035)") {
  kk::test::TempDir dir;
  setenv("XDG_CONFIG_HOME", dir.path().string().c_str(), 1);
  GuiSettings s;
  s.recent = {"/caf\xe9", "/two"};
  s.palette = "nord";
  CHECK(save_settings(s));
  const auto l = load_settings();
  CHECK(l.palette == "nord");
  REQUIRE(l.recent.size() == 2);
  CHECK(l.recent[1] == "/two");
  unsetenv("XDG_CONFIG_HOME");
}

TEST_CASE("the layout file loses values that are not numbers (a saved Weight=-nan aborted the next column resize)") {
  std::string ini =
      "[Window][###tile_agents]\nPos=60,60\nSize=400,300\n\n"
      "[Table][0xF5B0B96A,11]\nRefScale=15\nColumn 0  Weight=-nan\nColumn 1  Weight=NaN\nColumn 2  Weight=inf\n"
      "Column 3  Weight=1.2000\nColumn 10 Width=27\n\n[Docking][Data]\nDockSpace ID=0x6B61726B Pos=45,27 Size=1321,716\n";
  auto clean = clean_layout_ini(ini);
  CHECK(clean.find("nan") == std::string::npos);
  CHECK(clean.find("NaN") == std::string::npos);
  CHECK(clean.find("inf") == std::string::npos);
  CHECK(clean.find("Column 3  Weight=1.2000\n") != std::string::npos);
  CHECK(clean.find("Column 10 Width=27\n") != std::string::npos);
  CHECK(clean.find("[Docking][Data]\nDockSpace ID=0x6B61726B Pos=45,27 Size=1321,716\n") != std::string::npos);
  CHECK(clean.find("Pos=60,60\n") != std::string::npos);  // "Pos=" is no "inf": only values are looked at
  CHECK(clean_layout_ini("Window=0xF98418C4 Info=1\n") == "Window=0xF98418C4 Info=1\n");
}
