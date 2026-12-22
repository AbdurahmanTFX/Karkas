// Screenshots of the program for the designer (docs/adr/0093): a page by a headless browser, any program by its command.
#include <doctest/doctest.h>

#include <algorithm>

#include "kk/agents/screenshot.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"
#include "project_setup.hpp"

using namespace kk;
using namespace kk::test;

namespace {

bool has(const std::vector<std::string>& argv, const std::string& word) { return std::find(argv.begin(), argv.end(), word) != argv.end(); }

core::Schema schema_of(const fs::path& root) {
  auto s = core::load_schema(root);
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  return *s;
}

}  // namespace

TEST_CASE("screenshot: the flags of a headless Chromium and of Firefox") {
  const fs::path page = "/p/blocks/app/index.html", out = "/p/.karkas/design/T-0001/1-1-390x844.png";
  auto c = agents::browser_argv("/usr/bin/chromium", page, out, "/tmp/prof", agents::kPhoneShot);
  CHECK(c.front() == "/usr/bin/chromium");
  CHECK(has(c, "--headless=new"));
  CHECK(has(c, "--window-size=390,844"));
  CHECK(has(c, "--virtual-time-budget=2000"));
  CHECK(has(c, "--screenshot=" + out.string()));
  CHECK(has(c, "--user-data-dir=/tmp/prof"));
  CHECK(c.back() == "file:///p/blocks/app/index.html");
  auto f = agents::browser_argv("/usr/lib/firefox/firefox", page, out, "/tmp/prof", agents::kDesktopShot);
  CHECK(has(f, "--headless"));
  CHECK(has(f, "--window-size=1280,800"));
  CHECK(has(f, "--screenshot"));
  CHECK(has(f, out.string()));
  CHECK(has(f, "/tmp/prof"));
  CHECK(f.back() == "file:///p/blocks/app/index.html");
  // A space in a folder is written as the browser reads it.
  CHECK(agents::browser_argv("chromium", "/my game/index.html", out, "/tmp/prof", {}).back() == "file:///my%20game/index.html");
}

TEST_CASE("screenshot: the command of the project gets the file, the size and the wait") {
  auto line = agents::shot_command("build/app --shot {out} --size {width}x{height} --wait {wait_ms}", "/p/.karkas/design/a b.png", agents::kPhoneShot);
#ifdef _WIN32
  CHECK(line == "build/app --shot \"/p/.karkas/design/a b.png\" --size 390x844 --wait 2000");
#else
  CHECK(line == "build/app --shot '/p/.karkas/design/a b.png' --size 390x844 --wait 2000");
#endif
  CHECK(agents::clamp_shot({.width = 50, .height = 9000, .wait_ms = -5}).width == 200);
  CHECK(agents::clamp_shot({.width = 50, .height = 9000, .wait_ms = -5}).height == 2560);
  CHECK(agents::clamp_shot({.width = 50, .height = 9000, .wait_ms = 60000}).wait_ms == 15000);
}

TEST_CASE("screenshot: what there is to look at — the command first, a page with a browser, else why not") {
  Site g;
  g.cfg.design_command = "true {out}";
  auto t = agents::shot_target(schema_of(g.d.path()), g.cfg);
  CHECK(t.ok());
  CHECK(t.command == "true {out}");

  g.cfg.design_command.clear();
  g.cfg.design_browser = (g.d.path() / "tools" / "chromium").string();
  write(g.d.path() / "tools" / "chromium", "#!/bin/sh\n");
  t = agents::shot_target(schema_of(g.d.path()), g.cfg);
  CHECK_MESSAGE(t.ok(), t.why_none);
  CHECK(t.page == (g.d.path() / "blocks/app/index.html").lexically_normal());
  CHECK(t.browser == g.cfg.design_browser);
  CHECK(t.shown == "blocks/app/index.html");

  g.cfg.design_browser = (g.d.path() / "tools" / "nowhere").string();
  t = agents::shot_target(schema_of(g.d.path()), g.cfg);
  CHECK_FALSE(t.ok());
  CHECK_MESSAGE(core::contains(t.why_none, "[design] browser"), t.why_none);

  Setup cli;
  write(cli.d.path() / "project.ksl", "@project tool\nlang    python\nidea    a tool\n");
  cli.card("main", "kind entry\nthread main\n");
  write(cli.d.path() / "blocks/main/main.py", "print(1)\n");
  t = agents::shot_target(schema_of(cli.d.path()), cli.cfg);
  CHECK_FALSE(t.ok());
  CHECK_MESSAGE(core::contains(t.why_none, "[design] screenshot_command"), t.why_none);
}

TEST_CASE("screenshot: a PNG or a JPEG, taken by the command of the project") {
  CHECK(agents::image_type(std::string("\x89PNG\r\n\x1a\n...", 11)) == "image/png");
  CHECK(agents::image_type(std::string("\xff\xd8\xff\xe0", 4)) == "image/jpeg");
  CHECK(agents::image_type("<html>").empty());
#ifndef _WIN32
  TempDir d;
  agents::ShotTarget t;
  t.root = d.path();
  t.command = "printf '\\211PNG\\r\\n\\032\\n%s' {width}x{height} > {out}";
  const auto out = d.path() / ".karkas/design/T-0001/1-1-390x844.png";
  auto r = agents::take_screenshot(t, agents::kPhoneShot, out);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(*r == out);
  CHECK(core::read_file(out).value_or("").ends_with("390x844"));
  t.command = "echo not a picture > {out}";
  auto bad = agents::take_screenshot(t, agents::kPhoneShot, out);
  REQUIRE_FALSE(bad);
  CHECK_MESSAGE(core::contains(bad.error().message, "not a PNG or JPEG"), bad.error().message);
  t.command = "exit 3";
  auto failed = agents::take_screenshot(t, agents::kPhoneShot, out);
  REQUIRE_FALSE(failed);
  CHECK_MESSAGE(core::contains(failed.error().message, "exit code 3"), failed.error().message);
#endif
}
