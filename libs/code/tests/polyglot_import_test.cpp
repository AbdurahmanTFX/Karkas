#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "kk/code/analyzer.hpp"
#include "kk/code/drift.hpp"
#include "kk/code/import.hpp"
#include "kk/code/init.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/index/index.hpp"
#include "kk/test/support.hpp"
#include "kk/test/polyglot.hpp"

using namespace kk;
using namespace kk::test;

namespace {

const core::Block* find(const code::ImportPlan& p, std::string_view id) {
  for (const auto& b : p.blocks) {
    if (b.id == id) return &b;
  }
  return nullptr;
}

bool calls(const core::Block& b, std::string_view target) {
  return std::any_of(b.calls.begin(), b.calls.end(), [&](const core::CallDecl& c) { return c.target.str() == target; });
}

bool has_port(const core::Block& b, std::string_view sig) {
  return std::any_of(b.ports.begin(), b.ports.end(), [&](const core::Port& p) { return p.signature() == sig; });
}

}  // namespace

TEST_CASE("polyglot: import cuts Python and shell code into blocks with ports and links (ADR 0051)") {
  Polyglot p;
  auto plan = code::plan_import(p.path());
  REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
  for (const auto& w : plan->warnings) MESSAGE(w);
  // tools/gen.ts is no project language; app/test_mixer.py is a test program.
  CHECK(std::find(plan->files.begin(), plan->files.end(), "tools/gen.ts") == plan->files.end());
  CHECK(std::find(plan->tests.begin(), plan->tests.end(), "app/test_mixer.py") != plan->tests.end());

  const auto* mixer = find(*plan, "app.mixer");
  const auto* ring = find(*plan, "app.ring");
  const auto* run = find(*plan, "scripts.run");
  const auto* common = find(*plan, "lib.common");
  REQUIRE(mixer != nullptr);
  REQUIRE(ring != nullptr);
  REQUIRE(run != nullptr);
  REQUIRE(common != nullptr);
  CHECK(mixer->purpose.value == "Mixes tracks with a gain each");
  CHECK(ring->purpose.value == "A ring of frames between the reader and the mixer");
  CHECK(has_port(*ring, "push(any)"));
  CHECK_FALSE(has_port(*ring, "wrap(any)"));  // private by its leading underscore
  CHECK(has_port(*mixer, "set_gain(any, any)"));
  CHECK(calls(*mixer, "app.ring:push"));
  CHECK(has_port(*run, "start()"));  // the script's subcommands
  CHECK(has_port(*run, "stop()"));
  CHECK(has_port(*common, "log()"));
  CHECK(calls(*run, "lib.common:log"));
}

TEST_CASE("polyglot: the warning about an added entry names the block it added (BUG-06)") {
  Polyglot p;  // the group app/ takes the id 'app'
  auto plan = code::plan_import(p.path());
  REQUIRE(plan);
  const core::Block* entry = nullptr;
  for (const auto& b : plan->blocks) {
    if (b.kind == core::BlockKind::Entry) entry = &b;
  }
  REQUIRE(entry != nullptr);
  CHECK(entry->id == "app_2");
  CHECK(std::any_of(plan->warnings.begin(), plan->warnings.end(),
                    [](const std::string& w) { return core::contains(w, "empty entry block 'app_2'"); }));
  CHECK(std::none_of(plan->warnings.begin(), plan->warnings.end(),
                     [](const std::string& w) { return core::contains(w, "block 'app'"); }));
}

TEST_CASE("polyglot: import finds the entry of a language without main() (MLANG-04)") {
  SUBCASE("JavaScript: app.js") {
    test::TempDir d;
    test::write(d.path() / "project.ksl", "@project site\nlang    javascript\n");
    test::write(d.path() / "src" / "app.js", "import { add } from './math.js';\nconsole.log(add(1, 2));\n");
    test::write(d.path() / "src" / "math.js", "// Arithmetic helpers.\nexport function add(a, b) { return a + b; }\n");
    auto plan = code::plan_import(d.path());
    REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
    for (const auto& w : plan->warnings) MESSAGE(w);
    const auto* app = find(*plan, "app");
    REQUIRE(app != nullptr);
    CHECK(app->kind == core::BlockKind::Entry);
    CHECK(find(*plan, "app_2") == nullptr);
    CHECK(std::none_of(plan->warnings.begin(), plan->warnings.end(),
                       [](const std::string& w) { return core::contains(w, "entry block"); }));
  }
  SUBCASE("Python: the __main__ guard beats an index.py") {
    test::TempDir d;
    test::write(d.path() / "project.ksl", "@project tool\nlang    python\n");
    test::write(d.path() / "pkg" / "index.py", "def lookup(k):\n    return k\n");
    test::write(d.path() / "pkg" / "cli.py", "from .index import lookup\n\nif __name__ == \"__main__\":\n    lookup(1)\n");
    auto plan = code::plan_import(d.path());
    REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
    const core::Block* entry = nullptr;
    for (const auto& b : plan->blocks) {
      if (b.kind == core::BlockKind::Entry) entry = &b;
    }
    REQUIRE(entry != nullptr);
    CHECK(entry->file_list() == std::vector<std::string>{"pkg/cli.py"});
  }
}
