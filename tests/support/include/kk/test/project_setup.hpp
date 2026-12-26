#pragma once
// Small projects for the agent tests: a scripted model, a faked build, cards written by the test.
#include <doctest/doctest.h>

#include <deque>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/agents/engine.hpp"
#include "kk/base/text.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"
#include "kk/test/scripted.hpp"

namespace kk::test {

struct Setup {
  TempDir d{"project"};
  ScriptedModel model;
  FakeTests tests;
  project::Config cfg = test_config();
  std::unique_ptr<agents::Engine> engine;
  std::function<void()> library;  // before the architect is offered blocks

  void card(const std::string& id, const std::string& lines) {
    write(d / ("blocks/" + base::replace_all(id, ".", "/") + "/block.ksl"), "@block " + id + "\npurpose does " + id + "\n" + lines);
  }
  agents::Engine& start(bool fake = true) {
    agents::EngineOptions o;
    o.providers = model.factory();
    if (fake) o.tests = &tests;
    o.library = library;
    auto e = agents::Engine::create(d.path(), cfg, o);
    REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
    engine = std::move(*e);
    return *engine;
  }
  [[nodiscard]] std::string ticket(const std::string& id = "T-0001") const { return read(d / (".karkas/tickets/" + id + ".ksl")); }
  [[nodiscard]] std::string sent(std::size_t call) { return ScriptedModel::request_text(model.calls.at(call).req); }
  // The tokens of a request, the description of its tools too.
  [[nodiscard]] std::size_t weight(std::size_t call) {
    const auto& r = model.calls.at(call).req;
    std::size_t n = 0;
    for (const auto& b : r.system) n += base::estimate_tokens(b.text);
    for (const auto& m : r.messages) {
      for (const auto& b : m.content) n += base::estimate_tokens(b.text);
    }
    for (const auto& t : r.tools) n += base::estimate_tokens(t.name + t.description + t.input_schema_json);
    return n;
  }
};

// A page of three blocks that opens from its file: app loads the stylesheet of theme and the script of gallery.
struct Site : Setup {
  explicit Site(bool written = true) {
    write(d / "project.ksl", "@project site\nlang    html css javascript\nidea    a page about pigs\n");
    card("app", "kind entry\nthread ui\ncall gallery:render\nuse theme\n");
    card("gallery", "kind leaf\nthread ui\nfn render(root) -> void\n");
    card("theme", "kind shared\nthread ui\nnote the stylesheet of the page\n");
    if (!written) return;
    write(d / "blocks/app/index.html",
          "<!doctype html>\n<link rel=\"stylesheet\" href=\"../theme/theme.css\">\n<script src=\"../gallery/gallery.js\"></script>\n"
          "<script src=\"app.js\"></script>\n");
    write(d / "blocks/app/app.js", "gallery.render(document.body);\n");
    write(d / "blocks/gallery/gallery.js", "var gallery = { render: function (root) { return root; } };\n");
    write(d / "blocks/theme/theme.css", "body { margin: 0 }\n");
  }
};

inline build::TestRun whole() { return build::TestRun{true, true, "", {}, "tests ok\n"}; }

// The states of the project, one check after another; the last one stays.
inline std::function<build::TestRun()> states(std::vector<build::TestRun> runs) {
  auto left = std::make_shared<std::deque<build::TestRun>>(runs.begin(), runs.end());
  return [left] {
    auto r = left->front();
    if (left->size() > 1) left->pop_front();
    return r;
  };
}

inline json dispatch(const std::string& block, std::vector<std::string> next = {}) {
  json j = {{"block", block}, {"difficulty", "S"}, {"why", "its part"}};
  for (const auto& n : next) j["next"].push_back({{"block", n}, {"difficulty", "S"}, {"why", "then " + n}});
  return j;
}
inline json report(const std::string& status, const std::string& fix = "did it") { return {{"status", status}, {"cause", "c"}, {"fix", fix}}; }

}  // namespace kk::test
