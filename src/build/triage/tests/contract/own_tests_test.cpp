// A small project outside C/C++ is written and changed by one agent over all of its blocks (docs/adr/0092).
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/base/text.hpp"
#include "kk/build/testing.hpp"

using namespace kk;

TEST_CASE("own tests: whose tests failed is read from the files a runner names (ADR 0092)") {
  std::vector<analysis::CodeFile> files(3);
  files[0].path = "blocks/app/tests/unit/app.test.js", files[1].path = "blocks/hud/tests/unit/hud.test.js", files[2].path = "blocks/hud/tests/unit/test_hud.py";
  files[0].block = "app", files[1].block = files[2].block = "hud";
  for (auto& f : files) f.role = "test";
  auto failed = [&](const std::string& output) {
    std::vector<std::string> out;
    for (const auto& t : build::failed_tests_by_block(output, files)) out.push_back(t.block + " " + base::join(t.failures, " | "));
    return out;
  };
  CHECK(failed("\xe2\x9c\x94 shows (1.2ms)\n\xe2\x9c\x96 failing tests:\n\ntest at blocks/app/tests/unit/app.test.js:160:1\n\xe2\x9c\x96 full game flow (89.1ms)\n"
               "    at TestContext.<anonymous> (/home/x/blocks/app/tests/unit/app.test.js:170:3)\n") == std::vector<std::string>{"app unit: app.test.js: full game flow"});
  CHECK(failed("blocks/hud/tests/unit/test_hud.py ..F   [100%]\nE  assert 1 == 2\nFAILED blocks/hud/tests/unit/test_hud.py::test_mount - assert 1 == 2\n") ==
        std::vector<std::string>{"hud unit: test_hud.py: test_mount"});
  CHECK(failed("PASS blocks/app/tests/unit/app.test.js\nFAIL blocks/hud/tests/unit/hud.test.js\n") == std::vector<std::string>{"hud unit: hud.test.js"});
  CHECK(failed("2 of 5 failed\n").empty());
}
