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

TEST_CASE("own tests: a runner that names a failed test without the way to its file (ADR 0123)") {
  std::vector<analysis::CodeFile> files(4);
  files[0].path = "blocks/hud/tests/test_hud.py", files[1].path = "blocks/ring/ring_test.go", files[2].path = "blocks/ring/ring.rs", files[3].path = "blocks/app/tests/test_app.py";
  files[0].block = "hud", files[1].block = files[2].block = "ring", files[3].block = "app";
  files[0].role = files[1].role = files[3].role = "test";
  auto failed = [&](const std::string& output) {
    std::vector<std::string> out;
    for (const auto& t : build::failed_tests_by_block(output, files)) out.push_back(t.block + " " + base::join(t.failures, " | "));
    return out;
  };
  using List = std::vector<std::string>;
  // python -m unittest
  const std::string hud = "======\nFAIL: test_mount (test_hud.HudTest.test_mount)\n------\nTraceback (most recent call last):\n  File \"/home/x/blocks/hud/tests/test_hud.py\", line 5, in test_mount\nAssertionError: 1 != 2\n\n";
  CHECK(failed(hud + "------\nRan 2 tests in 0.001s\n\nFAILED (failures=1)\n") == List{"hud unit: test_hud.py: test_mount"});
  CHECK(failed("FAIL: test_mount (test_hud.HudTest.test_mount)\nFAILED (failures=1)\n") == List{"hud unit: test_hud.py: test_mount"});
  // go test
  CHECK(failed("--- FAIL: TestPush (0.00s)\n    ring_test.go:12: got 1\nFAIL\nFAIL\tshop/ring\t0.003s\nFAIL\n") == List{"ring unit: ring_test.go: TestPush"});
  // cargo test
  CHECK(failed("test ring::tests::pop ... ok\ntest ring::tests::push ... FAILED\n\nfailures:\n\n---- ring::tests::push stdout ----\nthread 'ring::tests::push' panicked at blocks/ring/ring.rs:12:5:\nassertion failed\n\n"
               "failures:\n    ring::tests::push\n\ntest result: FAILED. 1 passed; 1 failed\n") == List{"ring unit: ring.rs: ring::tests::push"});
  // One that belongs to nobody: the answer is about the whole project.
  CHECK(failed(hud + "FAIL: test_all (whole.Test.test_all)\nFAILED (failures=2)\n").empty());
}
