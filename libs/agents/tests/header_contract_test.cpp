// Agents inside imported blocks (ADR 0027): the public part of a header as the contract, the
// sandbox over the files of a card, the tools of a worker there.
#include <doctest/doctest.h>

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

#include "kk/agents/changes.hpp"
#include "kk/agents/engine.hpp"
#include "kk/agents/header_contract.hpp"
#include "kk/agents/leaf_tools.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using json = nlohmann::json;

namespace {

const std::string kPlayer = R"(#pragma once
#include <string>

// The player.
class Player {
public:
    Player() : score_(0), name_{"p"} {}
    void Update(float dt);
    int Score() const { return score_; }
    Player &operator=(const Player &) = default;
    static const std::string NAME;
    static constexpr int kMax = 5;

private:
    int score_ = 0;
    std::string name_;
};

inline int Twice(int x) { return 2 * x; }
)";

bool kept(const std::string& before, const std::string& after, std::string* why = nullptr) {
  return agents::header_contract_kept(before, after, why);
}

std::string with(std::string text, const std::string& old, const std::string& now) {
  auto at = text.find(old);
  REQUIRE(at != std::string::npos);
  return text.replace(at, old.size(), now);
}

}  // namespace

TEST_CASE("imported blocks: a file of a language without headers keeps its public names (ADR 0051)") {
  using kk::agents::contract_kept;
  const std::string py = "def push(frame):\n    return _wrap(frame)\n\n\ndef _wrap(frame):\n    return frame\n";
  std::string why;
  // Bodies and private names are free.
  CHECK(contract_kept("app/ring.py", py, "def push(frame):\n    return frame\n", &why));
  // A public function gone, a changed parameter count or a new public function is a card change.
  CHECK_FALSE(contract_kept("app/ring.py", py, "def _wrap(frame):\n    return frame\n", &why));
  CHECK(kk::core::contains(why, "push"));
  CHECK_FALSE(contract_kept("app/ring.py", py, "def push(frame, n):\n    return frame\n", &why));
  CHECK_FALSE(contract_kept("app/ring.py", py, py + "\ndef reset():\n    pass\n", &why));
  CHECK(kk::core::contains(why, "new public"));
  // A shell script's subcommands are its contract; data files have none.
  const std::string sh = "#!/bin/bash\ncase \"$1\" in\n  start) echo s ;;\n  stop) echo t ;;\nesac\n";
  CHECK(contract_kept("run.sh", sh, core::replace_all(sh, "echo s", "echo started"), &why));
  CHECK_FALSE(contract_kept("run.sh", sh, core::replace_all(sh, "  stop) echo t ;;\n", ""), &why));
  CHECK(contract_kept("conf/idle.conf", "a = 1\n", "b = 2\n", &why));
}

TEST_CASE("header contract: private members, bodies, initial values, comments, includes and constants are free") {
  std::string after = with(kPlayer, "#include <string>\n", "#include <string>\n#include <optional>\n");
  after = with(after, "// The player.", "// The player, who walks.");
  after = with(after, "int Score() const { return score_; }", "int Score() const\n    {\n        return score_ + bonus_;\n    }");
  after = with(after, "Player() : score_(0), name_{\"p\"} {}", "Player() : score_(1), name_{\"q\"}, bonus_(2) {}");
  after = with(after, "static constexpr int kMax = 5;", "static constexpr int kMax = 7;\n    static const std::string NICKNAME;");
  after = with(after, "    int score_ = 0;\n", "    void Helper();\n    int score_ = 3;\n    int bonus_ = 0;\n    struct Cache { int a; };\n");
  after = with(after, "inline int Twice(int x) { return 2 * x; }", "inline int Twice(int x) { return x + x; }");
  std::string why;
  CHECK_MESSAGE(kept(kPlayer, after, &why), why);
  // The same header is kept, of course.
  CHECK(kept(kPlayer, kPlayer));
  // A class's default access is private: a field before any label is free; a struct's is public.
  CHECK(kept("class A {\n  int x;\npublic:\n  void f();\n};\n", "class A {\n  int x;\n  int y;\npublic:\n  void f();\n};\n"));
}

TEST_CASE("header contract: a new, changed or removed public declaration is a contract change") {
  std::string why;
  CHECK_FALSE(kept(kPlayer, with(kPlayer, "public:\n", "public:\n    void Reset();\n"), &why));
  CHECK(core::contains(why, "`void Reset()` (in Player) is a new public declaration"));
  CHECK_FALSE(kept(kPlayer, with(kPlayer, "void Update(float dt);", "void Update(float dt, bool fast);"), &why));
  CHECK(core::contains(why, "`void Update(float dt)` (in Player) was removed or changed"));
  CHECK_FALSE(kept(kPlayer, with(kPlayer, "    int Score() const { return score_; }\n", ""), &why));
  CHECK_FALSE(kept(kPlayer, with(kPlayer, "static const std::string NAME;", "static const std::string NAMES;")));
  CHECK_FALSE(kept(kPlayer, with(kPlayer, "class Player {", "class Player final {")));
  CHECK_FALSE(kept(kPlayer, with(kPlayer, "inline int Twice(int x)", "inline int Twice(long x)")));
  CHECK_FALSE(kept(kPlayer, kPlayer + "int Thrice(int x);\n", &why));
  CHECK(core::contains(why, "`int Thrice(int x)` is a new public declaration"));
  // A public field of a struct, an enumerator, a public nested type.
  CHECK_FALSE(kept("struct V {\n  float x;\n};\n", "struct V {\n  float x;\n  float y;\n};\n"));
  CHECK_FALSE(kept("enum class Kind { A, B };\n", "enum class Kind { A, B, C };\n"));
  CHECK_FALSE(kept(kPlayer, with(kPlayer, "public:\n", "public:\n    struct Stats { int hits; };\n")));
  // A removed #include may break a user that relied on it.
  CHECK_FALSE(kept(kPlayer, with(kPlayer, "#include <string>\n", "")));
}

TEST_CASE("header contract: what an imported game's headers look like (Endless Sky)") {
  const std::string prefs = R"(class Preferences {
public:
	enum class VSync : int_fast8_t {
		off = 0,
		on,
		adaptive,
	};
	static void Load();
	static bool Has(const std::string &name);
	static const std::string FRUGAL_ESCORTS;
	static const std::string LANDING_ZOOM;

private:
	static std::map<std::string, Setting> settings;
};
)";
  std::string why;
  CHECK_MESSAGE(kept(prefs, with(prefs, "\tstatic const std::string LANDING_ZOOM;\n",
                                 "\tstatic const std::string LANDING_ZOOM;\n\tstatic const std::string LOW_FUEL_WARNING;\n"),
                     &why),
                why);
  const std::string engine = R"(class Engine {
public:
	explicit Engine(PlayerInfo &player);
	void Step(bool isActive);

private:
	bool wasActive = false;
	bool hadHostiles = false;
	std::vector<int> emptySoundsTimer;
};
)";
  CHECK_MESSAGE(kept(engine, with(engine, "\tbool hadHostiles = false;\n",
                                  "\tbool hadHostiles = false;\n\t// Whether the flagship had too little fuel.\n\tbool hadLowFuel = false;\n"),
                     &why),
                why);
}
