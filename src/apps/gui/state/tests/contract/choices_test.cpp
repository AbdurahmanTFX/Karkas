// The models an agent can be given, as every list of the window shows them (docs/adr/0119): each model of one connection once.
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "kk/gui/ai_link.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/test/own_agents.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

struct Window {
  test::OwnAgents on;  // what the agents of Karkas are given; the AIs of the user have client_ai_test.cpp
  test::TempDir d{"choices"};
  gui::GuiSettings settings;
  std::unique_ptr<gui::Worker> worker;
  std::unique_ptr<gui::State> state;
  std::unique_ptr<gui::AiLink> link;
  explicit Window(const std::string& toml) {
    gui::set_lang(gui::Lang::En);
    test::write(d / "project.ksl", "@project p\nidea    x\nlang    cpp\n");
    test::write(d / "karkas.toml", toml);
    worker = std::make_unique<gui::Worker>(d.path(), project::Config{}, std::function<void()>{});
    state = std::make_unique<gui::State>(*worker, settings, false, d.path(), nullptr);
    link = std::make_unique<gui::AiLink>(*state);
  }
  gui::AiLink& ai() { return *link; }
};

const char* const kClaude = R"([models.strong]
provider = "anthropic"
model = "claude-opus-5-5"
[models.medium]
provider = "anthropic"
model = "claude-sonnet-5-5"
[models.cheap]
provider = "anthropic"
model = "claude-haiku-5-5"
)";

}  // namespace

TEST_CASE("choices: three AIs of one connection are one list, each model in it once, from the small tasks to the large") {
  Window w(std::string(kClaude) + "[agents]\nmode = \"mcp\"\nclient = \"claude\"\n");
  const auto groups = w.ai().choices();
  REQUIRE(groups.size() == 1);
  const auto& m = groups[0].models;
  REQUIRE(m.size() == 4);
  CHECK(m[0].name == "Haiku 5.5");
  CHECK(m[0].tier == "cheap");
  CHECK(m[0].note == "small tasks");
  CHECK(m[1].tier == "medium");
  CHECK(m[2].tier == "strong");
  CHECK(m[2].note == "large tasks");
  CHECK(m[3].name == "Fable 5.1");  // no AI of the project has it: by the name of one of them
  CHECK(m[3].tier == "cheap:claude-fable-5-1");
  CHECK(m[3].note.empty());
  CHECK(std::ranges::all_of(m, &gui::ModelChoice::usable));
  CHECK(w.ai().tier_label("strong") == "Opus 5.5");
}

TEST_CASE("choices: a model chosen by the name of another AI is the same line") {
  Window w(std::string(kClaude) + "[roles]\nworker = \"strong:claude-sonnet-5-5\"\n");
  const auto groups = w.ai().choices();
  REQUIRE(groups.size() == 1);
  REQUIRE(groups[0].models.size() == 4);
  CHECK(groups[0].models[1].means("strong:claude-sonnet-5-5"));
  CHECK(groups[0].models[1].means("medium"));
  CHECK_FALSE(groups[0].models[2].means("strong:claude-sonnet-5-5"));
  CHECK_FALSE(groups[0].models[0].means(""));
}

TEST_CASE("choices: two AIs with one model are one line, unless they think differently") {
  const std::string deepseek = "provider = \"openai_compat\"\nbase_url = \"https://api.deepseek.com/v1\"\napi_key_env = \"DEEPSEEK_API_KEY\"\n";
  const std::string both = "[models.medium]\nmodel = \"deepseek-chat\"\n" + deepseek + "[models.cheap]\nmodel = \"deepseek-chat\"\n" + deepseek;
  Window same(both);
  auto groups = same.ai().choices();
  REQUIRE(groups.size() == 1);
  CHECK(groups[0].title == "DeepSeek");
  REQUIRE(groups[0].models.size() == 2);  // deepseek-reasoner is the other one it offers
  CHECK(groups[0].models[0].note == "small tasks, medium tasks");
  CHECK(groups[0].models[0].means("medium"));
  Window other(both + "effort = \"high\"\n");
  groups = other.ai().choices();
  REQUIRE(groups.size() == 1);
  CHECK(groups[0].models.size() == 3);
  CHECK_FALSE(groups[0].models[0].means("medium"));
}

TEST_CASE("choices: each connection has its own group, and what cannot work here says why") {
  Window w(std::string(kClaude) +
           "[models.mine]\nprovider = \"openai_compat\"\nmodel = \"qwen3-coder\"\nbase_url = \"http://127.0.0.1:1/v1\"\n"
           "[models.mcp_claude]\nprovider = \"mcp\"\nclient = \"claude\"\n[models.mcp_cursor]\nprovider = \"mcp\"\nclient = \"cursor\"\n"
           "[agents]\nmode = \"mcp\"\nclient = \"claude\"\n");
  const auto groups = w.ai().choices();
  REQUIRE(groups.size() == 4);
  const auto of = [&](const std::string& tier) {
    return *std::ranges::find_if(groups, [&](const auto& g) { return std::ranges::any_of(g.models, [&](const auto& m) { return m.means(tier); }); });
  };
  CHECK(of("mcp_claude").title == "Claude Code");
  CHECK(of("mcp_claude").models.size() == 5);  // its own choice, Haiku, Sonnet, Opus, Fable
  CHECK(of("mcp_cursor").models.size() == 1);
  CHECK(of("mcp_cursor").models[0].name == "Cursor");
  CHECK(of("mine").title == "127.0.0.1");
  CHECK(of("mine").models[0].name == "qwen3-coder");
  CHECK_FALSE(of("mine").models[0].usable);  // the client is Claude Code alone
  CHECK(of("strong").models[0].usable);
}

#ifndef _WIN32
TEST_CASE("ai: nothing the look for AIs started goes on when its window is gone (T-0030)") {
  namespace fs = std::filesystem;
  using Clock = std::chrono::steady_clock;
  const test::TempDir d("look");
  const auto file = [&](const char* name) { return (d / name).string(); };
  test::write(d / "bin/agy", "#!/bin/sh\ntrap \"touch '" + file("stopped") + "'; exit 1\" TERM INT\ntouch '" + file("asked") + "'\ni=0\nwhile [ $i -lt 150 ]; do sleep 0.1; i=$((i+1)); done\n");
  fs::permissions(d / "bin/agy", fs::perms::owner_all);
  const test::Env path("PATH", file("bin") + ":" + std::getenv("PATH")), data("XDG_DATA_HOME", file("data"));
  auto closed = Clock::now();
  {
    const Window w("[models.other]\nprovider = \"mcp\"\nclient = \"agy\"\n");
    for (const auto until = Clock::now() + std::chrono::seconds(20); !fs::exists(d / "asked") && Clock::now() < until;) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    REQUIRE(fs::exists(d / "asked"));  // it names its models for 15 seconds
    closed = Clock::now();
  }
  CHECK(fs::exists(d / "stopped"));
  CHECK(Clock::now() - closed < std::chrono::seconds(5));
}
#endif
