// Code that is there is tested before anybody is paid to write it (T-0025): a C++ block may be a header alone.
#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/test/project_setup.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;

namespace {

// `ring` is a template, all of it in its header; `player` is the program. Both are written.
struct Whole : Setup {
  Whole() {
    write(d / "project.ksl", "@project sound\nlang    cpp\nidea    plays sound\n");
    card("ring", "kind leaf\nthread any\nfn next(at) -> int\ninv after the last place comes the first\n");
    card("player", "kind entry\nthread main\ncall ring:next\n");
    write(d / "blocks/ring/api/ring.hpp", "#pragma once\nnamespace ring {\ntemplate <class T>\nT next(T at) {\n  return (at + 1) % 7;\n}\n}\n");
    write(d / "blocks/ring/tests/contract/ring_test.cpp", "TEST_CASE(\"after the last place comes the first\") {}\n");
    write(d / "blocks/player/impl/main.cpp", "#include \"ring.hpp\"\nint main() { return ring::next(6); }\n");
  }
  std::string implement() {
    cfg.tester_on = false;
    auto& e = start();
    const auto a = e.approve("api");
    REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
    const auto i = e.implement("all");
    REQUIRE_MESSAGE(i, (i ? "" : i.error().str()));
    return *i;
  }
};

// The tests of `ring` fail until its header is another one.
build::TestRun failing() {
  build::TestRun r{true, false, "", {}, "ring: 1 test fails\n"};
  build::BlockTests t;
  t.block = "ring";
  t.failures = {"contract: after the last place comes the first"};
  r.blocks.push_back(t);
  return r;
}

}  // namespace

TEST_CASE("header alone: a block whose code is there and whose tests pass has no worker (T-0025)") {
  Whole g;
  const auto out = g.implement();
  CHECK_MESSAGE(g.model.calls.empty(), out);
  CHECK_FALSE_MESSAGE(base::contains(out, "worker ring"), out);
  CHECK_FALSE(std::filesystem::exists(g.d / "blocks/ring/impl"));
  CHECK(std::ranges::find(g.tests.calls, std::vector<std::string>{"ring"}) != g.tests.calls.end());
}

TEST_CASE("header alone: when its tests fail a worker repairs it (T-0025)") {
  Whole g;
  g.tests.fn = [&g](const std::vector<std::string>&) { return std::filesystem::exists(g.d / "blocks/ring/impl/ring.cpp") ? whole() : failing(); };
  g.model.tool("write_file", {{"path", "impl/ring.cpp"}, {"content", "#include \"ring.hpp\"\n"}});
  g.model.tool("report", report("done"));
  const auto out = g.implement();
  CHECK_MESSAGE(base::contains(out, "worker ring"), out);
  CHECK_MESSAGE(g.model.calls.size() == 2, out);
}

TEST_CASE("header alone: a run that did not end says nothing, the worker looks at the block (T-0025)") {
  Whole g;
  g.tests.fn = [n = 0](const std::vector<std::string>&) mutable {
    auto r = whole();
    if (n++ == 0) r.cut = "it wrote nothing for 600 s";
    return r;
  };
  g.model.tool("report", report("done"));
  const auto out = g.implement();
  CHECK_MESSAGE(base::contains(out, "worker ring"), out);
}

TEST_CASE("header alone: a block that is only declared is written as before (T-0025)") {
  Whole g;
  write(g.d / "blocks/ring/api/ring.hpp", "#pragma once\nnamespace ring {\nint next(int at);\n}\n");
  g.model.tool("write_file", {{"path", "impl/ring.cpp"}, {"content", "#include \"ring.hpp\"\nint ring::next(int at) { return (at + 1) % 7; }\n"}});
  g.model.tool("report", report("done"));
  const auto out = g.implement();
  CHECK_MESSAGE(base::contains(out, "worker ring"), out);
}
