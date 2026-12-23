#include "kk/agents/engine.hpp"
#include "kk/agents/requests.hpp"

#include "kk/agents/api_edit.hpp"
#include "kk/agents/build_files.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <deque>
#include <future>
#include <map>
#include <regex>
#include <nlohmann/json.hpp>
#include <semaphore>
#include <set>
#include <utility>

#include "kk/agents/changes.hpp"
#include "kk/agents/designer.hpp"
#include "kk/agents/edit.hpp"
#include "kk/agents/launcher.hpp"
#include "kk/agents/notes_agent.hpp"
#include "kk/agents/repair.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/agents/tools.hpp"
#include "kk/code/analyzer.hpp"
#include "kk/code/drift.hpp"
#include "kk/code/gen.hpp"
#include "kk/core/cancel.hpp"
#include "kk/core/handed.hpp"
#include "kk/core/notes.hpp"
#include "kk/core/now.hpp"
#include "kk/core/lang.hpp"
#include "kk/core/page.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/pins.hpp"
#include "kk/core/team.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/index/state.hpp"
#include "kk/llm/discover.hpp"
#include "kk/llm/mcp_bridge.hpp"
#include "kk/llm/provider.hpp"
#include "kk/templates.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

// The fns a change names in a note of a block ("fn ships_destroyed() -> int64_t") without declaring
// them: no "+ fn ships_destroyed(" line for that block and none in its card (ADR 0029). One line per gap,
// for the orchestrator that amends the change.
std::vector<std::string> fns_only_in_notes(const core::Change& c, const core::Schema& s) {
  static const std::regex named(R"(\bfn\s+([A-Za-z_][A-Za-z0-9_]*)\s*\()");
  static const std::regex declared(R"(^fn\s+([A-Za-z_][A-Za-z0-9_]*)\s*\()");
  std::map<std::string, std::set<std::string>> fns;                 // block -> fns the change declares
  std::map<std::string, std::vector<std::string>> in_notes;         // block -> fns its notes name
  std::string at;
  for (const auto& d : c.diff) {
    if (d.text.starts_with("@block ")) {
      at = std::string(core::trim(std::string_view(d.text).substr(7)));
      continue;
    }
    if (at.empty() || d.op != '+') continue;
    std::smatch m;
    if (std::regex_search(d.text, m, declared)) fns[at].insert(m[1].str());
    if (d.text.starts_with("note")) {
      for (auto it = std::sregex_iterator(d.text.begin(), d.text.end(), named); it != std::sregex_iterator(); ++it) {
        in_notes[at].push_back((*it)[1].str());
      }
    }
  }
  std::vector<std::string> gaps;
  for (const auto& [block, names] : in_notes) {
    const auto* b = s.find(block);
    for (const auto& n : names) {
      if (fns[block].contains(n) || (b != nullptr && b->port(n) != nullptr)) continue;
      gaps.push_back(fmt::format("{}: a note names fn {}() but the change declares no \"+ fn {}(...)\" line for it; add it, and a "
                                 "\"+ call {}:{}\" line to every block that will call it",
                                 block, n, n, block, n));
    }
  }
  return gaps;
}

std::string sget(const json& j, const char* k) {
  if (!j.contains(k) || j[k].is_null()) return {};
  if (j[k].is_string()) return j[k].get<std::string>();
  if (j[k].is_array()) {
    std::vector<std::string> parts;
    for (const auto& x : j[k]) parts.push_back(x.is_string() ? x.get<std::string>() : x.dump());
    return core::join(parts, ", ");
  }
  return j[k].dump();
}

std::vector<std::string> sarr(const json& j, const char* k) {
  std::vector<std::string> out;
  if (j.contains(k) && j[k].is_array()) {
    for (const auto& x : j[k]) {
      if (x.is_string()) out.push_back(x.get<std::string>());
    }
  }
  return out;
}

std::string shorten(std::string s, std::size_t n) {
  s = core::replace_all(std::move(s), "\n", " ");
  return s.size() <= n ? s : core::truncate_utf8(s, n - 3) + "...";
}

// The block whose listed file the first error line of a build names ("source/X.cpp:3:1: error: ..."), or ""
// (an imported project: the code lives in the files of the cards; ADR 0028).
// A linker error names no file ("<artificial>:(.text+0x9): undefined reference to `Panel::Panel(Player&)'"): its
// symbol's class or function is looked up as the stem of a block's file (source/Panel.cpp), as an imported
// project names them (docs/adr/0030; Endless Sky's round 3 escalated on such a line).
std::string block_of_build_error(const core::Schema& s, const std::string& summary) {
  std::map<std::string, std::string> owner;
  std::map<std::string, std::string> by_stem;
  for (const auto& b : s.blocks) {
    for (const auto& f : b.file_list()) {
      owner[f] = b.id;
      if (core::is_code_file(fs::path(f))) by_stem.emplace(core::to_lower(fs::path(f).stem().string()), b.id);
    }
  }
  for (const auto& line : core::split(summary, '\n')) {
    if (!core::contains(line, "error") && !core::contains(line, "undefined") && !core::contains(line, "multiple definition")) {
      continue;
    }
    auto colon = line.find(':');
    if (colon != std::string::npos && colon != 0) {
      if (auto it = owner.find(line.substr(0, colon)); it != owner.end()) return it->second;
    }
    for (const auto& name : link_error_names(line)) {
      if (auto it = by_stem.find(core::to_lower(name)); it != by_stem.end()) return it->second;
    }
  }
  return {};
}

// The source files of an imported block's card (headers are compiled through them).
std::vector<std::string> own_sources(const core::Block& b) {
  std::vector<std::string> out;
  for (const auto& f : b.file_list()) {
    fs::path p(f);
    if (core::language_of(p) != nullptr && core::language_of(p)->id == "cpp" && !core::is_interface_file(p)) out.push_back(f);
  }
  return out;
}

// The project's tests (files under [test] dir that no card lists) a failed test run names: no worker may
// change them, so a worker sent again for them only climbs the tiers (bugs.txt 26).
std::vector<std::string> tests_of_no_block(const core::Schema& s, const std::string& test_dir, const std::string& text) {
  std::vector<std::string> out;
  if (test_dir.empty()) return out;
  std::set<std::string> listed;
  for (const auto& b : s.blocks) {
    for (const auto& f : b.file_list()) listed.insert(f);
  }
  auto strip = [](std::string w, std::string_view chars) {
    while (!w.empty() && chars.find(w.front()) != std::string_view::npos) w.erase(0, 1);
    while (!w.empty() && chars.find(w.back()) != std::string_view::npos) w.pop_back();
    return w;
  };
  auto add_unique = [&](const std::string& rel) {
    if (!rel.empty() && !listed.contains(rel) && std::find(out.begin(), out.end(), rel) == out.end()) out.push_back(rel);
  };
  const std::string clean_dir = strip(test_dir, "/");
  const std::string prefix = clean_dir + "/";
  std::string word;
  auto take = [&] {
    auto w = strip(word, "\"'`()[]{}<>:;,");
    word.clear();
    if (w.starts_with("./")) w = w.substr(2);
    w = strip(w, ".:;,");
    if (!w.starts_with(prefix)) return;
    std::error_code ec;
    if (fs::is_regular_file(s.root / w, ec)) add_unique(w);
  };
  for (char c : text) {
    if (std::isspace(static_cast<unsigned char>(c)) != 0) {
      take();
    } else {
      word += c;
    }
  }
  take();

  // Test runners often print only the filename ("FAIL: ws_anim_test.sh") or stem ("--- FAIL: ws_anim_test")
  // without the test_dir prefix (bugs.txt 26, T-0006).
  auto has_token = [&](std::string_view needle, bool allow_dot) {
    if (needle.empty()) return false;
    auto is_name_char = [allow_dot](char ch) {
      auto u = static_cast<unsigned char>(ch);
      return std::isalnum(u) != 0 || ch == '_' || ch == '-' || (allow_dot && ch == '.');
    };
    std::size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
      bool left_ok = pos == 0 || !is_name_char(text[pos - 1]);
      std::size_t end = pos + needle.size();
      bool right_ok = end >= text.size() || !is_name_char(text[end]);
      if (left_ok && right_ok) return true;
      pos += 1;
    }
    return false;
  };
  std::error_code ec;
  const fs::path abs_dir = s.root / clean_dir;
  if (fs::is_directory(abs_dir, ec)) {
    std::vector<fs::path> candidates;
    for (auto it = fs::recursive_directory_iterator(abs_dir, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) break;
      if (it->is_regular_file(ec)) candidates.push_back(it->path());
    }
    std::sort(candidates.begin(), candidates.end());
    for (const auto& f : candidates) {
      auto rel = core::rel_str(s.root, f);
      if (listed.contains(rel)) continue;
      auto fname = f.filename().string();
      auto stem = f.stem().string();
      if (core::contains(text, rel) || has_token(fname, true) ||
          (stem.size() >= 5 && stem.find_first_of("_-") != std::string::npos && has_token(stem, false))) {
        add_unique(rel);
      }
    }
  }
  return out;
}

// The blocks whose api/ is frozen.
std::set<std::string> frozen_set(const fs::path& root) {
  std::set<std::string> out;
  auto st = index::StateStore(root).load();
  if (st) {
    for (const auto& [k, _] : st->frozen_api) out.insert(k);
  }
  return out;
}

// The inv lines a block gains by the approved changes of a ticket ("+ inv" under its "@block").
std::vector<std::string> ticket_invariants(const ChangeStore& changes, const std::string& tid, const std::string& block) {
  std::vector<std::string> out;
  auto cs = changes.list();
  if (!cs) return out;
  for (const auto& c : *cs) {
    if (c.status.value != "approved") continue;
    auto from = core::split_ws(c.from.value);
    if (std::find(from.begin(), from.end(), tid) == from.end()) continue;
    std::string at;
    for (const auto& d : c.diff) {
      if (d.text.starts_with("@block ")) {
        at = std::string(core::trim(std::string_view(d.text).substr(7)));
        continue;
      }
      if (at == block && d.op == '+' && d.text.starts_with("inv ")) out.emplace_back(core::trim(std::string_view(d.text).substr(4)));
    }
  }
  return out;
}

// Whether an approved change of the ticket changed the card of `block` (it unfreezes that block's api).
bool ticket_changed_block(const ChangeStore& changes, const std::string& tid, const std::string& block) {
  if (tid.empty()) return false;
  auto cs = changes.list();
  if (!cs) return false;
  for (const auto& c : *cs) {
    if (c.status.value != "approved") continue;
    auto from = core::split_ws(c.from.value);
    if (std::find(from.begin(), from.end(), tid) == from.end()) continue;
    for (const auto& d : c.diff) {
      if (d.text.starts_with("@block ") && core::trim(std::string_view(d.text).substr(7)) == block) return true;
    }
  }
  return false;
}

core::TrailEntry level_entry(int level, std::string role, std::vector<core::Attr> attrs) {
  core::TrailEntry e;
  e.type = core::TrailEntry::Type::Level;
  e.level = level;
  e.role = std::move(role);
  for (auto& a : attrs) {
    if (!a.value.empty()) e.attrs.push_back(std::move(a));
  }
  return e;
}

// What the files of a block hold (path -> hash; "-" when missing): the files of its card for an imported block,
// the files of its folder but its card otherwise. A worker's done with none of them changed did nothing
// (docs/adr/0031, bugs.txt 14).
std::map<std::string, std::string> block_files_state(const fs::path& root, const core::Schema& s, const core::Block& b) {
  std::map<std::string, std::string> out;
  auto put = [&](const fs::path& rel) {
    auto text = core::read_file(root / rel);
    out[rel.generic_string()] = text ? fmt::format("{:016x}", core::fnv1a64(*text)) : "-";
  };
  if (b.external()) {
    for (const auto& f : b.file_list()) put(fs::path(f));
    return out;
  }
  std::error_code ec;
  const auto dir = s.block_dir(b.id);
  for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    if (ec) break;
    if (!it->is_regular_file(ec) || it->path().filename() == "block.ksl") continue;
    put(fs::relative(it->path(), root, ec));
  }
  return out;
}

// The cost of a ticket's runs since `since` (docs/adr/0031): a run whose turns a Claude Code session Karkas
// launched served costs what that session reported (.karkas/mcp/launch/costs.jsonl, at list prices, every
// try of it counted: a refused one too); the others what their journal holds (the estimate from the turns).
struct TicketCost {
  int runs = 0;
  int sessions = 0;  // runs counted by what their session reported
  int unpriced = 0;  // of them: the tokens are known, the price of the model is not
  std::int64_t input = 0, output = 0, cache_write = 0, cache_read = 0;
  double usd = 0;
};

TicketCost ticket_cost(const fs::path& root, const std::string& ticket, std::int64_t since) {
  struct Row {
    double usd = 0;
    bool priced = false;
    std::int64_t in = 0, out = 0, cw = 0, cr = 0;
  };
  std::map<std::string, Row> session;
  for (const auto& line : core::split(core::read_file(root / ".karkas/mcp/launch/costs.jsonl").value_or(""), '\n')) {
    auto j = json::parse(line, nullptr, false);
    if (!j.is_object() || !j.contains("run") || !j["run"].is_string()) continue;
    auto& r = session[j["run"].get<std::string>()];
    r.usd += j.value("cost_usd", 0.0);
    r.priced = r.priced || j.contains("cost_usd");
    if (j.contains("usage") && j["usage"].is_object()) {
      r.in += j["usage"].value("input_tokens", std::int64_t{0});
      r.out += j["usage"].value("output_tokens", std::int64_t{0});
      r.cw += j["usage"].value("cache_creation_input_tokens", std::int64_t{0});
      r.cr += j["usage"].value("cache_read_input_tokens", std::int64_t{0});
    }
  }
  TicketCost tc;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(root / ".karkas" / "runs", ec)) {
    if (!e.is_regular_file(ec) || e.path().extension() != ".jsonl") continue;
    auto text = core::read_file(e.path());
    if (!text) continue;
    auto lines = core::split(*text, '\n');
    if (lines.empty()) continue;
    auto start = json::parse(lines.front(), nullptr, false);
    if (!start.is_object() || start.value("type", "") != "run_start" || start.value("ticket", "") != ticket ||
        start.value("ts", std::int64_t{0}) < since) {
      continue;
    }
    ++tc.runs;
    const auto name = e.path().filename().string();
    if (auto s = session.find(name); s != session.end()) {
      ++tc.sessions;
      tc.unpriced += s->second.priced ? 0 : 1;
      tc.usd += s->second.usd;
      tc.input += s->second.in;
      tc.output += s->second.out;
      tc.cache_write += s->second.cw;
      tc.cache_read += s->second.cr;
      continue;
    }
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
      auto end = json::parse(*it, nullptr, false);
      if (!end.is_object() || end.value("type", "") != "run_end") continue;
      tc.usd += end.value("cost_usd", 0.0);
      tc.input += end.value("input_tokens", std::int64_t{0});
      tc.output += end.value("output_tokens", std::int64_t{0});
      tc.cache_write += end.value("cache_write_tokens", std::int64_t{0});
      tc.cache_read += end.value("cache_read_tokens", std::int64_t{0});
      break;
    }
  }
  return tc;
}

}  // namespace

// The tester writes Karkas's contract tests; an imported block has none: the project's own build and
// tests check it (ADR 0016, 0027).
constexpr const char* kImportedNoTester =
    "block is imported code (files): it has no Karkas contract tests, the project's own build and tests check it (docs/adr/0027)";

namespace {

// What every agent that writes a web page must know (docs/adr/0086): the conventions of the generated skeletons.
constexpr std::string_view kPageHint =
    "Web page: it opens from its file (file://), without a server and without a build step, unless the cards say otherwise. So a script is a "
    "classic one: no import, no export and no fetch of local files. It defines one global named like its block (the skeleton shows "
    "the name) that holds the functions of the card, `var gallery = { render: function (root, items) { ... } };`, and ends with `if (typeof "
    "module !== \"undefined\") module.exports = gallery;` so that node tests load it with require(). A block calls another one through that "
    "global (content.texts()), inside its functions, not while its file loads. The page of the entry block loads the files of the other "
    "blocks by relative path (../gallery/gallery.js), a script after the scripts it uses. Element classes are `<block>` and "
    "`<block>__<part>` (gallery__item), a state is `is-<state>`; only the block of the stylesheet writes CSS, and it styles the names the "
    "pages and scripts use. When the project's files already use modules, keep to them. Node has no DOM: a test gives a function a small fake of "
    "what it touches, no new dependency.\n";
constexpr std::string_view kPageDesignHint =
    "This project is a web page that opens from its file. The entry block is the page (index.html and its script); a leaf is one script "
    "with one public object named like the block; data (texts, pictures) comes from a leaf whose fn return it; the look is one shared block "
    "without fn whose purpose says it is the stylesheet, and the entry block uses it. The program makes the files, their names and their "
    "wiring from the cards: do not write file paths, module formats or class names into the cards.\n";

}  // namespace

struct Engine::Impl {
  fs::path root;
  core::Config& cfg;
  EngineOptions opts;
  // Mode mcp with [agents] launch = "claude": the sessions that serve the runs of this engine (ADR 0029).
  std::unique_ptr<RunLauncher> launcher;
  std::unique_ptr<llm::IHttpTransport> http;
  std::unique_ptr<ITestService> own_tests;
  ITestService* tests = nullptr;
  std::unique_ptr<index::Index> idx;
  std::unique_ptr<code::CppAnalyzer> own_analyzer;
  index::ICodeAnalyzer* analyzer = nullptr;
  std::recursive_mutex mu;
  core::TicketStore tickets;
  ChangeStore changes;
  ProviderFactory providers;
  std::map<std::string, std::string> navigator_tier;  // scope → tier after escalations

  Impl(fs::path r, core::Config& c, EngineOptions o) : root(std::move(r)), cfg(c), opts(std::move(o)), tickets(root), changes(root) {}

  void say(const std::string& m) {
    spdlog::info("{}", m);
    if (opts.progress) opts.progress(m);
  }

  void reindex() {
    std::lock_guard lk(mu);
    if (auto r = idx->update({false, analyzer}); !r) spdlog::warn("index: {}", r.error().str());
  }

  kk::Result<core::Schema> schema() { return core::load_schema(root); }

  std::string prompt(const std::string& name, std::vector<std::pair<std::string, std::string>> vars) {
    std::string text;
    auto override_path = root / ".karkas" / "prompts" / (name + ".txt");
    if (fs::exists(override_path)) {
      text = core::read_file(override_path).value_or("");
    } else {
      text = std::string(templates::get("prompts/" + name + ".txt").value_or(""));
    }
    vars.emplace_back("ksl_reference", std::string(templates::get("prompts/ksl_reference.txt").value_or("")));
    // Language-aware test instructions for worker and tester (MLANG-04).
    auto s = schema();
    const bool is_cpp = !s || core::project_has_cpp(s->project) || core::is_auto_lang(s->project);
    if (is_cpp) {
      vars.emplace_back("worker_test_hint",
                        "doctest: #include <doctest/doctest.h>, TEST_CASE, CHECK; no main(): Karkas builds every "
                        "tests/**/*.cpp of the block into one test program with doctest's main, so a new file runs at "
                        "the next test(); never write CMake files");
      vars.emplace_back("tester_test_hint", "doctest: #include <doctest/doctest.h>");
      // The include path of the generated CMake (ADR 0083): the platformer's agents guessed paths no build finds.
      vars.emplace_back("worker_code_hint",
                        "C++: the build puts the api/ folder of this block and of every block it uses on the include "
                        "path: include a header by its file name (#include \"types.hpp\"), never by a path "
                        "(\"../../shared/types/api/types.hpp\", \"input/api/input.hpp\"). The fn lines of the card "
                        "are declared in api/<name>.hpp and defined in impl/.\n");
    } else {
      vars.emplace_back("worker_code_hint", core::is_page_project(s->project) ? std::string(kPageHint) : std::string());
      const std::string lang_str = s->project.lang.value.empty() ? "the project's language" : s->project.lang.value;
      const std::string test_cmd = cfg.test_command.empty() ? "[test] command in karkas.toml" : cfg.test_command;
      const std::string hint = fmt::format("in {}, run via {}", lang_str, test_cmd);
      vars.emplace_back("worker_test_hint", hint);
      vars.emplace_back("tester_test_hint", hint);
    }
    if (name == "architect") {
      auto part = [](const char* file) { return std::string(templates::get(file).value_or("")); };
      const bool files_only = s && core::flat_blocks(s->project);
      const bool undecided = s && core::is_auto_lang(s->project);
      std::string rules = files_only ? std::string() : part("prompts/architect_api_cpp.txt");
      if (files_only || undecided) rules += part("prompts/architect_api_files.txt");
      if (s && core::is_page_project(s->project)) rules += kPageDesignHint;
      if (!files_only) rules += part("prompts/architect_api_update.txt");
      vars.emplace_back("architect_api", rules);
    }
    return core::render_template(text, vars);
  }

  // Outside C/C++ a block has no api/ and impl/ (docs/adr/0086).
  static bool flat(const core::Schema& s) { return core::flat_blocks(s.project); }

  AgentRunner runner() { return AgentRunner(root, cfg, providers, nullptr); }

  // A fingerprint of everything a human changes to unblock a ticket: every card, every api/,
  // the frozen set and the AI the agents run on (ADR 0081: another AI may well answer otherwise).
  // The same fingerprint means nothing was done since the last run.
  std::string state_hash() {
    auto s = schema();
    if (!s) return "";
    auto files = index::collect_code_files(*s);
    std::string acc;
    for (const auto& b : s->blocks) {
      acc += b.id + "\n" + index::card_text_without_comments(b) + "\n" + index::block_api_hash(files, b.id) + "\n";
    }
    if (auto st = index::StateStore(root).load()) {
      for (const auto& [id, h] : st->frozen_api) acc += "frozen " + id + " " + h + "\n";
    }
    acc += ai_fingerprint();
    return fmt::format("{:016x}", core::fnv1a64(acc));
  }

  // The AI of the agents: the mode, which model each role, level and block goes to, and what each model is.
  std::string ai_fingerprint() const {
    std::string acc = "ai " + cfg.agents_mode + " " + cfg.mcp_client + "\n";
    for (const auto& [role, tier] : cfg.roles) acc += "role " + role + " " + tier + "\n";
    for (const auto& [level, tier] : cfg.levels) acc += fmt::format("level {} {}\n", level, tier);
    for (const auto& [block, tier] : cfg.block_tiers) acc += "block " + block + " " + tier + "\n";
    for (const auto& [name, t] : cfg.models) acc += "model " + name + " " + t.provider + " " + t.model + " " + t.base_url + " " + t.mcp_client + "\n";
    return acc;
  }

  // Why running the ticket again would only repeat its last run (empty if it may run): a
  // change of the ticket still waits for approval, or the last run stopped on something only
  // a human resolves and nothing a human changes (cards, api/, approvals) changed since.
  std::string blocked_reason(const core::Ticket& t) {
    if (auto cs = changes.list()) {
      for (const auto& c : *cs) {
        if (c.status.value != "pending") continue;
        for (const auto& part : core::split_ws(c.from.value)) {
          if (part == t.id) {
            return fmt::format("{} waits for {}: approve it (karkas approve {}) or reject it (karkas change reject {}) first",
                               t.id, c.id, c.id, c.id);
          }
        }
      }
    }
    std::size_t start = t.result.size();
    for (std::size_t i = 0; i < t.result.size(); ++i) {
      if (t.result[i].key == "status") start = i;
    }
    std::string status, state, cause, note;
    for (std::size_t i = start; i < t.result.size(); ++i) {
      const auto& r = t.result[i];
      if (r.key == "status") status = r.text;
      if (r.key == "state") state = r.text;
      if (r.key == "cause" && cause.empty()) cause = r.text;
      if (r.key == "note") note = r.text;
    }
    static const std::set<std::string> blocking = {"needs_contract_change", "escalated", "needs_tester"};
    if (!blocking.contains(status) || state.empty()) return "";
    // A model or network failure is not an answer: running again is the remedy for it.
    for (const char* w : {"failed: error", "failed: timeout", "failed: budget", "failed: max_steps", "failed: refusal",
                          "failed: end_turn"}) {
      if (core::contains(note, w)) return "";
    }
    if (state != state_hash()) return "";
    return fmt::format("{} ended with {} and nothing changed since (cards, api/, approvals, the AI): running it again would "
                       "only repeat that run.\n{}{}Act on it first, or run again with --force.",
                       t.id, status, cause.empty() ? "" : "cause: " + cause + "\n", note.empty() ? "" : "note: " + note + "\n");
  }

  std::string tier_for(const std::string& role, const std::string& fallback) {
    auto it = cfg.roles.find(role);
    std::string t = it == cfg.roles.end() ? fallback : it->second;
    return t == "auto" ? fallback : t;
  }
  // A model pinned for the block ([blocks], [levels]; ADR 0011) beats the role's tier.
  std::string tier_for(const std::string& role, const std::string& fallback, std::string_view block) {
    if (auto p = cfg.pin(block, role); !p.tier.empty()) return p.tier;
    return tier_for(role, fallback);
  }

  void trail(const std::string& tid, const core::TrailEntry& e, const std::vector<std::string>& facts = {}) {
    if (tid.empty()) return;
    std::vector<std::string> f(facts.begin(), facts.begin() + static_cast<long>(std::min<std::size_t>(facts.size(), 2)));
    if (auto r = tickets.append(tid, e, f); !r) spdlog::warn("ticket {}: {}", tid, r.error().message);
  }

  void note(const std::string& tid, const std::string& text) {
    core::TrailEntry e;
    e.type = core::TrailEntry::Type::Note;
    e.text = text;
    trail(tid, e);
  }

  void set_status(const std::string& tid, core::TicketStatus s) {
    if (!tid.empty()) (void)tickets.set_status(tid, s);
  }

  // --- contexts (9.2) ----------------------------------------------------------------------

  static void add_files(std::string& out, const fs::path& dir, const std::string& label, std::size_t inline_max,
                        std::size_t& budget, bool list_only = false) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
      const auto& e = *it;
      if (e.is_regular_file(ec) && core::is_code_file(e.path())) files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
      auto name = label + core::rel_str(dir, f);
      auto size = fs::file_size(f, ec);
      if (list_only || size > inline_max || size > budget) {
        out += fmt::format("=== {} ({} bytes, use read_file)\n", name, size);
        continue;
      }
      auto text = core::read_file(f).value_or("");
      budget -= std::min(budget, text.size());
      out += fmt::format("=== {}\n{}{}", name, text, text.ends_with("\n") ? "" : "\n");
    }
  }

  // Identifiers a block uses (its card, api/, tests and, for a worker, impl/): the declarations of
  // a big neighbor header an agent sees are these, the rest is one read_file away (ADR 0026).
  static std::set<std::string> used_identifiers(const core::Schema& s, const std::string& block, Role role,
                                                const std::string& card) {
    static const std::set<std::string> skip = {
        "const", "constexpr", "inline", "static", "struct", "class", "enum", "namespace", "using", "return", "void", "bool",
        "char", "int", "unsigned", "long", "short", "float", "double", "auto", "true", "false", "nullptr", "include", "pragma",
        "once", "std", "virtual", "override", "public", "private", "protected", "template", "typename", "default", "this",
        "for", "while", "if", "else", "switch", "case", "break", "continue", "new", "delete", "size_t", "the", "and", "of"};
    static const std::regex ident(R"([A-Za-z_][A-Za-z0-9_]{2,})");
    std::set<std::string> out;
    auto take = [&](const std::string& text) {
      for (auto it = std::sregex_iterator(text.begin(), text.end(), ident); it != std::sregex_iterator(); ++it) {
        if (!skip.contains(it->str())) out.insert(it->str());
      }
    };
    take(card);
    // An imported block: the code of its card (headers only for the tester).
    if (const auto* b = s.find(block); b != nullptr && b->external()) {
      for (const auto& f : b->file_list()) {
        fs::path p = s.root / f;
        if (!core::is_code_file(p)) continue;
        if (role != Role::Worker && p.extension().string().starts_with(".c")) continue;  // a source
        take(core::read_file(p).value_or(""));
      }
      return out;
    }
    const auto& dirs = s.project.dirs;
    std::vector<fs::path> dirs_to_read = {s.block_dir(block) / dirs.api, s.block_dir(block) / dirs.tests, s.block_dir(block) / dirs.mocks};
    if (role == Role::Worker) dirs_to_read.push_back(s.block_dir(block) / dirs.impl);
    std::error_code ec;
    for (const auto& d : dirs_to_read) {
      if (!fs::is_directory(d, ec)) continue;
      for (fs::recursive_directory_iterator it(d, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
        const auto& e = *it;
        if (e.is_regular_file(ec) && core::is_code_file(e.path())) take(core::read_file(e.path()).value_or(""));
      }
    }
    return out;
  }

  // The functions of an imported block its task names — by the card's fn names or their C++ names
  // (handle_event or HandleEvent, save) — and the identifiers of their bodies: what the worker of this
  // task needs from the linked headers, not what the whole 6 000-line file uses (ADR 0029). Empty
  // when the task names none of them or no body is found: the caller then takes the whole block.
  static std::set<std::string> focus_identifiers(const core::Schema& s, const std::string& block, const std::string& task,
                                                 std::vector<std::string>* names) {
    const auto* b = s.find(block);
    if (b == nullptr || !b->external() || task.empty()) return {};
    auto norm = [](std::string_view w) {
      std::string o;
      for (char c : w) {
        if (c != '_') o += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      }
      return o;
    };
    auto camel = [](const std::string& snake) {
      std::string o;
      bool up = true;
      for (char c : snake) {
        if (c == '_') {
          up = true;
          continue;
        }
        o += up ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
        up = false;
      }
      return o;
    };
    static const std::regex word(R"([A-Za-z_][A-Za-z0-9_]{2,})");
    std::set<std::string> words;
    for (auto it = std::sregex_iterator(task.begin(), task.end(), word); it != std::sregex_iterator(); ++it) words.insert(norm(it->str()));
    std::vector<std::string> wanted;  // C++ names of the named functions, card order
    for (const auto& p : b->ports) {
      if (p.dir != core::PortDir::Fn || !words.contains(norm(p.name))) continue;
      auto cpp = camel(p.name);
      if (std::find(wanted.begin(), wanted.end(), cpp) == wanted.end()) wanted.push_back(cpp);
      if (wanted.size() >= 8) break;
    }
    if (wanted.empty()) return {};
    static const std::regex ident(R"([A-Za-z_][A-Za-z0-9_]{2,})");
    std::set<std::string> out;
    for (const auto& f : b->file_list()) {
      fs::path p = s.root / f;
      if (core::language_of(p) == nullptr || core::is_contract_file(p)) continue;  // the sources: C/C++ files that are no header
      auto text = core::read_file(p);
      if (!text) continue;
      for (const auto& fn : wanted) {
        // A definition: "::Name(" with its body, the braces counted from the first "{" after it.
        for (std::size_t at = text->find("::" + fn + "("); at != std::string::npos; at = text->find("::" + fn + "(", at + 1)) {
          auto open = text->find_first_of("{;", at);
          if (open == std::string::npos || (*text)[open] == ';') continue;
          int depth = 0;
          std::size_t end = open;
          for (; end < text->size(); ++end) {
            if ((*text)[end] == '{') ++depth;
            if ((*text)[end] == '}' && --depth == 0) break;
          }
          std::string body = text->substr(at, std::min<std::size_t>(end - at + 1, 24 * 1024));
          for (auto it = std::sregex_iterator(body.begin(), body.end(), ident); it != std::sregex_iterator(); ++it) out.insert(it->str());
          if (names != nullptr && std::find(names->begin(), names->end(), fn) == names->end()) names->push_back(fn);
          break;
        }
      }
    }
    if (out.empty()) return {};
    for (auto it = std::sregex_iterator(task.begin(), task.end(), ident); it != std::sregex_iterator(); ++it) out.insert(it->str());
    return out;
  }

  // A neighbor's api/: a small header whole, a big one as the declarations the block uses.
  static void add_neighbor_api(std::string& out, const fs::path& dir, const std::string& label, const std::set<std::string>& used,
                               std::size_t& budget) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
      const auto& e = *it;
      if (e.is_regular_file(ec) && core::is_code_file(e.path())) files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    for (const auto& f : files) add_neighbor_file(out, f, label + core::rel_str(dir, f), used, budget);
  }

  // The files of an imported block's card (ADR 0027): small headers and sources whole, big ones by
  // size (read by offset/limit or grep), data files by size, files of the card not written yet.
  static void add_listed(std::string& out, const fs::path& root, const std::vector<std::string>& files, std::size_t& budget) {
    constexpr std::size_t kHeader = 16384;
    constexpr std::size_t kSource = 8192;
    for (const auto& rel : files) {
      fs::path p = root / rel;
      std::error_code ec;
      if (!fs::exists(p, ec)) {
        out += fmt::format("=== {} (listed in the card, does not exist yet: create it)\n", rel);
        continue;
      }
      auto text = core::read_file(p).value_or("");
      auto lines = std::count(text.begin(), text.end(), '\n');
      if (!core::is_code_file(p)) {
        out += fmt::format("=== {} ({} bytes, {} lines; data of this block: read_file with offset/limit, grep)\n", rel, text.size(), lines);
        continue;
      }
      bool header = !p.extension().string().starts_with(".c");
      std::size_t max = header ? kHeader : kSource;
      if (text.size() > max || text.size() > budget) {
        out += fmt::format("=== {} ({} bytes, {} lines; read_file with offset/limit, grep)\n", rel, text.size(), lines);
        continue;
      }
      budget -= text.size();
      out += fmt::format("=== {}\n{}{}", rel, text, text.ends_with("\n") ? "" : "\n");
    }
  }

  // Lines [from, to) of a header: the declarations whose names the block uses, each with the comment
  // lines before it. A used type whose body is big shows its head, its access labels and the members
  // the block uses, without its private part (the classes of imported code, ADR 0027).
  static void pick_used(const std::vector<std::string>& lines, std::size_t from, std::size_t to, const std::set<std::string>& used,
                        std::string& kept, std::vector<std::string>& names, bool in_class, bool private_default) {
    static const std::regex type_start(R"(^\s*(?:template\s*<[^>]*>\s*)?(?:struct|class|enum(?:\s+class)?|union)\s+([A-Za-z_]\w*))");
    static const std::regex class_start(R"(^\s*(?:template\s*<[^>]*>\s*)?(struct|class|union)\s+[A-Za-z_]\w*[^;]*$)");
    static const std::regex label(R"(^\s*(public|protected|private)\s*:(?!:))");
    static const std::regex constant(R"(([A-Za-z_]\w*)\s*(?:=|\{))");
    static const std::regex function(R"(([A-Za-z_]\w*)\s*\()");
    static const std::regex alias(R"(^\s*using\s+([A-Za-z_]\w*)\s*=)");
    constexpr std::size_t kWholeType = 1500;
    auto depth_of = [](const std::string& l) {
      int d = 0;
      for (char c : l) d += c == '{' ? 1 : c == '}' ? -1 : 0;
      return d;
    };
    bool hidden = in_class && private_default;
    bool block_comment = false;  // inside /* ... */ (license headers of imported code)
    std::string comment;
    for (std::size_t i = from; i < to; ++i) {
      const auto& l = lines[i];
      auto t = std::string(core::trim(l));
      if (block_comment) {
        block_comment = !core::contains(t, "*/");
        continue;
      }
      if (t.starts_with("/*")) {
        auto close = t.find("*/", 2);
        block_comment = close == std::string::npos;
        if (block_comment || core::trim(std::string_view(t).substr(close + 2)).empty()) {
          comment.clear();
          continue;
        }
      }
      std::smatch m;
      if (in_class && std::regex_search(l, m, label)) {
        hidden = m[1] == "private";
        if (!hidden) kept += l + "\n";
        comment.clear();
        continue;
      }
      if (t.empty() || t.starts_with("#")) {
        comment.clear();
        continue;
      }
      if (t.starts_with("//")) {
        comment += l + "\n";
        continue;
      }
      if (!in_class && (t.starts_with("namespace ") || t.starts_with("}  // namespace") || t == "}")) {
        kept += l + "\n";
        comment.clear();
        continue;
      }
      std::size_t end = i;
      std::string decl;
      bool type = std::regex_search(l, m, type_start);
      if (type) {
        decl = m[1];
        int depth = 0;
        bool opened = false;
        for (end = i; end < to; ++end) {
          for (char c : lines[end]) {
            if (c == '{') {
              ++depth;
              opened = true;
            } else if (c == '}') {
              --depth;
            }
          }
          if ((opened && depth <= 0) || (!opened && lines[end].find(';') != std::string::npos)) break;
        }
      } else {
        while (end < to && lines[end].find(';') == std::string::npos && lines[end].find('{') == std::string::npos) ++end;
        // An inline body (or a braced initializer) over several lines belongs to its declaration;
        // an extern "C" block does not (its declarations are read one by one).
        if (end < to && lines[end].find('{') != std::string::npos && !core::contains(lines[end], "extern \"C\"")) {
          const std::size_t open_line = end;
          int depth = 0;
          for (std::size_t k = i; k < to; ++k) {
            depth += depth_of(lines[k]);
            end = k;
            if (k >= open_line && depth <= 0) break;
          }
        }
        std::string joined;
        for (std::size_t k = i; k <= end && k < to; ++k) joined += lines[k] + " ";
        if (std::regex_search(joined, m, alias)) decl = m[1];
        else if (joined.find('(') != std::string::npos && std::regex_search(joined, m, function)) decl = m[1];
        else if (std::regex_search(joined, m, constant)) decl = m[1];
      }
      end = std::min(end, to - 1);
      if (hidden) {
        comment.clear();
        i = end;
        continue;
      }
      if (!decl.empty()) names.push_back(decl);
      if (!decl.empty() && used.contains(decl)) {
        std::size_t bytes = 0;
        for (std::size_t k = i; k <= end; ++k) bytes += lines[k].size() + 1;
        std::smatch cm;
        if (type && bytes > kWholeType && !in_class && end > i && std::regex_search(l, cm, class_start)) {
          // Head (up to its '{'), the used public members, the closing line.
          std::size_t body = i;
          while (body < end && lines[body].find('{') == std::string::npos) ++body;
          kept += comment;
          for (std::size_t k = i; k <= body; ++k) kept += lines[k] + "\n";
          std::vector<std::string> members;
          pick_used(lines, body + 1, end, used, kept, members, true, cm[1] == "class");
          kept += lines[end] + "\n";
        } else {
          kept += comment;
          for (std::size_t k = i; k <= end; ++k) kept += lines[k] + "\n";
        }
      }
      comment.clear();
      i = end;
    }
  }

  // A header of an imported neighbor: only the declarations the block uses (a big class as its head,
  // labels and used public members). False, and nothing written, when it has none or they do not fit.
  static bool add_used_declarations(std::string& out, const fs::path& f, const std::string& name, const std::set<std::string>& used,
                                    std::size_t& budget) {
    auto text = core::read_file(f).value_or("");
    std::vector<std::string> lines;
    for (std::size_t start = 0; start < text.size();) {
      auto end = text.find('\n', start);
      if (end == std::string::npos) end = text.size();
      lines.push_back(text.substr(start, end - start));
      start = end + 1;
    }
    if (lines.empty()) return false;
    std::string kept;
    std::vector<std::string> names;
    pick_used(lines, 0, lines.size(), used, kept, names, false, false);
    bool any = std::any_of(names.begin(), names.end(), [&](const std::string& n) { return used.contains(n); });
    if (!any || kept.size() > budget) return false;
    budget -= kept.size();
    out += fmt::format("=== {} ({} bytes; the declarations this block uses)\n{}", name, text.size(), kept);
    return true;
  }

  // One header of a neighbor: whole when small, else the declarations the block uses.
  static void add_neighbor_file(std::string& out, const fs::path& f, const std::string& name, const std::set<std::string>& used,
                                std::size_t& budget) {
    constexpr std::size_t kWhole = 2000;
    auto text = core::read_file(f).value_or("");
    if (text.size() <= kWhole && text.size() <= budget) {
      budget -= text.size();
      out += fmt::format("=== {}\n{}{}", name, text, text.ends_with("\n") ? "" : "\n");
      return;
    }
    // Chunks: a type with its body, or one declaration, each with the comment lines before it.
    std::vector<std::string> lines;  // raw: core::split trims, and a struct body keeps its indentation
    for (std::size_t start = 0; start < text.size();) {
      auto end = text.find('\n', start);
      if (end == std::string::npos) end = text.size();
      lines.push_back(text.substr(start, end - start));
      start = end + 1;
    }
    if (lines.empty()) return;
    std::string kept;
    std::vector<std::string> names;
    pick_used(lines, 0, lines.size(), used, kept, names, false, false);
    bool any = std::any_of(names.begin(), names.end(), [&](const std::string& n) { return used.contains(n); });
    if (any && kept.size() <= budget) {
      budget -= kept.size();
      out += fmt::format("=== {} ({} bytes; the declarations this block uses, read_file for the rest)\n{}", name, text.size(), kept);
    } else {
      if (names.size() > 40) names.resize(40);
      out += fmt::format("=== {} ({} bytes, use read_file; declares {})\n", name, text.size(), core::join(names, ", "));
    }
  }

  static void add_links(std::string& out, const core::Schema& s) {
    out += "--- links of the schema (wire exactly these)\n";
    for (const auto& l : s.links()) {
      if (l.kind == core::LinkKind::Use) continue;
      out += fmt::format("{} -{}-> {}\n", l.src_port.empty() ? l.src_block : l.src_block + ":" + l.src_port, core::to_string(l.kind),
                         l.dst_port.empty() ? l.dst_block : l.dst_block + ":" + l.dst_port);
    }
  }

  // The files right in the folder of a block (docs/adr/0086), without its card, tests and mocks: the text of code and
  // pages up to `inline_max`, the rest by size.
  static void add_flat_files(std::string& out, const core::Schema& s, const std::string& block, const std::string& label, std::size_t inline_max,
                             std::size_t& budget) {
    const auto* b = s.find(block);
    if (b == nullptr) return;
    const auto dir = s.block_dir(block);
    std::error_code ec;
    for (const auto& f : core::flat_block_files(s, *b)) {
      const auto name = label + core::rel_str(dir, f);
      const auto size = fs::file_size(f, ec);
      if ((!core::is_code_file(f) && !core::is_page_file(f)) || size > inline_max || size > budget) {
        out += fmt::format("=== {} ({} bytes, use read_file)\n", name, size);
        continue;
      }
      auto text = core::read_file(f).value_or("");
      budget -= std::min(budget, text.size());
      out += fmt::format("=== {}\n{}{}", name, text, text.ends_with("\n") ? "" : "\n");
    }
  }

  // Data that reaches the block through a third one (docs/adr/0091): no link leads to the block that makes it, so its names
  // would be guessed. And the other way: who reads what this block makes.
  static void add_handed(std::string& out, const core::Schema& s, const core::Block& b) {
    if (!core::shapes_on_cards(s.project)) return;
    auto add = [&](const std::string& head, const core::Block& other, const core::Handed& h, std::set<std::string>& said) {
      out += head;
      for (const auto& n : core::shape_notes(other, h)) {
        if (said.insert(n).second) out += "  note of " + other.id + ": " + core::truncate_utf8(n, 1200) + "\n";
      }
    };
    std::set<std::string> said, files;
    bool first = true;
    for (const auto& h : core::handed_data(s, b)) {
      const auto* from = s.find(h.source);
      if (std::exchange(first, false)) {
        out += "--- data this block is handed (another block passes it): read it under exactly the names its maker gives, no guesses and no spare names; a unit test may load the files of its maker for real data\n";
      }
      add(fmt::format("{} of {}() is what {}:{}() returns ({})\n", h.param, h.fn, h.source, h.source_fn, h.ret), *from, h, said);
      files.insert(h.source);
    }
    for (const auto& id : files) {
      std::size_t none = 0;
      add_flat_files(out, s, id, id + ":", 0, none);
    }
    first = true;
    for (const auto& x : s.blocks) {
      if (x.id == b.id || !x.has_code()) continue;
      for (const auto& h : core::handed_data(s, x)) {
        if (h.source != b.id) continue;
        if (std::exchange(first, false)) out += "--- who reads the data this block makes: keep to the names of the notes\n";
        add(fmt::format("{}() goes to {} as {} of {}()\n", h.source_fn, x.id, h.param, h.fn), x, h, said);
      }
    }
  }

  // What an agent of a block outside C/C++ works with: its files, those of the blocks it uses, its tests.
  static void add_flat_context(std::string& out, const core::Schema& s, const core::Block& b, Role role, std::size_t budget) {
    out += "--- files of this block\n";
    add_flat_files(out, s, b.id, "", 16384, budget);
    Sandbox sb(s, b.id, role);
    const bool style = core::is_style_block(s.project, b, s.root);
    out += style ? "--- the pages and scripts this stylesheet is for: the class names and ids they use are the ones to style, no others\n"
                 : "--- files of the blocks this one uses (read-only)\n";
    for (const auto& n : sb.neighbor_blocks()) {
      const auto* nb = s.find(n);
      if (nb != nullptr && !nb->external()) add_flat_files(out, s, n, n + ":", style ? 16384 : 6144, budget);
    }
    if (b.kind == core::BlockKind::Entry) add_links(out, s);
    else if (role == Role::Worker && !style) add_handed(out, s, b);
    const auto tests = s.block_dir(b.id) / s.project.dirs.tests;
    out += "--- tests/unit\n";
    list_tests(out, tests / "unit", "tests/unit/");
    if (std::error_code ec; role == Role::Tester || fs::is_directory(tests / "contract", ec)) {
      out += "--- tests/contract (written by the tester)\n";
      add_files(out, tests / "contract", "tests/contract/", role == Role::Tester ? 4096 : 0, budget, role != Role::Tester);
    }
  }

  // Tests of the block as a list: names say what is covered; one read_file shows a file.
  static void list_tests(std::string& out, const fs::path& dir, const std::string& label) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
      const auto& e = *it;
      if (e.is_regular_file(ec) && core::is_code_file(e.path())) files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    static const std::regex test_case(R"re(TEST_CASE\s*\(\s*"([^"]*)")re");
    for (const auto& f : files) {
      auto text = core::read_file(f).value_or("");
      std::vector<std::string> cases;
      for (auto it = std::sregex_iterator(text.begin(), text.end(), test_case); it != std::sregex_iterator(); ++it) {
        cases.push_back("\"" + (*it)[1].str() + "\"");
      }
      std::size_t more = cases.size() > 8 ? cases.size() - 8 : 0;
      if (more > 0) cases.resize(8);
      out += fmt::format("=== {}{} ({} bytes, use read_file){}{}\n", label, core::rel_str(dir, f), text.size(),
                         cases.empty() ? "" : ": " + core::join(cases, ", "), more > 0 ? fmt::format(" and {} more", more) : "");
    }
  }

  // The stable context of an agent ends with the pins of the block it works on (docs/adr/0059): its own and the
  // nested ones above it; the orchestrator gets the project's.
  std::string context_for(Role role, const std::string& block, const std::string& task = {}) {
    std::string out = context_body(role, block, task);
    std::lock_guard lk(mu);
    auto s = schema();
    if (!s) return out;
    const std::string at = role == Role::Orchestrator ? std::string() : block;
    auto section = core::pinned_section(at, core::pins_for(*s, at));
    if (section.empty()) return out;
    if (!out.empty() && !out.ends_with('\n')) out += '\n';
    return out + section;
  }

  // task: what the agent is asked (a worker of an imported block gets the headers its functions use).
  std::string context_body(Role role, const std::string& block, const std::string& task = {}) {
    std::lock_guard lk(mu);
    auto s = schema();
    if (!s) return s.error().str();
    const auto& dirs = s->project.dirs;
    std::string out;
    switch (role) {
      case Role::Orchestrator: {
        out += "idea " + s->project.idea.value + "\n";
        out += idx->overview();
        auto all = tickets.list();
        if (all && !all->empty()) {
          out += "--- recent tickets\n";
          std::size_t start = all->size() > 6 ? all->size() - 6 : 0;
          for (std::size_t i = start; i < all->size(); ++i) {
            const auto& t = (*all)[i];
            out += fmt::format("{} {} {} {}\n", t.id, t.kind.value, t.status.value,
                               shorten(t.symptom.set ? t.symptom.value : t.task.value, 80));
          }
        }
        // Each request is a chat of its own: what was settled before it (docs/adr/0087, 0088).
        if (auto n = core::load_now(root); n && (!n->decided.empty() || !n->tried.empty())) {
          out += "--- settled before (decided: holds; tried: failed, do not repeat it)\n";
          for (const auto& x : n->decided) out += "decided " + x + "\n";
          for (const auto& x : n->tried) out += "tried " + x + "\n";
        }
        return out;
      }
      case Role::Navigator: {
        const auto* b = s->find(block);
        std::string parent = b != nullptr ? b->parent : "";
        const auto* p = parent.empty() ? nullptr : s->find(parent);
        out += "parent purpose " + (p != nullptr ? p->purpose.value : s->project.idea.value) + "\n";
        auto v = idx->view(block, 1);
        out += v ? *v : v.error().message + "\n";
        return out;
      }
      case Role::Architect: {
        out += "idea " + s->project.idea.value + "\n";
        for (const auto& r : s->project.rules) out += "rule " + r.text + "\n";
        if (!s->blocks.empty()) {
          std::string parent = block.empty() ? "" : core::parent_id(block);
          if (parent.empty()) {
            out += idx->overview({true});
          } else {
            auto v = idx->view(parent, 1, {true});
            if (v) out += *v;
          }
          if (!block.empty()) {
            if (const auto* b = s->find(block)) {
              out += "--- card\n" + index::card_text_without_comments(*b);
              // The architect never rewrites a header blind (ADR 0020): an existing api/ is
              // shown to be updated in place; for a new leaf, a header of the project shows
              // the style to follow (free functions or interfaces, namespaces).
              std::size_t budget = 32 * 1024;
              auto own = s->block_dir(block) / dirs.api;
              std::error_code ec;
              if (b->has_code() && fs::is_directory(own, ec) && !fs::is_empty(own, ec)) {
                out += "--- current api/ of " + block + " (update it in place: keep its style, namespace and every "
                       "declaration the card still lists)\n";
                add_files(out, own, "api/", 16384, budget);
              } else if (b->kind != core::BlockKind::Group) {
                std::string own_parent = core::parent_id(block);
                const core::Block* sample = nullptr;
                for (const auto& x : s->blocks) {
                  if (x.id == block || !x.has_code() || x.kind == core::BlockKind::Shared) continue;
                  auto d = s->block_dir(x.id) / dirs.api;
                  if (!fs::is_directory(d, ec) || fs::is_empty(d, ec)) continue;
                  if (sample == nullptr || core::parent_id(x.id) == own_parent) sample = &x;
                  if (core::parent_id(x.id) == own_parent) break;
                }
                if (sample != nullptr) {
                  out += "--- api/ of " + sample->id + " (the style of this project's headers: follow it)\n";
                  add_files(out, s->block_dir(sample->id) / dirs.api, sample->id + ":api/", 4096, budget);
                }
              }
            }
          }
        }
        return out;
      }
      case Role::Worker:
      case Role::Tester: {
        const auto* b = s->find(block);
        if (b == nullptr) return "unknown block " + block;
        if (b->kind == core::BlockKind::Group) {
          auto v = idx->view(block, 1);
          out += v ? *v : "";
          std::size_t budget = 64 * 1024;
          for (const auto* l : s->leaves_under(block)) {
            if (flat(*s)) {
              add_flat_files(out, *s, l->id, l->id + ":", 16384, budget);
            } else {
              add_files(out, s->block_dir(l->id) / dirs.api, l->id + ":api/", 16384, budget);
            }
          }
          return out;
        }
        if (b->external()) {
          // An imported block (ADR 0027): the files of its card where they are, the declarations of
          // the linked blocks it uses (the most called first), the project's own build as its check.
          auto v = idx->view(block, 2);
          out += v ? *v : v.error().message + "\n";
          std::size_t budget = 48 * 1024;
          Sandbox sb(*s, block, role);
          out += "--- files of this block (paths from the project root, as in the card; change them in place)\n";
          add_listed(out, s->root, sb.own_files(), budget);
          std::vector<std::string> focus;
          auto used = role == Role::Worker ? focus_identifiers(*s, block, task, &focus) : std::set<std::string>{};
          if (used.empty()) used = used_identifiers(*s, block, role, v ? *v : std::string());
          out += focus.empty() ? std::string("--- headers of linked blocks (the declarations this block uses; read_file <path> for the rest)\n")
                               : fmt::format("--- headers of linked blocks (the declarations that {} of this task use; read_file <path> "
                                             "or grep for the rest)\n",
                                             core::join(focus, ", "));
          std::map<std::string, int> calls;
          for (const auto& c : b->calls) ++calls[c.target.block];
          auto neighbors = sb.neighbor_blocks();
          std::stable_sort(neighbors.begin(), neighbors.end(), [&](const std::string& x, const std::string& y) { return calls[x] > calls[y]; });
          // Their own budget, and only headers with declarations the block uses: a turn over the MCP
          // output limit is saved to a file the model reads in pieces (ADR 0028).
          std::size_t neighbor_budget = 20 * 1024;
          std::vector<std::string> more;
          for (const auto& n : neighbors) {
            const auto* nb = s->find(n);
            if (nb == nullptr || n == "shared.probe") continue;
            if (!nb->external()) {
              add_neighbor_api(out, s->block_dir(n) / dirs.api, n + ":api/", used, neighbor_budget);
              continue;
            }
            for (const auto& f : nb->file_list()) {
              fs::path p = s->root / f;
              if (!core::is_contract_file(p)) continue;  // headers, or the files of a language without them (ADR 0051)
              if (!add_used_declarations(out, p, f, used, neighbor_budget)) more.push_back(f);
            }
          }
          if (!more.empty()) {
            std::vector<std::string> first(more.begin(), more.begin() + static_cast<long>(std::min<std::size_t>(more.size(), 10)));
            out += fmt::format("(+{} more headers of linked blocks: {}{}; grep them or read_file)\n", more.size(), core::join(first, " "),
                               more.size() > first.size() ? " ..." : "");
          }
          out += "--- checks\nthe project's own build and tests (build(), test()); Karkas keeps no test files for an imported block\n";
          return out;
        }
        auto v = idx->view(block, 2);
        out += v ? *v : v.error().message + "\n";
        std::size_t budget = 48 * 1024;
        if (flat(*s)) {
          add_flat_context(out, *s, *b, role, budget);
          return out;
        }
        out += "--- api (frozen contract)\n";
        add_files(out, s->block_dir(block) / dirs.api, "api/", 16384, budget);
        Sandbox sb(*s, block, role);
        out += "--- neighbor api\n";
        auto used = used_identifiers(*s, block, role, v ? *v : std::string());
        for (const auto& n : sb.neighbor_blocks()) {
          if (n == "shared.probe") continue;
          add_neighbor_api(out, s->block_dir(n) / dirs.api, n + ":api/", used, budget);
        }
        if (b->kind == core::BlockKind::Entry) add_links(out, *s);
        if (role == Role::Worker) {
          out += "--- impl\n";
          add_files(out, s->block_dir(block) / dirs.impl, "impl/", 8192, budget);
          out += "--- tests/unit\n";
          list_tests(out, s->block_dir(block) / dirs.tests / "unit", "tests/unit/");
          out += "--- tests/contract (written by the tester)\n";
          add_files(out, s->block_dir(block) / dirs.tests / "contract", "tests/contract/", 0, budget, true);
        } else {
          out += "--- mocks\n";
          add_files(out, s->block_dir(block) / dirs.mocks, "mocks/", 12000, budget);
          out += "--- tests/contract (existing)\n";
          add_files(out, s->block_dir(block) / dirs.tests / "contract", "tests/contract/", 4096, budget);
        }
        return out;
      }
      case Role::Designer:  // its context is made by run_designer (docs/adr/0093)
        break;
    }
    return out;
  }

  std::string last_tests(const std::string& block) {
    std::lock_guard lk(mu);
    auto st = idx->status(block);
    return st ? *st : "";
  }

  // The starter files of the blocks without one, and what to do next.
  std::string flat_skeletons(const core::Schema& s) {
    auto g = code::write_skel(s, "all");
    if (!g) return "no skeletons: " + g.error().message + "\n";
    reindex();
    return (g->written.empty() ? std::string() : "generated: " + core::join(g->written, ", ") + "\n") +
           (cfg.mcp() ? "next: kk_implement (MCP; or `karkas implement all` in the background)\n" : "next: karkas implement all\n");
  }

  // --- leaves ---------------------------------------------------------------------------------

  // approve_now: Auto approves the worker's card diff in its run, which goes on (ADR 0026).
  LeafOutcome run_worker(const std::string& block, const std::string& tid, const std::string& task,
                         const std::string& difficulty, const std::string& prompt_name = "worker",
                         const std::string& fixed_tier = "", const LeafToolHost::ApproveNow& approve_now = {},
                         const Baseline& before = {}) {
    auto code = [&] {
      auto s = schema();
      return s ? index::block_code_hash(index::collect_code_files(*s), block) : std::string();
    };
    const auto was = code();
    auto out = work_on_leaf(block, tid, task, difficulty, prompt_name, fixed_tier, approve_now, before);
    // Files that were changed and not finished make a block look written: it is marked until a worker reports it done, its
    // ticket closes or a human confirms it (docs/adr/0091).
    index::StateStore store(root);
    std::lock_guard lk(mu);
    if (out.status == "done" || out.status == "fixed") {
      clear_unfinished([&](const std::string& b, const std::string&) { return b == block; });
    } else if ((out.status == "failed" || out.status == "escalated") && code() != was) {
      (void)store.mark_review(block, fmt::format("{}{}: {}", index::kUnfinished, tid.empty() ? "" : " (" + tid + ")",
                                                 out.cause.empty() ? "its run changed the files and ended without a report" : shorten(out.cause, 200)));
    }
    return out;
  }

  void clear_unfinished(const std::function<bool(const std::string& block, const std::string& reason)>& which) {
    index::StateStore store(root);
    std::lock_guard lk(mu);
    auto st = store.load();
    if (!st) return;
    for (const auto& [b, reason] : st->review) {
      if (reason.starts_with(index::kUnfinished) && which(b, reason)) (void)store.clear_review(b);
    }
  }

  LeafOutcome work_on_leaf(const std::string& block, const std::string& tid, const std::string& task, const std::string& difficulty,
                           const std::string& prompt_name, const std::string& fixed_tier, const LeafToolHost::ApproveNow& approve_now,
                           const Baseline& before) {
    LeafOutcome out;
    auto s = schema();
    if (!s) {
      out.status = "failed";
      out.cause = s.error().message;
      return out;
    }
    const auto* b = s->find(block);
    if (b == nullptr || !b->has_code()) {
      out.status = "failed";
      out.cause = "not a leaf: " + block;
      return out;
    }
    // An imported block: its files where they are, its headers' public part as the contract and the
    // project's own build as the check (ADR 0027).
    const bool imported = b->external();
    std::string tier = fixed_tier;
    std::string reason;
    if (auto p = cfg.pin(block, "worker"); tier.empty() && !p.tier.empty()) {
      tier = p.tier;
      reason = "pinned by " + p.by;
    }
    if (tier.empty()) {
      std::lock_guard lk(mu);
      auto snap = idx->snapshot();
      auto runs = idx->runs();
      // Self-tuning statistics: first-attempt cheap worker runs of the same bucket.
      auto rt = route_block(*s, snap, runs, block, difficulty, cfg);
      reason = rt.reason;
      tier = tier_for("worker", rt.tier);
    }
    say(fmt::format("worker {}: tier {} ({})", block, tier, reason.empty() ? "fixed" : reason));
    const bool files_only = !imported && flat(*s);
    auto system = prompt(prompt_name == "worker" && imported ? "worker_imported"
                         : files_only && (prompt_name == "worker" || prompt_name == "composer") ? prompt_name + "_files" : prompt_name, {{"block", block}});
    // The focus of the context is what the plan asks of this block (its why names the functions in the
    // orchestrator's words); the ticket's prose would match plain words like "ships" (ADR 0029).
    const std::string& focus_task = task;
    auto context = context_for(Role::Worker, block, focus_task);
    int level = core::trail_level(block);
    // Access to the own api/ in a ticket (ADR 0020): a frozen api lets constant values change
    // (tuning a number is not a contract change); an api unfrozen by an approved @change is
    // brought in line with the card by the worker itself. Outside tickets api/ is read-only.
    ApiAccess api_access = ApiAccess::None;
    std::string api_note;
    std::string users_note;
    if (auto users = Sandbox(*s, block, Role::Worker).user_blocks(); !users.empty()) {
      users_note = files_only ? "--- blocks that use this block (their files are readable as <block>:<file>)\n" + core::join(users, ", ") + "\n"
                   : imported ? "--- blocks that use this block (their headers are readable under their paths)\n" + core::join(users, ", ") + "\n"
                            : "--- blocks that use this block (their api/ is readable as <block>:api/<file>)\n" + core::join(users, ", ") + "\n";
    }
    const std::string imported_unfrozen_note =
        "--- headers of this block\nunfrozen by a change approved in this ticket: bring them in line with the card (add or "
        "change exactly what the card names, keep every other declaration), then the sources. Report api=changed.\n";
    if (imported) {
      // The headers' public part is what other blocks build on; the rest is free (ADR 0027). A change
      // of this ticket already approved for the block unfreezes them, as it does an api/.
      if (ticket_changed_block(changes, tid, block)) {
        api_access = ApiAccess::Full;
        api_note = imported_unfrozen_note;
      } else if (b->kind == core::BlockKind::Entry) {
        // Nothing builds on the entry block and its card lists no fn (E08): its public names are free,
        // or a new global function of a script could never be added (bugs.txt 28).
        api_access = ApiAccess::Imported;
        api_note = "--- files of this block\nthe entry block: no other block builds on it, so its public names are free (a new "
                   "function, type or subcommand needs no card change).\n";
      } else {
        api_access = ApiAccess::Imported;
        api_note = "--- headers of this block (in a language without headers: its files)\ntheir public part is the contract: "
                   "keep every public or protected declaration as it is. Free: private members (fields, helper methods, "
                   "types), bodies, initial values, comments, new #include or import lines and new public constants (C/C++). "
                   "A new or changed public function, type, field or shell subcommand is a card change: report "
                   "needs_contract_change with the card line in proposal.\n";
      }
    } else if (!tid.empty() && prompt_name == "worker" && !files_only) {
      auto st = index::StateStore(root).load();
      bool frozen = st && st->frozen_api.contains(block);
      bool any_frozen = st && !st->frozen_api.empty();
      bool has_api = !index::block_api_hash(index::collect_code_files(*s), block).empty();
      const bool has_fn = std::any_of(b->ports.begin(), b->ports.end(), [](const core::Port& p) { return p.dir == core::PortDir::Fn; });
      if (!has_api && has_fn) {
        // Nobody can keep a contract that is not written: without this the worker may not write the header its card
        // asks for, and every block that uses this one guesses the declarations (Test_game, docs/adr/0085).
        api_access = ApiAccess::Full;
        api_note = fmt::format("--- api/ of this block\nthere is no header yet: create api/{}.hpp with the fn lines of the card (free functions "
                               "in the namespace your code uses, or {}), include it in your impl. The other blocks include it by its "
                               "file name. Report api=changed.\n",
                               core::last_segment(block), core::target_name(block));
      } else if (frozen) {
        api_access = ApiAccess::ValuesOnly;
        api_note = "--- api/ of this block\nfrozen: its declarations, types and signatures are the contract. Values of "
                   "constants in api/ may be changed and new constexpr constants added when the ticket asks for it "
                   "(that is not a contract change).\n";
      } else if (any_frozen && has_api) {
        api_access = ApiAccess::Full;
        bool behind = false;
        std::vector<std::string> differ;
        {
          std::lock_guard lk(mu);
          auto snap = idx->snapshot();
          for (const auto& d : snap.drift) {
            if (d.block != block || d.code != "D04") continue;
            if (d.severity == "E") behind = true;
            else differ.push_back(d.message);
          }
        }
        // Behind its card (D04 E): the worker catches up. Other parameter counts (D04 W): either
        // side may be right. Already in line: an old unfreeze, not a request; telling it "the
        // card changed" made a worker look for work that was not there.
        if (behind) {
          api_note = "--- api/ of this block\nunfrozen and behind its card: an approved @change added declarations to the "
                     "card that api/ lacks (see the drift in the last build/test). Bring api/ in line with the card: add "
                     "or change exactly those declarations, in the style and namespace of the existing header, keep "
                     "every other declaration (new constexpr constants the ticket needs are allowed besides). Then the "
                     "impl. Report api=changed.\n";
        } else if (!differ.empty()) {
          api_note = fmt::format("--- api/ of this block\nunfrozen; api/ and the card differ: {}. When the card is right, change "
                                 "api/ to match it (report api=changed); when api/ is right (say, a parameter with a default that "
                                 "keeps the old calls), keep it and report needs_contract_change with the card line in proposal.\n",
                                 core::join(differ, "; "));
        } else {
          // Constants are never on a card: "only what the card names" made the worker of config
          // refuse new constants a frozen api/ would take (flappy T-0014).
          api_note = "--- api/ of this block\nunfrozen but already in line with its card: as in a frozen api/, add new "
                     "constexpr constants and change values of constants when the ticket needs them (a card never names "
                     "constants); any other declaration changes only when the ticket needs one the card names and api/ "
                     "lacks.\n";
        }
      }
    }
    int at_tier = 0;
    std::string history;
    bool stale_test_asked = false;  // the tester looked at failing project tests of no block (bugs.txt 26)
    for (int attempt = 1; attempt <= 12; ++attempt) {
      // The context shows the block's files: a retry sees them as the last attempt left them, not as they were
      // before it (bugs.txt 27: the retry of workspaces.profiles was shown the old notify_profile).
      if (attempt > 1) context = context_for(Role::Worker, block, focus_task);
      std::string task_text;
      bool feature_ticket = false;
      if (!tid.empty()) {
        auto t = tickets.load(tid);
        if (t) {
          task_text += core::path_view(*t, block) + "\n";
          feature_ticket = t->kind.value == "feature";
        }
      }
      task_text += api_note + users_note + "--- task\n" + task + "\n--- last build/test\n" + last_tests(block);
      if (!history.empty()) task_text += "--- previous attempts (do not repeat them)\n" + history;
      AgentSpec spec;
      spec.role = Role::Worker;
      spec.role_name = prompt_name == "worker" ? "worker" : prompt_name;
      spec.block = block;
      spec.ticket = tid;
      spec.tier = tier;
      spec.attempt = attempt;
      spec.system_text = system;
      spec.context_text = context;
      spec.task_text = task_text;
      spec.max_steps = cfg.max_steps_worker;
      spec.max_tokens = cfg.max_tokens_per_run;
      spec.timeout = std::chrono::seconds(cfg.run_timeout_s);
      // The card as it is now: an approval in an earlier attempt may have given the block new files.
      auto now = schema();
      Sandbox sandbox(now ? *now : *s, block, Role::Worker);
      sandbox.set_api_access(api_access);
      LeafToolHost host(std::move(sandbox), Role::Worker, *tests, {block});
      {  // the project commands pinned for this block (docs/adr/0068)
        std::vector<std::string> tools;
        for (const auto& sp : core::pins_for(now ? *now : *s, block)) {
          if (!sp.pin.tool.empty()) tools.push_back(sp.pin.tool);
        }
        if (!tools.empty()) host.set_pinned_tools((now ? *now : *s).root, std::move(tools));
      }
      if (prompt_name == "composer" && !cfg.test_command.empty()) host.want_whole_test();
      if (feature_ticket && attempt == 1 && !core::contains(task, "fails after") && !core::contains(task, "fail:")) {
        host.set_prewrite_green(true);
      }
      if (approve_now) host.set_approve_now(approve_now);
      auto res = runner().run(spec, host);
      if (host.approved_in_run()) {
        // A later attempt starts from the card and the access the approval gave.
        context = context_for(Role::Worker, block, focus_task);
        api_access = ApiAccess::Full;
        api_note = files_only ? "--- the card of this block\nchanged and approved in this ticket: bring the files of the block in line with it.\n"
                   : imported ? imported_unfrozen_note
                            : "--- api/ of this block\nunfrozen by a change approved in this ticket: bring it in line with the card "
                              "(add or change exactly what the card names, keep every other declaration), then the impl. Report "
                              "api=changed.\n";
      }
      if (host.api_written()) {
        if (api_access == ApiAccess::ValuesOnly) {
          // Only values changed (the tool refused anything else): the contract holds, so the
          // frozen hash follows the file and check reports no D05.
          if (auto s2 = schema()) {
            auto h = index::block_api_hash(index::collect_code_files(*s2), block);
            if (!h.empty()) (void)index::StateStore(root).freeze_api(block, h);
          }
          out.api_note = "constants tuned or added, declarations unchanged (re-frozen)";
        } else if (api_access == ApiAccess::Imported) {
          // The public part held (the tool refused anything else); a frozen block keeps being frozen
          // with the new text, a block never frozen stays so.
          bool refrozen = false;
          auto st = index::StateStore(root).load();
          if (auto s2 = schema(); s2 && st && st->frozen_api.contains(block)) {
            auto h = index::block_api_hash(index::collect_code_files(*s2), block);
            refrozen = !h.empty() && index::StateStore(root).freeze_api(block, h).has_value();
          }
          out.api_note = b->kind == core::BlockKind::Entry
                             ? std::string("files of the entry block changed (no block builds on its public names)")
                             : std::string("headers changed in their private part, constants or includes; public declarations unchanged") +
                                   (refrozen ? " (re-frozen)" : "");
        } else if (cfg.auto_approve) {
          // auto_approve: the human left approvals to the program, so it also freezes the api it
          // approved, now in line with the card; no command is left for a client to run (ADR 0029).
          bool frozen = false;
          if (auto s2 = schema()) {
            auto h = index::block_api_hash(index::collect_code_files(*s2), block);
            frozen = !h.empty() && index::StateStore(root).freeze_api(block, h).has_value();
          }
          out.api_note = frozen ? "changed to the card and frozen (auto_approve)" : "changed to the card";
        } else {
          out.api_note = "changed to the card; a human freezes it with `karkas approve api " + block + "` (not a step of an agent or client)";
        }
      }
      out.tokens += res.tokens;
      out.cost += res.cost;
      out.attempts = attempt;
      out.tier = tier;
      out.reads.insert(out.reads.end(), res.reads.begin(), res.reads.end());
      if (res.outcome == "cancelled") {
        // Stopped by the user (ADR 0019): no retry, no escalation.
        out.status = "cancelled";
        out.cause = "stopped by the user";
        trail(tid, level_entry(level, "worker",
                               {{"at", block}, {"model", tier}, {"attempt", std::to_string(attempt)}, {"outcome", "cancelled"}}));
        return out;
      }
      std::string status = "failed";
      json rep;
      if (res.terminal_tool == "report") {
        rep = json::parse(res.terminal_input, nullptr, false);
        if (rep.is_object()) {
          status = rep.value("status", "failed");
          out.cause = sget(rep, "cause");
          out.fix = sget(rep, "fix");
          out.files = sget(rep, "files");
          out.tests = sget(rep, "tests");
          out.api = sget(rep, "api");
          out.left = read_left(rep);
          auto prop = normalize_block_proposal(sget(rep, "proposal"), block);
          if (!prop.empty()) {
            auto d = parse_diff(prop);
            if (d) {
              out.proposal.clear();
              for (const auto& l : *d) out.proposal.push_back(std::string(1, l.op) + " " + l.text);
            } else {
              // Keep the reason the proposal was rejected so the caller can tell the human
              // (a worker often sends a unified diff of api/ instead of a KSL card diff).
              out.proposal_error = d.error().message;
            }
          }
        }
      } else {
        out.cause = res.outcome + (res.error.empty() ? "" : ": " + res.error);
      }
      // Tests matter more than words (11.3): "fixed" with failing tests is not fixed. An imported block's
      // files are compiled here; the project's full build and tests run in the ticket (ADR 0028).
      if (status == "fixed" || status == "done") {
        auto sources = imported ? own_sources(*b) : std::vector<std::string>{};
        auto tr = !sources.empty() ? tests->compile_check(sources) : tests->build_and_test({block});
        out.tests_ok = tr && tr->ok;
        out.test_text = tr ? tr->text : tr.error().message;
        // The block is whole and only what was broken before the ticket fails: its part is done (docs/adr/0085).
        if (!out.tests_ok && tr && before.known && block_ok(*tr, block) && regressions(*s, before, *tr).empty()) {
          out.tests_ok = true;
          out.test_text = block + " builds and its tests pass; what still fails was broken before the ticket: " +
                          core::join(tr->broken.empty() ? std::vector<std::string>{"tests of other blocks"} : tr->broken, ", ") + "\n";
        }
        // A project test of no block fails: it may check the behaviour this ticket changes on purpose. No worker
        // may change it, so the behaviour tester looks at it once instead of the worker going up the tiers
        // (bugs.txt 26: T-0003 of ~/.config/hypr, a test that expected the old workspace number).
        if (!out.tests_ok && tr && tr->build_ok && imported && !tid.empty() && !stale_test_asked) {
          if (auto stale = tests_of_no_block(*s, cfg.test_dir, out.test_text); !stale.empty()) {
            stale_test_asked = true;
            say(fmt::format("worker {}: the project's tests {} fail after its change; they belong to no block: the tester looks at them",
                            block, core::join(stale, " ")));
            std::string what = fmt::format(
                "The worker of {} made this change for the ticket:\n{}\nThe task of the block: {}\nAfter it the project's "
                "tests {} fail. They belong to no block, so no worker may change them:\n{}\nRead the tests and the changed "
                "code. If a test checks the old behaviour that this task changes on purpose, update it to the new behaviour "
                "and keep everything else it checks; check behaviour where you can, not the exact text of a source line. "
                "If the change broke what a test checks, leave the test as it is and report failed with the cause. Run "
                "test() and report done when it passes.",
                block, shorten(out.fix.empty() ? out.cause : out.fix, 600), shorten(task, 600), core::join(stale, " "),
                shorten(out.test_text, 1500));
            auto bt = run_behavior_tester(block, tid, what);
            out.tokens += bt.tokens;
            out.cost += bt.cost;
            trail(tid, level_entry(level, "tester", {{"at", block}, {"model", bt.tier}, {"attempt", "1"}, {"outcome", bt.status}}));
            if (bt.status == "cancelled") {
              out.status = "cancelled";
              out.cause = "stopped by the user";
              return out;
            }
            auto tr2 = !sources.empty() ? tests->compile_check(sources) : tests->build_and_test({block});
            out.tests_ok = tr2 && tr2->ok;
            out.test_text = tr2 ? tr2->text : tr2.error().message;
            if (out.tests_ok) {
              out.tests = fmt::format("the project's tests {} checked the old behaviour; the tester updated them ({})",
                                      core::join(stale, " "), shorten(bt.fix.empty() ? bt.cause : bt.fix, 200));
            } else if (!bt.cause.empty()) {
              history += fmt::format("tester of the failing project tests ({}): {}\n", bt.status, shorten(bt.cause, 300));
            }
          }
        }
        if (!out.tests_ok) {
          status = "failed";
          out.cause = "tests fail after the report: " + shorten(out.test_text, 160);
        }
      }
      trail(tid, level_entry(level, "worker",
                             {{"at", block}, {"model", tier}, {"attempt", std::to_string(attempt)}, {"outcome", status}}));
      out.status = status;
      if (status == "fixed" || status == "done" || status == "not_here" || status == "needs_contract_change" ||
          status == "needs_info" || status == "needs_tester") {
        return out;
      }
      ++at_tier;
      history += fmt::format("attempt {} ({}): cause={} fix={} -> {}\n", attempt, tier, shorten(out.cause, 120),
                             shorten(out.fix, 120), shorten(out.test_text.empty() ? res.outcome : out.test_text, 160));
      bool exhausted = res.outcome == "budget" || res.outcome == "max_steps" || res.outcome == "timeout";
      if (exhausted && res.terminal_tool != "report") {  // said in the summary: the files it wrote make the block look finished (ADR 0090)
        out.cause = fmt::format("its run ended on a limit ({}) before its report: look through what it wrote, parts may be missing", res.outcome);
      }
      if (at_tier >= cfg.attempts_before_escalation || exhausted) {
        auto nt = next_tier(cfg, tier);
        if (nt.empty() || cfg.tier(nt) == nullptr) {
          out.status = "escalated";
          return out;
        }
        say(fmt::format("worker {}: escalating {} -> {}", block, tier, nt));
        tier = nt;
        at_tier = 0;
      }
    }
    out.status = "escalated";
    return out;
  }

  // The behaviour test of a finished feature of an imported project (ADR 0029): a tester writes one test
  // in the project's own framework ([test] dir, as [test] guide says) and runs it with the project's test
  // command, which gets the ticket's test files in KK_TEST_FILES. `what`: the ticket and what was done.
  LeafOutcome run_behavior_tester(const std::string& block, const std::string& tid, const std::string& what) {
    LeafOutcome out;
    auto s = schema();
    if (!s) {
      out.status = "failed";
      out.cause = s.error().message;
      return out;
    }
    std::error_code ec;
    const fs::path dir = root / cfg.test_dir;
    fs::create_directories(dir, ec);
    std::string ctx = context_for(Role::Tester, block);
    ctx += fmt::format("--- the project's test folder: {} (write your test there, as a new file)\n", cfg.test_dir);
    std::vector<fs::path> existing;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
      if (e.is_regular_file(ec)) existing.push_back(e.path());
    }
    std::sort(existing.begin(), existing.end());
    for (const auto& f : existing) ctx += "  " + core::rel_str(root, f) + "\n";
    if (!existing.empty()) {
      // The shortest existing test shows the format best.
      auto shortest = *std::min_element(existing.begin(), existing.end(), [](const fs::path& a, const fs::path& b) {
        std::error_code e1;
        return fs::file_size(a, e1) < fs::file_size(b, e1);
      });
      ctx += "--- an existing test: " + core::rel_str(root, shortest) + "\n" + shorten(core::read_file(shortest).value_or(""), 6000) + "\n";
    }
    if (!cfg.test_guide.empty()) {
      ctx += "--- how a test of this project is written (" + cfg.test_guide + ")\n" +
             shorten(core::read_file(root / cfg.test_guide).value_or("(the guide file is missing)"), 12000) + "\n";
    }
    AgentSpec spec;
    spec.role = Role::Tester;
    spec.role_name = "tester";
    spec.block = block;
    spec.ticket = tid;
    spec.tier = tier_for("tester", "cheap", block);
    spec.system_text = prompt("tester_imported", {{"block", block}});
    spec.context_text = ctx;
    spec.task_text = "--- task\n" + what + "\n--- last build/test\n" + last_tests(block);
    spec.max_steps = std::max(cfg.max_steps_tester, cfg.max_steps_worker);  // it reads the code it tests
    spec.max_tokens = cfg.max_tokens_per_run;
    spec.timeout = std::chrono::seconds(cfg.run_timeout_s);
    Sandbox sb(*s, block, Role::Tester);
    sb.allow_write_dir(dir);
    LeafToolHost host(std::move(sb), Role::Tester, *tests, {block});
    auto res = runner().run(spec, host);
    out.tokens = res.tokens;
    out.cost = res.cost;
    out.tier = spec.tier;
    out.attempts = 1;
    if (res.terminal_tool == "report") {
      auto rep = json::parse(res.terminal_input, nullptr, false);
      out.status = rep.is_object() ? rep.value("status", "done") : "done";
      if (rep.is_object()) {
        out.cause = sget(rep, "cause");
        out.fix = sget(rep, "fix");
        out.files = sget(rep, "files");
      }
    } else {
      out.status = res.outcome == "cancelled" ? "cancelled" : "failed";
      out.cause = res.outcome;
    }
    out.test_text = host.last_test_text();
    return out;
  }

  LeafOutcome run_tester(const std::string& block, const std::string& tid, bool integration = false,
                         const std::string& fix_task = "") {
    LeafOutcome out;
    auto s = schema();
    if (!s) {
      out.status = "failed";
      out.cause = s.error().message;
      return out;
    }
    const auto* b = s->find(block);
    if (b == nullptr) {
      out.status = "failed";
      out.cause = "unknown block";
      return out;
    }
    if (b->external()) {
      out.status = "failed";
      out.cause = kImportedNoTester;
      return out;
    }
    if (!integration) (void)code::write_mocks(*s, block);
    // A model pinned for the block, then the role of [roles]; the defaults only when neither
    // is configured (a project on other models never falls back to a hard-coded tier).
    std::string tier = integration ? tier_for("integration_tester", "medium", block)
                                   : tier_for("tester", b->est.value == "L" ? "medium" : "cheap", block);
    AgentSpec spec;
    spec.role = Role::Tester;
    spec.role_name = integration ? "integration_tester" : "tester";
    spec.block = block;
    spec.ticket = tid;
    spec.tier = tier;
    spec.system_text = prompt(integration ? "integration_tester" : "tester", {{"block", block}});
    spec.context_text = context_for(Role::Tester, block);
    spec.task_text = integration ? fmt::format("Write the integration tests of group {} now.", block)
                                 : "Write the contract tests of this leaf now: one TEST_CASE per inv of the card.";
    if (!fix_task.empty()) {
      spec.task_text.clear();
      if (!tid.empty()) {
        if (auto t = tickets.load(tid)) spec.task_text = core::path_view(*t, block) + "\n";
      }
      spec.task_text += "--- task\n" + fix_task + "\n--- last build/test\n" + last_tests(block);
    }
    spec.max_steps = cfg.max_steps_tester;
    spec.max_tokens = cfg.max_tokens_per_run;
    spec.timeout = std::chrono::seconds(cfg.run_timeout_s);
    // A tester with a task of a ticket (correct a test, cover new invariants) starts at its tier and
    // escalates on failure like a worker (ADR 0026): leaf work starts cheap, a hard test goes up.
    const bool may_escalate = !tid.empty() && !fix_task.empty();
    const std::string base_task = spec.task_text;
    std::string history;
    for (int attempt = 1; attempt <= 3; ++attempt) {
      spec.tier = tier;
      spec.attempt = attempt;
      spec.task_text = history.empty() ? base_task : base_task + "\n--- previous attempts (do not repeat them)\n" + history;
      LeafToolHost host(Sandbox(*s, block, Role::Tester), Role::Tester, *tests, {block});
      auto res = runner().run(spec, host);
      out.tokens += res.tokens;
      out.cost += res.cost;
      out.tier = tier;
      out.attempts = attempt;
      out.reads.insert(out.reads.end(), res.reads.begin(), res.reads.end());
      if (res.terminal_tool == "report") {
        auto rep = json::parse(res.terminal_input, nullptr, false);
        out.status = rep.is_object() ? rep.value("status", "done") : "done";
        if (rep.is_object()) {
          out.tests = sget(rep, "tests");
          out.cause = sget(rep, "cause");
          out.fix = sget(rep, "fix");
          out.files = sget(rep, "files");
        }
      } else {
        out.status = res.outcome == "cancelled" ? "cancelled" : "failed";
        out.cause = res.outcome;
      }
      out.test_text = host.last_test_text();
      if (out.status != "failed" || !may_escalate) return out;
      auto nt = next_tier(cfg, tier);
      if (nt.empty() || cfg.tier(nt) == nullptr) return out;
      history += fmt::format("attempt {} ({}): {} -> {}\n", attempt, tier, shorten(out.cause, 200), shorten(out.test_text, 200));
      say(fmt::format("tester {}: escalating {} -> {}", block, tier, nt));
      trail(tid, level_entry(core::trail_level(block), spec.role_name,
                             {{"at", block}, {"model", tier}, {"attempt", std::to_string(attempt)}, {"outcome", "failed"}}));
      tier = nt;
    }
    return out;
  }

  // --- the architect with a request of the human (docs/adr/0072) ----------------------------

  LeafOutcome run_architect(const std::string& block, const std::string& tid) {
    LeafOutcome out;
    out.status = "failed";
    auto s = schema();
    const auto* b = s ? s->find(block) : nullptr;
    if (b == nullptr) {
      out.cause = s ? "unknown block " + block : s.error().message;
      return out;
    }
    const std::string job =
        b->kind == core::BlockKind::Group
            ? fmt::format("change the design inside group {} as the ticket asks: its card, the cards of its children (ids {}.<child>) and "
                          "the api/ headers of its leaves; keep what the ticket does not touch as it is",
                          block, block)
            : fmt::format("change the card and the api/ headers of {} as the ticket asks; keep every other declaration", block);
    AgentSpec spec;
    spec.role = Role::Architect;
    spec.role_name = "architect";
    spec.block = block;
    spec.ticket = tid;
    spec.tier = tier_for("architect", "strong", block);
    spec.system_text = prompt("architect", {{"job", job}, {"target", block}});
    spec.context_text = context_for(Role::Architect, block);
    if (auto t = tickets.load(tid)) spec.task_text = core::path_view(*t, block) + "\n";
    spec.task_text += "Do it now: " + job + ". Keep links consistent with the neighbors shown above.";
    spec.max_steps = cfg.max_steps_architect;
    spec.max_tokens = cfg.max_tokens_per_run * 2;
    spec.timeout = std::chrono::seconds(cfg.run_timeout_s);
    ArchitectToolHost host(root, *idx, block, frozen_set(root));
    auto res = runner().run(spec, host);
    out.tokens = res.tokens;
    out.cost = res.cost;
    out.tier = spec.tier;
    out.attempts = 1;
    out.files = core::join(host.written(), ", ");
    auto in = json::parse(res.terminal_input.empty() ? "{}" : res.terminal_input, nullptr, false);
    if (res.outcome == "cancelled") {
      out.status = "cancelled";
    } else if (res.terminal_tool == "report" && in.is_object()) {
      out.status = sget(in, "status");
      out.fix = sget(in, "summary");
      if (out.fix.empty()) out.fix = sget(in, "fix");
      out.cause = sget(in, "cause");
    } else if (res.terminal_tool == "propose_change" && in.is_object()) {
      out.status = "needs_contract_change";
      out.cause = sget(in, "reason");
      for (const auto& l : core::split(sget(in, "diff"), '\n')) out.proposal.push_back(l);
    } else {
      out.cause = "the architect stopped: " + res.outcome + (res.error.empty() ? "" : " " + res.error);
    }
    return out;
  }

  // --- the architect on cards that exist (docs/adr/0086) --------------------------------------

  // `request`: what to change, one sentence; the errors of the cards and those cards are added to it.
  AgentSpec cards_spec(const core::Schema& s, const std::string& request) {
    AgentSpec spec;
    spec.role = Role::Architect;
    spec.role_name = "architect";
    spec.block = "root";
    spec.tier = tier_for("architect", "strong", "");
    spec.system_text = prompt("architect", {{"job", "change the cards of the project as your task asks"}, {"target", "only a group that has no children"}});
    spec.context_text = context_for(Role::Architect, "");
    spec.task_text = fmt::format(
        "Idea: {}\nThe project has its cards already. {}\nwrite_card replaces a whole card, inside groups too: view it first and send every "
        "line that stays. Write only the cards this needs. A block that goes, and a port of a block whose api/ is frozen, change with "
        "propose_change; it ends the run, so call it last.\n",
        s.project.idea.value, request);
    std::string errors;
    std::set<std::string> ids;
    for (const auto& i : core::check_schema(s)) {
      if (i.severity != 'E') continue;
      errors += i.str() + "\n";
      if (!i.block.empty() && ids.size() < 20) ids.insert(i.block);
    }
    if (!errors.empty()) spec.task_text += "Errors of the cards, correct all of them:\n" + core::truncate_utf8(errors, 6000) + "\n";
    for (const auto& id : ids) {
      const auto* b = s.find(id);  // a card that does not parse is shown as its file reads
      spec.task_text += "--- card of " + id + "\n" + (b != nullptr ? index::card_text_without_comments(*b) : core::read_file(s.block_dir(id) / "block.ksl").value_or(""));
    }
    spec.max_steps = cfg.max_steps_architect;
    spec.max_tokens = cfg.max_tokens_per_run * 2;
    spec.timeout = std::chrono::seconds(cfg.run_timeout_s);
    return spec;
  }

  // The change the architect ended its run with, stored for the human; "" without one.
  std::string proposed_by_architect(const AgentResult& res, const std::string& from) {
    if (res.terminal_tool != "propose_change") return {};
    auto j = json::parse(res.terminal_input, nullptr, false);
    auto d = parse_diff(sget(j, "diff"));
    if (!d) return {};
    auto c = changes.create(from, sget(j, "reason"), *d);
    return c ? c->id : std::string();
  }

  // A ticket found errors in the cards: corrected before its first agent.
  struct Corrected {
    bool cancelled = false;
    std::string files, change, error;
  };
  Corrected correct_cards(const core::Schema& s, const std::string& tid, const std::vector<std::string>& scope) {
    auto spec = cards_spec(s, "No ticket can run until the errors of the cards are corrected. Correct them and keep everything else as it is.");
    spec.ticket = tid;
    ArchitectToolHost host(root, *idx, "", frozen_set(root));
    host.allow_cards(scope);
    host.need_no_errors();
    auto res = runner().run(spec, host);
    Corrected out;
    out.cancelled = res.outcome == "cancelled";
    out.files = core::join(host.written(), ", ");
    out.change = proposed_by_architect(res, "architect " + tid);
    if (res.outcome == "error") out.error = res.error;
    reindex();
    return out;
  }

  // --- the whole project (docs/adr/0085) ------------------------------------------------------

  // What the check of the whole project says about a ticket that wants to end.
  struct Verdict {
    bool checked = false;             // false: the check could not run, `error` says why
    std::string error;
    TestRun run;
    std::vector<std::string> open;    // what has to be fixed before the ticket closes
    std::vector<std::string> before;  // what is wrong but was so before the ticket, or lies outside its scope
    [[nodiscard]] std::vector<std::string> all() const {  // what a session can make better, line by line
      auto out = open;
      out.insert(out.end(), run.errors.begin(), run.errors.end());
      return out;
    }
  };

  // `changed`: the blocks this ticket changed, `api_changed` those whose api/ the repair changed; `build_ticket`: the
  // request is the build itself, so every block counts.
  Verdict judge(const TestRun& run, const Baseline& before, const std::vector<std::string>& scope, const std::set<std::string>& changed,
                const std::set<std::string>& api_changed, bool build_ticket) {
    Verdict v;
    v.checked = true;
    v.run = run;
    auto s = schema();
    if (!s) {
      v.open.push_back(s.error().str());
      return v;
    }
    auto mine = [&](const std::string& block) { return block.empty() || core::in_scope(scope, block); };
    std::set<std::string> said;
    if (!run.build_ok && run.broken.empty()) {
      v.open.push_back("the project does not build: " + shorten(run.build_summary, 600));
      said.insert("");
    }
    for (const auto& b : run.broken) {
      said.insert(b);
      (mine(b) ? v.open : v.before).push_back(b + " does not build" + (mine(b) ? "" : " (outside the scope of the ticket)"));
    }
    std::set<std::string> news;
    for (const auto& r : regressions(*s, before, run)) {
      news.insert(r.text);
      if (!said.contains(r.block)) v.open.push_back(r.text);
    }
    for (const auto& t : run.blocks) {
      for (const auto& f : t.failures) {
        const auto line = t.block + ": " + f + " fails";
        if (!news.contains(line)) v.before.push_back(line + " (not whole before the ticket)");
      }
    }
    if (run.build_ok && !run.ok && run.blocks.empty() && news.empty()) v.before.push_back("the project's tests fail, as before the ticket");
    std::lock_guard lk(mu);
    for (const auto& d : idx->snapshot().drift) {
      if (d.code == "D11" && d.severity == "E") {  // what a page loads in vain: new = this ticket's, wherever the page is (docs/adr/0086)
        const bool fresh = !before.pages.contains(d.block + ": " + d.message);
        if (fresh || (scope.empty() && (build_ticket || changed.contains(d.block)))) {
          v.open.push_back(fmt::format("{}: {} ({}:{})", d.block, d.message, d.file, d.line));
        } else {
          v.before.push_back(fmt::format("{}: {} (as before the ticket)", d.block, d.message));
        }
        continue;
      }
      if (d.block.empty() || !mine(d.block)) continue;
      const bool dead_call = d.code == "D10" && (build_ticket || changed.contains(d.block));
      const bool behind_card = d.code == "D04" && d.severity == "E" && api_changed.contains(d.block);
      if (dead_call || behind_card) v.open.push_back(fmt::format("{} ({}:{})", d.block + ": " + d.message, d.file, d.line));
    }
    return v;
  }

  // What the pages load in vain now: a ticket answers for what it adds to it (docs/adr/0086).
  std::set<std::string> page_faults() {
    std::lock_guard lk(mu);
    std::set<std::string> out;
    for (const auto& d : idx->snapshot().drift) {
      if (d.code == "D11" && d.severity == "E") out.insert(d.block + ": " + d.message);
    }
    return out;
  }

  // The project as files for the repair agent: its blocks, then the text of the files that count, `max` bytes in all.
  std::string repair_context(const core::Schema& s, const Verdict& v, std::size_t max) {
    std::vector<std::string> ids;
    for (const auto& b : s.blocks) {
      if (b.has_code() && !b.external()) ids.push_back(b.id);
    }
    ids = dependency_order(s, std::move(ids));
    const auto files = index::collect_code_files(s);
    std::string out = "idea " + s.project.idea.value + "\n--- blocks (a block comes after the blocks it uses)\n";
    for (const auto& id : ids) {
      const auto* b = s.find(id);
      std::vector<std::string> own;
      for (const auto& f : files) {
        if (f.block == id && f.role != "mock") own.push_back(f.path.substr(std::min(f.path.size(), b->dir.size() + 1)));
      }
      out += fmt::format("{} ({}/, {}): {}; files: {}\n", id, b->dir, b->kind_name(), b->purpose.value, own.empty() ? "none" : core::join(own, " "));
    }
    // The blocks with something to fix and the headers they build on; the cards say what is right.
    std::set<std::string> hurt(v.run.broken.begin(), v.run.broken.end());
    for (const auto& l : v.open) {
      for (const auto& id : ids) {
        if (l.starts_with(id + " ") || l.starts_with(id + ":")) hurt.insert(id);
      }
    }
    std::set<std::string> used = hurt;
    const auto links = s.links();
    for (const auto& id : hurt) {
      if (s.find(id)->kind == core::BlockKind::Entry) {  // it may include every block: those its card names
        for (const auto& l : links) {
          if (l.src_block == id) used.insert(l.dst_block);
        }
      } else {
        for (auto& n : code::allowed_api_blocks(s, id, links)) used.insert(std::move(n));
      }
    }
    out += "--- cards\n";
    for (const auto& id : ids) {
      if (used.contains(id)) out += index::card_text_without_comments(*s.find(id)) + "\n";
    }
    out += "--- files (the text of what the errors are about; read_file for the rest)\n";
    std::size_t budget = max > out.size() ? max - out.size() : 0;
    auto add = [&](const std::string& id, const std::string& role, std::size_t one) {
      for (const auto& f : files) {
        if (f.block != id || f.role != role) continue;
        auto text = core::read_file(s.root / f.path).value_or("");
        if (text.size() > one || text.size() + 200 > budget) {
          out += fmt::format("=== {} ({} bytes; read_file)\n", f.path, text.size());
          continue;
        }
        budget -= text.size() + 200;  // with its line
        out += fmt::format("=== {}\n{}{}", f.path, text, text.ends_with("\n") ? "" : "\n");
      }
    };
    for (const auto& id : ids) {
      if (used.contains(id)) add(id, "api", 12 * 1024);
    }
    for (const auto& id : ids) {
      if (hurt.contains(id)) add(id, "impl", 16 * 1024);
    }
    return out;
  }

  // block -> what the report says it still needs (docs/adr/0086).
  static std::vector<std::pair<std::string, std::string>> read_left(const json& rep) {
    std::vector<std::pair<std::string, std::string>> out;
    if (!rep.contains("left") || !rep["left"].is_array()) return out;
    for (const auto& l : rep["left"]) {
      if (l.is_object() && !sget(l, "block").empty()) out.emplace_back(sget(l, "block"), sget(l, "what"));
    }
    return out;
  }

  // One turn of an MCP client holds all of a session's text (McpTurns: 50,000 characters with the tools and the frame).
  static constexpr std::size_t kTurn = 40 * 1024;

  // A run over several blocks at once, with what it wrote and reported.
  LeafOutcome run_wide(const AgentSpec& spec, LeafToolHost& host, const std::set<std::string>& frozen) {
    LeafOutcome out;
    out.status = "failed";
    out.tier = spec.tier;
    out.attempts = spec.attempt;
    auto res = runner().run(spec, host);
    out.tokens = res.tokens;
    out.cost = res.cost;
    out.reads = res.reads;
    out.files = core::join(std::vector<std::string>(host.written().begin(), host.written().end()), ", ");
    if (auto now = schema(); now && host.api_written()) {
      // As after a worker (ADR 0020, 0029): constants of a frozen api/ keep it frozen; with auto_approve the program
      // freezes the api/ it let the agent change.
      const auto files = index::collect_code_files(*now);
      for (const auto& b : now->blocks) {
        const auto api = b.dir + "/" + now->project.dirs.api + "/";
        if (!b.has_code() || std::none_of(host.written().begin(), host.written().end(), [&](const std::string& f) { return f.starts_with(api); })) continue;
        out.api += (out.api.empty() ? "" : ", ") + b.id;
        if (!frozen.contains(b.id) && !cfg.auto_approve) continue;
        if (auto h = index::block_api_hash(files, b.id); !h.empty()) (void)index::StateStore(root).freeze_api(b.id, h);
      }
    }
    auto in = json::parse(res.terminal_input.empty() ? "{}" : res.terminal_input, nullptr, false);
    if (res.outcome == "cancelled") {
      out.status = "cancelled";
    } else if (res.terminal_tool == "report" && in.is_object()) {
      out.status = sget(in, "status");
      out.cause = sget(in, "cause");
      out.fix = sget(in, "fix");
      out.left = read_left(in);
      if (out.status == "needs_contract_change") {
        for (const auto& l : core::split(normalize_block_proposal(sget(in, "proposal"), ""), '\n')) {
          if (!core::trim(l).empty()) out.proposal.push_back(l);
        }
      }
    } else {
      out.status = "unfinished";  // a limit: what it wrote is in place
      out.cause = res.outcome + (res.error.empty() ? "" : ": " + res.error);
      // No model answered (a quota, no client, a key): a second session would end the same way.
      if (res.outcome == "error" || res.steps == 0) out.status = "unavailable";
    }
    return out;
  }

  // --- a small project in one session (docs/adr/0092) ----------------------------------------

  // The tier of the one agent that takes these blocks (none = all of the project) together; nullopt: every block its own. Together
  // go, outside C/C++, few blocks with not too much code, none with a tool or a person of its own, all with the same model.
  std::optional<std::string> one_session(const core::Schema& s, const std::vector<std::string>& blocks) {
    if (cfg.one_session_blocks <= 0 || !flat(s)) return std::nullopt;
    if (auto team = core::load_team(root); team && team->has_value()) return std::nullopt;
    std::set<std::string> ids, pinned;
    for (const auto& b : s.blocks) {
      if (!b.has_code() || !core::in_scope(blocks, b.id)) continue;
      if (b.external()) return std::nullopt;
      pinned.insert(cfg.pin(b.id, "worker").tier);
      for (const auto& sp : core::pins_for(s, b.id)) {
        if (!sp.pin.tool.empty()) return std::nullopt;
      }
      ids.insert(b.id);
    }
    if (ids.empty() || ids.size() > static_cast<std::size_t>(cfg.one_session_blocks) || pinned.size() > 1) return std::nullopt;
    constexpr std::uintmax_t kMaxCode = 200 * 1024;
    std::uintmax_t code = 0;
    std::error_code ec;
    for (const auto& f : index::collect_code_files(s)) {
      if (ids.contains(f.block) && f.role != "test" && f.role != "mock") code += fs::file_size(root / f.path, ec);
    }
    if (code > kMaxCode) return std::nullopt;
    return pinned.begin()->empty() ? tier_for("builder", tier_for("worker", "medium")) : *pinned.begin();
  }

  // The blocks of `scope` and those around them: cards, then the text of their files, up to `max` bytes.
  std::string builder_context(const core::Schema& s, const std::vector<std::string>& scope, std::size_t max) {
    std::vector<std::string> ids;
    for (const auto& b : s.blocks) {
      if (b.has_code() && !b.external()) ids.push_back(b.id);
    }
    ids = dependency_order(s, std::move(ids));
    std::stable_partition(ids.begin(), ids.end(), [&](const std::string& id) { return !core::is_style_block(s.project, *s.find(id), root); });
    std::set<std::string> shown;
    const auto links = s.links();
    for (const auto& id : ids) {
      if (core::in_scope(scope, id)) shown.insert(id);
    }
    for (const auto& l : links) {  // and what they call or what calls them
      if (core::in_scope(scope, l.src_block)) shown.insert(l.dst_block);
      if (core::in_scope(scope, l.dst_block)) shown.insert(l.src_block);
    }
    std::string out = "idea " + s.project.idea.value + "\n";
    if (auto pins = core::pinned_section("", core::pins_for(s, "")); !pins.empty()) out += pins;
    out += "--- cards (a block comes after the blocks it uses)\n";
    for (const auto& id : ids) {
      if (!shown.contains(id)) continue;
      out += index::card_text_without_comments(*s.find(id));
      if (!core::in_scope(scope, id)) out += "(not yours to change)\n";
      if (auto pins = core::pinned_section(id, core::pins_for(s, id)); !pins.empty() && core::in_scope(scope, id)) out += pins;
      out += "\n";
    }
    out += "--- files\n";
    std::size_t budget = max > out.size() ? max - out.size() : 0;
    const auto files = index::collect_code_files(s);
    for (const bool own : {true, false}) {
      for (const auto& id : ids) {
        if (!shown.contains(id) || core::in_scope(scope, id) != own) continue;
        for (const auto& f : core::flat_block_files(s, *s.find(id))) {
          const auto name = core::rel_str(root, f);
          std::error_code ec;
          const auto size = fs::file_size(f, ec);
          if ((!core::is_code_file(f) && !core::is_page_file(f)) || size + 200 > budget) {
            out += fmt::format("=== {} ({} bytes, use read_file)\n", name, size);
            continue;
          }
          auto text = core::read_file(f).value_or("");
          budget -= std::min<std::size_t>(budget, text.size() + 200);
          out += fmt::format("=== {}\n{}{}", name, text, text.ends_with("\n") ? "" : "\n");
        }
        for (const auto& f : files) {
          if (f.block == id && f.role == "test") out += fmt::format("=== {} (a test, use read_file)\n", f.path);
        }
      }
    }
    return out;
  }

  // One session of the agent that writes a small project, or a few blocks that change together, as a whole.
  LeafOutcome run_builder(const std::string& tid, const std::string& task, const std::vector<std::string>& scope, const std::string& tier, int attempt,
                          const std::string& history, bool new_program, const LeafToolHost::ApproveNow& approve_now) {
    auto s = schema();
    if (!s) {
      LeafOutcome out;
      out.status = "failed";
      out.cause = s.error().str();
      return out;
    }
    AgentSpec spec;
    spec.role = Role::Worker;
    spec.role_name = "builder";
    spec.block = "root";
    spec.ticket = tid;
    spec.tier = tier;
    spec.attempt = attempt;
    spec.system_text = prompt("builder", {});
    if (!tid.empty()) {
      if (auto t = tickets.load(tid)) spec.task_text += core::path_view(*t, "root") + "\n";
    }
    spec.task_text += "--- task\n" + task + "\n";
    if (!scope.empty()) spec.task_text += fmt::format("Only files of these blocks may change: {}.\n", core::join(scope, ", "));
    spec.task_text += "--- last build/test\n" + last_tests("");
    if (!history.empty()) spec.task_text += "--- earlier sessions of this work (their files are in place; go on from there)\n" + history;
    const auto said = spec.system_text.size() + spec.task_text.size();
    const std::size_t room = cfg.mcp() ? kTurn : 240 * 1024;
    spec.context_text = builder_context(*s, scope, said + 8 * 1024 < room ? room - said : 8 * 1024);
    spec.max_steps = cfg.max_steps_repair;
    spec.max_tokens = cfg.max_tokens_per_run * 6;  // all blocks in one run instead of a run per block
    spec.timeout = std::chrono::seconds(cfg.run_timeout_s);
    const auto frozen = frozen_set(root);
    LeafToolHost host(Sandbox::project_wide(*s, scope, {}, frozen, cfg.auto_approve), Role::Worker, *tests, {});
    if (approve_now) host.set_approve_now(approve_now);
    if (new_program && !cfg.test_command.empty()) host.want_whole_test();
    return run_wide(spec, host, frozen);
  }

  // --- the designer (docs/adr/0093) ------------------------------------------------------------

  struct DesignLook {
    std::string status;  // ok | defects | unseen | failed | nothing | cancelled
    std::string summary, cause, tier;
    std::vector<DesignDefect> defects;
    metrics::Tokens tokens;
    double cost = 0;
    int shots = 0;
  };
  static constexpr int kDesignFixes = 2;  // fixes of what the designer found, each followed by another look

  [[nodiscard]] fs::path design_dir(const std::string& tid) const { return root / ".karkas" / "design" / (tid.empty() ? "implement" : tid); }

  // One look of the designer at the program: screenshots, and what the picture lacks.
  DesignLook run_designer(const std::string& tid, const std::string& request, int look, const std::string& history) {
    DesignLook out;
    out.status = "failed";
    auto s = schema();
    if (!s) {
      out.cause = s.error().message;
      return out;
    }
    auto target = shot_target(*s, cfg);
    if (!target.ok()) {
      out.status = "nothing";
      out.cause = target.why_none;
      return out;
    }
    out.tier = tier_for("designer", "medium");
    if (const auto* t = cfg.tier(out.tier); t != nullptr && t->provider == "karkas_ai") {
      out.status = "unseen";
      out.cause = fmt::format("the model of tier {} answers through Karkas Hub, which carries no pictures", out.tier);
      return out;
    }
    const auto dir = design_dir(tid);
    std::error_code ec;
    if (look == 1) fs::remove_all(dir, ec);  // the screenshots of an earlier run of the ticket are old
    fs::create_directories(dir, ec);
    std::string ctx = "idea " + s->project.idea.value + "\n--- the blocks with code (their files from the project root)\n";
    std::map<std::string, std::vector<std::string>> files;
    for (const auto& f : index::collect_code_files(*s)) {
      if (f.role != "test" && f.role != "mock") files[f.block].push_back(f.path);
    }
    for (const auto& b : s->blocks) {
      if (!b.has_code()) continue;
      ctx += fmt::format("{}: {}\n", b.id, b.purpose.value);
      if (auto it = files.find(b.id); it != files.end()) ctx += "  files: " + core::join(it->second, ", ") + "\n";
    }
    AgentSpec spec;
    spec.role = Role::Designer;
    spec.role_name = "designer";
    spec.block = "root";
    spec.ticket = tid;
    spec.tier = out.tier;
    spec.attempt = look;
    spec.system_text = prompt("designer", {});
    spec.context_text = ctx;
    spec.task_text = "--- what was asked\n" + request + "\n--- what you look at\n" + target.shown + "\n";
    if (look > 1) spec.task_text += fmt::format("--- look {}: since your last look\n{}", look, history);
    spec.max_steps = cfg.max_steps_designer;
    spec.max_tokens = cfg.max_tokens_per_run;
    spec.timeout = std::chrono::seconds(cfg.run_timeout_s);
    DesignToolHost host(*s, std::move(target), dir, fmt::format("{}-", look));
    auto res = runner().run(spec, host);
    out.tokens = res.tokens;
    out.cost = res.cost;
    out.shots = static_cast<int>(host.shots().size());
    if (res.outcome == "cancelled") {
      out.status = "cancelled";
    } else if (const auto& rep = host.report()) {
      out.status = rep->status;
      out.summary = rep->summary;
      out.defects = rep->defects;
      if (rep->status == "failed") out.cause = rep->summary;
    } else {
      out.cause = res.error.empty() ? "the designer ended without a report (" + res.outcome + ")" : res.error;
    }
    return out;
  }

  // What the designer found goes to the code: the builder of a small project, else the worker of each block.
  LeafOutcome fix_design(const std::string& tid, const std::vector<DesignDefect>& defects, const std::vector<std::string>& limit, int look,
                         const LeafToolHost::ApproveNow& approve_now) {
    LeafOutcome out;
    out.status = "done";
    auto s = schema();
    if (!s) {
      out.status = "failed";
      out.cause = s.error().message;
      return out;
    }
    std::vector<std::string> blocks;
    std::map<std::string, std::string> of_block;
    std::string all;
    for (const auto& d : defects) {
      if (!limit.empty() && !core::in_scope(limit, d.block)) continue;  // the human kept the ticket to other blocks
      const auto line = fmt::format("- {}: {}{}\n", d.block, d.what, d.shot.empty() ? "" : " (seen on " + d.shot + ")");
      if (!of_block.contains(d.block)) blocks.push_back(d.block);
      of_block[d.block] += line;
      all += line;
    }
    if (blocks.empty()) {
      out.status = "failed";
      out.cause = "every defect lies outside the blocks the ticket is limited to";
      return out;
    }
    const std::string head = fmt::format(
        "The designer looked at screenshots of the finished program (look {}) and found these defects of its picture. Correct them in "
        "the code (layout, sizes, colours, text, what is drawn); keep what the program does, and its tests passing.\n",
        look);
    auto add = [&](const LeafOutcome& lo, const std::string& who) {
      out.tokens += lo.tokens;
      out.cost += lo.cost;
      if (!lo.files.empty()) out.files += (out.files.empty() ? "" : ", ") + lo.files;
      const std::string said = lo.fix.empty() ? lo.cause : lo.fix;
      if (!said.empty()) out.fix += (out.fix.empty() ? "" : "; ") + who + ": " + said;
      if (lo.status != "done" && lo.status != "fixed" && (out.status == "done" || lo.status == "cancelled")) {
        out.status = lo.status;
        out.cause = who + ": " + lo.cause;
      }
    };
    if (const auto tier = one_session(*s, blocks)) {
      auto lo = run_builder(tid, head + all, blocks, *tier, look, "", false, approve_now);
      trail(tid, level_entry(0, "builder", {{"at", "root"}, {"model", *tier}, {"attempt", std::to_string(look)}, {"outcome", lo.status}}));
      add(lo, "builder");
      return out;
    }
    for (const auto& b : blocks) {
      if (core::cancel_requested()) {
        out.status = "cancelled";
        break;
      }
      auto lo = run_worker(b, tid, head + of_block[b], "S", "worker", "", approve_now);
      add(lo, b);
      if (lo.status == "cancelled") break;
    }
    return out;
  }

  struct DesignRounds {
    std::vector<core::ResultLine> lines;  // "designer: ..." notes, the fixes and their files
    metrics::Tokens tokens;
    double cost = 0;
    bool cancelled = false;
    bool fixed = false;  // a fix changed files: the project is checked again
    std::string broken;  // after a fix the project is not whole: what keeps it
  };

  // The designer at the end of implement (docs/adr/0093): the rounds as text lines; `check` as for design_rounds.
  std::string design_after_implement(const std::string& idea, const std::function<std::string()>& check, std::string* broken) {
    if (!cfg.designer_on || core::cancel_requested()) return {};
    auto d = design_rounds("", "Write the program of the idea: " + idea, {}, check, {});
    std::string out;
    for (const auto& l : d.lines) out += (l.key == "note" ? std::string() : l.key + " ") + l.text + "\n";
    if (d.cost > 0) out += fmt::format("designer and its fixes: ${:.4f}\n", d.cost);
    if (broken != nullptr) *broken = d.broken;
    return out;
  }

  // The designer looks; what it finds is fixed and it looks again, at most kDesignFixes times. `check` says after a fix what
  // keeps the project from being whole ("" = it is), which ends the rounds.
  DesignRounds design_rounds(const std::string& tid, const std::string& request, const std::vector<std::string>& limit,
                             const std::function<std::string()>& check, const LeafToolHost::ApproveNow& approve_now) {
    DesignRounds r;
    auto note_line = [&](const std::string& text) { r.lines.push_back({"note", "designer: " + text, {}, 0}); };
    const std::string who = tid.empty() ? "implement" : tid;
    std::string history;
    for (int look = 1;; ++look) {
      if (core::cancel_requested()) {
        r.cancelled = true;
        return r;
      }
      say(fmt::format("{}: the designer looks at the program{}", who, look > 1 ? " again" : ""));
      auto d = run_designer(tid, request, look, history);
      r.tokens += d.tokens;
      r.cost += d.cost;
      if (d.status == "cancelled") {
        r.cancelled = true;
        return r;
      }
      if (d.status == "nothing") {
        note_line("nothing to look at: " + d.cause);
        return r;
      }
      trail(tid, level_entry(0, "designer", {{"at", "root"}, {"model", d.tier}, {"attempt", std::to_string(look)}, {"outcome", d.status}}));
      const std::string shots = d.shots > 0 ? fmt::format(" ({} screenshot(s) in {})", d.shots, core::rel_str(root, design_dir(tid))) : "";
      if (d.status == "unseen") {
        note_line("the model did not see the screenshots: " + shorten(d.cause.empty() ? d.summary : d.cause, 300));
        return r;
      }
      if (d.status == "ok") {
        note_line(fmt::format("the picture is in order{}: {}{}", look > 1 ? fmt::format(" after {} fix(es)", look - 1) : "",
                              shorten(d.summary, 400), shots));
        return r;
      }
      if (d.status != "defects") {
        note_line("could not look: " + shorten(d.cause, 400));
        return r;
      }
      std::string list;
      for (const auto& x : d.defects) list += fmt::format("{}{}: {}", list.empty() ? "" : "; ", x.block, x.what);
      if (look > kDesignFixes) {
        note_line(fmt::format("left after {} fixes: {}{}", kDesignFixes, shorten(list, 1200), shots));
        return r;
      }
      say(fmt::format("{}: the designer found {} defect(s), they go to the code", who, d.defects.size()));
      auto f = fix_design(tid, d.defects, limit, look, approve_now);
      r.tokens += f.tokens;
      r.cost += f.cost;
      if (f.status == "cancelled") {
        r.cancelled = true;
        return r;
      }
      if (f.files.empty()) {
        note_line(fmt::format("found{}: {}; not fixed: {}", shots, shorten(list, 800), shorten(f.cause.empty() ? f.fix : f.cause, 300)));
        return r;
      }
      r.fixed = true;
      r.lines.push_back({"fix", fmt::format("design (look {}): {}", look, shorten(f.fix.empty() ? list : f.fix, 600)), {}, 0});
      r.lines.push_back({"files", "design: " + f.files, {}, 0});
      history += fmt::format("look {} found: {}\nthen changed: {} ({})\n", look, list, f.files, shorten(f.fix, 400));
      if (auto broken = check ? check() : std::string(); !broken.empty()) {
        note_line("after the fix of the picture the project is not whole: " + shorten(broken, 400));
        r.broken = std::move(broken);
        return r;
      }
    }
  }

  // One session of the agent that works on every block at once. `missing`: headers the program could not write.
  LeafOutcome run_repair(const std::string& tid, const Verdict& v, const std::vector<std::string>& scope, const std::string& tier, int attempt,
                         const std::string& why, const std::vector<std::string>& missing, const std::string& history,
                         const LeafToolHost::ApproveNow& approve_now) {
    LeafOutcome out;
    out.status = "failed";
    out.tier = tier;
    out.attempts = attempt;
    auto s = schema();
    if (!s) {
      out.cause = s.error().str();
      return out;
    }
    const auto& dirs = s->project.dirs;
    // Tests of the testers are theirs, but one that does not compile holds the whole build.
    std::set<std::string> broken_tests;
    for (const auto& line : v.run.errors) {
      auto file = line.substr(0, line.find(':'));
      std::error_code ec;
      if (!core::contains("/" + file, "/" + dirs.tests + "/") || !fs::is_regular_file(root / file, ec)) continue;
      const auto owner = std::find_if(s->blocks.begin(), s->blocks.end(), [&](const core::Block& b) { return b.has_code() && file.starts_with(b.dir + "/"); });
      if (scope.empty() || (owner != s->blocks.end() && core::in_scope(scope, owner->id))) broken_tests.insert(file);
    }
    const auto frozen = frozen_set(root);
    AgentSpec spec;
    spec.role = Role::Worker;
    spec.role_name = "repair";
    spec.block = "root";
    spec.ticket = tid;
    spec.tier = tier;
    spec.attempt = attempt;
    const bool files_only = flat(*s);
    spec.system_text = prompt("repair", {{"path_example", files_only ? "blocks/gallery/gallery.js" : "blocks/physics/impl/physics.cpp"},
                                         {"layout_rule", files_only
          ? "the files of a block lie\n  right in its folder, the fn lines of its card are their public functions, and every other block calls these and nothing\n"
            "  else of it. Where two blocks disagree, the card says who is right. A copy of another block's function goes away: call it."
          : "api/<name>.hpp declares the fn lines of its card,\n  impl/ defines them, every other block includes that header by its file name "
            "and calls the block through it. Where two\n  blocks disagree, the card says who is right. A declaration repeated by hand in "
            "another block, a \"__has_include\" guess or a\n  copy of a type goes away: include the header."},
                                         {"api_rule", files_only ? std::string() : "- api/ of a block: " + std::string(cfg.auto_approve || frozen.empty()
                                                          ? "it declares the fn lines of its card, in the types the code uses; bring it in line with the card."
                                                          : "a missing header is yours to create from the card; a frozen one (" +
                                                                core::join(std::vector<std::string>(frozen.begin(), frozen.end()), ", ") +
                                                                ") keeps its declarations, only values of constants change and new constexpr constants come.") + "\n"}});
    std::string task;
    if (auto t = tickets.load(tid)) task += core::path_view(*t, "root") + "\n";
    task += "--- why you are asked\n" + why + "\n--- what is wrong\n" + core::join(v.open, "\n") + "\n";
    if (!v.run.errors.empty()) task += "--- errors of the build by block\n" + errors_by_block(*s, v.run, 48);
    if (!missing.empty()) task += "--- headers that are missing and that the program could not write from the card\n" + core::join(missing, "\n") + "\n";
    if (!scope.empty()) task += fmt::format("The human limited this ticket to {}: only files of these blocks may change.\n", core::join(scope, ", "));
    if (!history.empty()) task += "--- earlier sessions of this repair (their files are in place)\n" + history;
    spec.task_text = task;
    const auto said = spec.system_text.size() + task.size();
    spec.context_text = repair_context(*s, v, said + 8 * 1024 < kTurn ? kTurn - said : 8 * 1024);
    spec.max_steps = cfg.max_steps_repair;
    spec.max_tokens = cfg.max_tokens_per_run * 3;  // several blocks in one run instead of a run per block
    spec.timeout = std::chrono::seconds(cfg.run_timeout_s);
    LeafToolHost host(Sandbox::project_wide(*s, scope, {broken_tests.begin(), broken_tests.end()}, frozen, cfg.auto_approve), Role::Worker, *tests, {});
    if (approve_now) host.set_approve_now(approve_now);
    out = run_wide(spec, host, frozen);
    if (out.status == "unfinished") out.status = "failed";
    return out;
  }

  // --- ask (10.5) -------------------------------------------------------------------------

  // The code of a block that fits [limits] ask_code_bytes, without its tests; "" when it does not (docs/adr/0088).
  std::string small_code(const core::Schema& s, const core::Block& b) const {
    if (cfg.ask_code_bytes <= 0 || !b.has_code()) return {};
    std::string out;
    for (const auto& f : index::collect_code_files(s)) {
      if (f.block != b.id || f.role == "test" || f.role == "mock") continue;
      auto text = core::read_file(root / f.path);
      if (!text) return {};
      out += "=== " + f.path + "\n" + *text + (text->ends_with('\n') ? "" : "\n");
      if (out.size() > static_cast<std::size_t>(cfg.ask_code_bytes)) return {};
    }
    return out;
  }

  std::string ask(const std::string& block, const std::string& question, const std::string& tid) {
    auto s = schema();
    if (!s) return s.error().message;
    const auto* b = s->find(block);
    if (b == nullptr) return "unknown block " + block;
    // Reading a small block costs less than a session of its agent: 27 of the 77 sessions of the first site were asks.
    if (auto code = small_code(*s, *b); !code.empty()) {
      core::TrailEntry e;
      e.type = core::TrailEntry::Type::Answer;
      e.attrs = {{"at", block}};
      e.text = fmt::format("the program showed its code ({} bytes)", code.size());
      trail(tid, e);
      return fmt::format("{} is small, here is its code; find the answer in it and do not ask {} again:\n{}", block, block, code);
    }
    AgentSpec spec;
    spec.role = b->has_code() ? Role::Worker : Role::Navigator;
    spec.role_name = "ask";
    spec.block = block;
    spec.ticket = tid;
    spec.tier = tier_for("ask", "cheap", block);
    spec.system_text = prompt("asked", {{"block", block}});
    spec.context_text = context_for(b->has_code() ? Role::Worker : Role::Navigator, block);
    spec.task_text = "Question: " + question;
    spec.max_steps = 6;  // read a file or two, then answer; 4 ran out before the answer (T-0004)
    spec.max_tokens = cfg.max_tokens_per_run;
    spec.timeout = std::chrono::seconds(300);
    AskToolHost host(*idx, *s, block);
    auto res = runner().run(spec, host);
    std::string answer;
    if (res.terminal_tool == "answer") {
      auto j = json::parse(res.terminal_input, nullptr, false);
      if (j.is_object()) answer = sget(j, "text");
    }
    if (answer.empty()) answer = res.final_text.empty() ? "no answer (" + res.outcome + ")" : res.final_text;
    // At most ~80 tokens (10.5), cut on a code point and a word boundary, never mid-word.
    if (core::estimate_tokens(answer) > 80) {
      std::size_t keep = answer.size();
      while (keep > 20 && core::estimate_tokens(std::string_view(answer).substr(0, keep)) > 78) keep = keep * 9 / 10;
      auto cut = core::truncate_utf8(answer, keep);
      if (auto sp = cut.find_last_of(" \n"); sp != std::string::npos && sp > cut.size() / 2) cut.resize(sp);
      answer = cut + "...";
    }
    core::TrailEntry e;
    e.type = core::TrailEntry::Type::Answer;
    e.attrs = {{"at", block}};
    e.text = shorten(answer, 400);
    trail(tid, e);
    return answer;
  }

  // The assistant of a notes project (docs/adr/0039): one run, read-only tools and proposed edits.
  kk::Result<std::string> notes(const std::string& request, const std::string& scope) {
    auto s = schema();
    if (!s) return std::unexpected(s.error());
    if (!core::is_notes_project(s->project)) return kk::fail("notes", "not a notes project (project.ksl: lang notes)");
    if (core::trim(request).empty()) return kk::fail("notes", "an empty request");
    const auto about = core::scope_blocks(scope);
    for (const auto& id : about) {
      if (s->find(id) == nullptr) return kk::fail("notes", "no note or topic " + id);
    }
    AgentSpec spec;
    spec.role = Role::Worker;
    spec.role_name = "notes";
    spec.block = about.empty() ? std::string() : about.front();
    spec.tier = tier_for("notes", "medium", spec.block);
    spec.system_text = prompt("notes", {});
    spec.context_text = notes_overview(*s, "");
    std::string task = "Request of the human: " + std::string(core::trim(request)) + "\n";
    if (about.size() > 1) task += "The human selected these notes and topics: change only them and the notes inside them.\n";
    for (const auto& id : about) {
      const auto* b = s->find(id);
      task += fmt::format("The request is about the {} {} \"{}\"{}.\n", b->kind == core::BlockKind::Group ? "topic" : "note", b->id,
                          b->purpose.value, b->kind == core::BlockKind::Group ? "" : " (read_note shows its text)");
    }
    spec.task_text = task;
    spec.max_steps = std::max(cfg.max_steps_worker, 12);
    spec.max_tokens = cfg.max_tokens_per_run;
    spec.timeout = std::chrono::seconds(cfg.run_timeout_s);
    say(fmt::format("notes assistant ({}): {}", spec.tier, shorten(std::string(core::trim(request)), 80)));
    NotesToolHost host(*s, scope);
    auto res = runner().run(spec, host);
    if (res.outcome == "cancelled") return kk::fail("cancelled", "stopped: the proposal was not made");
    if (res.outcome == "error" && host.edits().empty()) return kk::fail("notes", "the assistant failed: " + res.error);
    std::string out;
    std::string answer = host.answer().empty() ? res.final_text : host.answer();
    if (!answer.empty()) out += std::string(core::trim(answer)) + "\n";
    if (!res.terminal()) out += fmt::format("(the assistant stopped: {}{})\n", res.outcome, res.error.empty() ? "" : ", " + res.error);
    if (!host.edits().empty()) {
      NotesProposal p;
      p.request = std::string(core::trim(request));
      p.scope = scope;
      p.summary = host.summary().empty() ? fmt::format("{} edits", host.edits().size()) : host.summary();
      p.edits = host.edits();
      auto made = NotesProposalStore(root).create(std::move(p));
      if (!made) return std::unexpected(made.error());
      std::vector<std::string> what;
      for (const auto& e : made->edits) what.push_back((e.kind == "write" ? "~ " : "+ ") + e.id);
      out += fmt::format("proposal {}: {} ({})\n", made->id, made->summary, core::join(what, ", "));
      if (cfg.auto_approve) {
        auto r = approve_notes_proposal(root, made->id);
        out += r ? "auto: " + *r : "auto: not applied: " + r.error().message + "\n";
        reindex();
      } else {
        out += fmt::format("next: karkas proposal show {0}   karkas proposal approve {0}   karkas proposal reject {0}\n", made->id);
      }
    }
    out += fmt::format("cost ${:.4f} · {} steps · {}\n", res.cost, res.steps, res.model);
    return out;
  }

  SchemaCallbacks callbacks(const std::string& tid, const std::map<std::string, std::string>* answered = nullptr) {
    SchemaCallbacks cb;
    cb.ask = [this, tid](const std::string& b, const std::string& q) { return ask(b, q, tid); };
    cb.run_tests = [this](const std::string& b) {
      auto r = tests->build_and_test({b});
      return r ? r->text : r.error().message;
    };
    cb.check_change = [this](const std::string& diff) -> std::string {
      auto ok = check_proposal(root, diff);
      return ok ? std::string() : ok.error().message;
    };
    if (answered != nullptr) {
      cb.excluded = [answered](const std::string& b) -> std::string {
        for (const auto& [blk, why] : *answered) {
          if (core::Schema::is_under(blk, b)) return blk == b ? why : blk + " " + why;
        }
        return {};
      };
    }
    return cb;
  }
};

// =========================================================================================

kk::Result<std::unique_ptr<Engine>> Engine::create(fs::path root, core::Config cfg, EngineOptions opts) {
  std::unique_ptr<Engine> e(new Engine(std::move(root), std::move(cfg), std::move(opts)));
  auto idx = index::Index::open(e->root_);
  if (!idx) return std::unexpected(idx.error());
  e->impl_->idx = std::move(*idx);
  e->impl_->reindex();
  return e;
}

Engine::Engine(fs::path root, core::Config cfg, EngineOptions opts) : root_(core::normalize(root)), cfg_(std::move(cfg)) {
  impl_ = std::make_unique<Impl>(root_, cfg_, std::move(opts));
  auto& m = *impl_;
  if (m.opts.analyzer != nullptr) {
    m.analyzer = m.opts.analyzer;
  } else {
    m.own_analyzer = std::make_unique<code::CppAnalyzer>();
    m.analyzer = m.own_analyzer.get();
  }
  if (m.opts.tests != nullptr) {
    m.tests = m.opts.tests;
  } else {
    m.own_tests = std::make_unique<TestService>(root_, cfg_);
    m.tests = m.own_tests.get();
  }
  if (m.opts.providers) {
    m.providers = m.opts.providers;
  } else {
    m.http = llm::make_transport_from_env();
    m.providers = [this](const std::string& tier) -> kk::Result<std::unique_ptr<llm::IProvider>> {
      const auto* t = cfg_.tier(tier);
      // Mode "mcp" (ADR 0024) or a per-tier MCP entry (provider = "mcp", ADR 0055): every turn goes
      // to the MCP client, allowing API and MCP tiers to be mixed across levels/blocks/roles.
      if (cfg_.mcp() || (t != nullptr && t->is_mcp())) {
        return std::unique_ptr<llm::IProvider>(std::make_unique<llm::McpBridgeProvider>(root_ / ".karkas" / "mcp", cfg_.mcp_wait_s));
      }
      if (t == nullptr) return kk::fail("config", fmt::format("no [models.{}] in karkas.toml", tier));
      return llm::make_provider(*t, cfg_, *impl_->http);
    };
  }
  // Karkas serves its agents' turns itself, without a client session (ADR 0029, ADR 0055). Where no client starts by
  // itself, the clients of the project start once the user allows it for the turns that wait (ADR 0075, 0076).
  if (cfg_.has_mcp_tier() && !m.opts.providers) {
    llm::DiscoverOptions d = m.opts.discover ? *m.opts.discover : llm::DiscoverOptions{};
    d.project_root = root_;
    // A client whose config names a karkas that is not there runs without its tools and ends without a word: Karkas's own
    // entries for this project get the path of this one first (ADR 0084).
    for (const auto& r : llm::repair_mcp_entries(root_, d)) {
      const auto name = llm::mcp_client_name(r.client);
      if (r.error.empty()) {
        spdlog::warn("launch: {} could not start Karkas (\"{}\" in {} is not there): the entry names {} now", name, r.was,
                     r.config_file.string(), r.now);
      } else {
        spdlog::warn("launch: {} cannot start Karkas (\"{}\" in {} is not there) and the entry was not changed: {}", name, r.was,
                     r.config_file.string(), r.error);
      }
    }
    auto launch = cfg_;
    launch.mcp_launch = llm::resolve_launch(cfg_, d);
    const bool ask = launch.mcp_launch.empty();
    if (ask) launch.mcp_launch = "auto";
    std::optional<std::vector<std::string>> ready;
    if (launch.mcp_launch == "auto") ready = llm::launch_clients(launch, d);
    m.launcher = std::make_unique<RunLauncher>(root_, std::move(launch), ask, std::move(ready));
    m.launcher->start();
  }
}

Engine::~Engine() = default;

index::Index& Engine::index() { return *impl_->idx; }

std::string Engine::context_for(Role role, const std::string& block, const std::string& task) {
  return impl_->context_for(role, block, task);
}

LeafOutcome Engine::run_tester(const std::string& block, const std::string& ticket) { return impl_->run_tester(block, ticket); }

LeafOutcome Engine::run_worker(const std::string& block, const std::string& ticket, const std::string& task,
                               const std::string& difficulty) {
  auto r = impl_->run_worker(block, ticket, task, difficulty);
  impl_->reindex();
  return r;
}

kk::Result<TestRun> Engine::test(const std::string& block) {
  std::vector<std::string> labels;
  if (!block.empty() && block != "all") labels.push_back(block);
  auto r = impl_->tests->build_and_test(labels);
  impl_->reindex();
  return r;
}

kk::Result<std::string> Engine::ask(const std::string& block, const std::string& question, const std::string& ticket) {
  return impl_->ask(block, question, ticket);
}

// --- 13.1 -----------------------------------------------------------------------------------

namespace {

std::string issues_text(const std::vector<core::Issue>& issues) {
  std::string out;
  for (const auto& i : issues) out += i.str() + "\n";
  return out;
}

// Errors that are mistakes: a group whose children are not designed yet is none.
bool card_errors(const std::vector<core::Issue>& issues) {
  return std::any_of(issues.begin(), issues.end(), [](const core::Issue& i) { return i.severity == 'E' && !is_empty_group(i); });
}

// The way out of every message about them (docs/adr/0086); karkas-gui has no terminal, its chat takes the command.
constexpr const char* kCorrectCards =
    "Correct the cards, or let the architect do it: karkas design \"correct the errors of the cards\" (in the chat of karkas-gui: /design ...)\n";
}  // namespace

namespace {

// What the architect is told about the human's prototype (docs/adr/0035).
std::string prototype_rules(const Sketch& s) {
  return "\n\nThe human drew a PROTOTYPE of this level (below). Build the schema from the idea AND the prototype. Keep its "
         "blocks (the same ids; a block may become a group, get a better purpose, kind or more ports), the functions and ports "
         "drawn under a block (the same direction and name, on that block or a block inside it; the type may be refined) and "
         "its dependencies (each 'dep a -> b' stays a link between a and b, or between blocks inside them, through the "
         "function or port it names; a dependency of a group expanded later is kept by its expansion). Develop the rest "
         "freely: shared types, the entry, ports, blocks the idea needs. A renamed block goes into report.map "
         "('prototype_id -> block_id'); a block, function or dependency of the prototype that is wrong for the idea is left out "
         "only with its reason in report.deviations, naming it. If the prototype is really bad in a critical "
         "place (a cycle of dependencies, a block with two jobs, a piece the idea cannot work without), write the cards as "
         "drawn and, after all cards are written, offer your variant of only those places with propose_alternative (title, "
         "reason, a KSL diff over your cards): the human chooses. Not a new design.\n" +
         sketch_text(s);
}

// The links the prototype asks of a group about to be expanded: kept by its children.
std::string prototype_hints(const fs::path& root, const core::Schema& schema, const std::string& group) {
  auto sk = load_sketch(root);
  if (!sk || sk->empty() || sk->sent.empty()) return {};
  auto check = check_sketch(*sk, shape_of(schema));
  std::vector<std::string> deps;
  for (std::size_t i = 0; i < sk->links.size() && i < check.links.size(); ++i) {
    if (check.links[i] == 1) continue;
    auto end = [&](const std::string& e) {
      auto it = check.found.find(e);
      return it != check.found.end() ? it->second : e;
    };
    auto a = end(sk->links[i].from);
    auto b = end(sk->links[i].to);
    if (a == group || b == group) deps.push_back(fmt::format("{} -> {}", a, b) + (sk->links[i].note.empty() ? "" : " (" + sk->links[i].note + ")"));
  }
  if (deps.empty()) return {};
  return "\nThe human's prototype also asks for these dependencies of " + group +
         "; keep each as a link between a child of it and the other block (or a block inside that): " + core::join(deps, "; ") + ".";
}

// The prototype after the architect: what is kept, renamed, left out, and the variants offered.
std::string prototype_summary(const fs::path& root, Sketch s, const core::Schema& schema, const ArchitectToolHost& host,
                              const std::string& sent) {
  // The file as it is now (the user may have moved the ghosts in karkas-gui while the architect worked).
  if (auto now = load_sketch(root); now && !now->empty() && now->scope == s.scope) s = *now;
  for (const auto& [k, v] : host.sketch_map()) s.map[k] = v;
  s.sent = sent;
  s.sent_at = core::unix_now();
  (void)save_sketch(root, s);
  auto c = check_sketch(s, shape_of(schema));
  auto pending = std::count(c.links.begin(), c.links.end(), -1);
  std::string out = fmt::format("prototype: {}/{} blocks kept, {}/{} dependencies kept{}\n", c.kept_blocks(), s.blocks.size(), c.kept_links(),
                                s.links.size(), pending > 0 ? fmt::format(", {} come with the expansion of their groups", pending) : "");
  for (const auto& [k, v] : s.map) out += fmt::format("renamed: {} -> {}\n", k, v);
  if (!host.deviations().empty()) out += "deviations: " + host.deviations() + "\n";
  for (const auto& g : c.gaps) out += "not kept: " + g + "\n";
  for (const auto& a : host.alternatives()) {
    auto id = a.substr(0, a.find(' '));
    out += fmt::format("alternative {} — approve it (karkas approve {}) or reject it (karkas change reject {})\n", a, id, id);
  }
  return out;
}

}  // namespace

kk::Result<std::string> Engine::design(const std::string& idea_in, const Sketch* sketch) {
  auto& m = *impl_;
  auto s = m.schema();
  if (!s) return std::unexpected(s.error());
  std::string idea = idea_in.empty() && sketch != nullptr ? sketch->idea : idea_in;
  // A project that has its idea and cards keeps the idea: the text is what to change (docs/adr/0086). Without a text the
  // errors of its cards are the request.
  std::string request;
  if (!s->blocks.empty() && !idea.empty() && !s->project.idea.value.empty() && s->project.idea.value != idea) {
    request = "The human asks: " + std::exchange(idea, {});
  } else if (!s->blocks.empty() && card_errors(core::check_schema(*s))) {
    request = "Correct the errors of the cards and keep everything else as it is.";
  }
  if (sketch != nullptr && !sketch->scope.empty()) return kk::fail("design", "the prototype is drawn inside " + sketch->scope + ": karkas expand " + sketch->scope + " --sketch");
  if (!idea.empty() && s->project.idea.value != idea) {
    s->project.idea = {idea, {}, 0, 0, true};
    if (auto w = core::write_file(root_ / "project.ksl", core::write_project(s->project)); !w) return std::unexpected(w.error());
    m.reindex();
  }
  std::string the_idea = idea.empty() ? s->project.idea.value : idea;
  if (the_idea.empty()) return kk::fail("design", "no idea: karkas design \"<idea>\"");
  auto spec = m.cards_spec(*s, request);
  if (request.empty()) spec.system_text = m.prompt("architect", {{"job", "design the top level of the project"}, {"target", "the project"}});
  if (request.empty()) spec.task_text = fmt::format(
      "Idea: {}\nWrite the cards of 3-9 top-level blocks with write_card (ids without dots, plus shared.* under a "
      "'shared' group for common types), with purposes, kinds, threads, ports and links between leaves. Exactly one "
      "entry block. Groups get only purpose and kind now; they are expanded after approval.",
      the_idea);
  if (sketch != nullptr) spec.task_text += prototype_rules(*sketch);
  ArchitectToolHost host(root_, *m.idx, "", frozen_set(root_));
  if (!request.empty()) host.allow_cards({});
  if (sketch != nullptr) host.set_sketch(*sketch);
  auto res = m.runner().run(spec, host);
  m.reindex();
  if (res.outcome == "cancelled") return kk::fail("cancelled", "design stopped by the user");
  if (res.outcome == "error") return kk::fail("design", res.error);
  const auto change = m.proposed_by_architect(res, "architect design");
  auto s2 = m.schema();
  std::string out = m.idx->overview();
  const auto left = s2 ? core::check_schema(*s2) : std::vector<core::Issue>{};
  out += issues_text(left);
  out += fmt::format("architect: {} files written, {} steps, ${:.4f}\n", host.written().size(), res.steps, res.cost);
  if (sketch != nullptr && s2) out += prototype_summary(root_, *sketch, *s2, host, "design");
  if (!change.empty()) out += fmt::format("proposed {0}: karkas approve {0} (or karkas change reject {0})\n", change);
  if (card_errors(left)) return out + "STOP: the cards still have errors (E above). " + kCorrectCards;
  out += "STOP: review the top level (karkas view, karkas gui), edit the cards if needed, then: karkas approve L0\n";
  return out;
}

namespace {

bool placeholder_purpose(const std::string& p) { return p.empty() || p.starts_with("code of "); }

// The groups adapt visits under `scope` ("" = everything, the top level first), parents before children.
std::vector<std::string> adapt_groups(const core::Schema& s, const std::string& scope) {
  std::vector<std::string> out;
  if (scope.empty()) out.emplace_back();
  std::vector<const core::Block*> groups;
  for (const auto& b : s.blocks) {
    if (b.kind != core::BlockKind::Group) continue;
    if (!scope.empty() && b.id != scope && !core::Schema::is_under(scope, b.id)) continue;
    groups.push_back(&b);
  }
  std::stable_sort(groups.begin(), groups.end(), [](const core::Block* a, const core::Block* b) { return a->depth < b->depth; });
  for (const auto* g : groups) out.push_back(g->id);
  return out;
}

// What the architect sees of a group for adapt: its view and, per child, kind, purpose (placeholders marked),
// files and public names.
std::string adapt_context(index::Index& idx, const core::Schema& s, const std::string& group) {
  std::string out = "--- the group " + (group.empty() ? std::string("(top level)") : group) + "\n";
  if (group.empty()) {
    out += idx.overview();
  } else if (auto v = idx.view(group, 1)) {
    out += *v;
  }
  out += "--- its children\n";
  for (const auto* c : s.children(group)) {
    out += fmt::format("{} ({}) purpose: {}{}\n", c->id, c->kind_name(), c->purpose.value,
                       placeholder_purpose(c->purpose.value) ? "  [placeholder: write one]" : "");
    if (auto files = c->file_list(); !files.empty()) out += "  files: " + core::join(files, " ") + "\n";
    std::vector<std::string> fns;
    for (const auto& p : c->ports) {
      if (p.dir == core::PortDir::Fn) fns.push_back(p.name);
    }
    if (!fns.empty()) out += "  public: " + core::join(fns, ", ") + "\n";
    if (c->kind == core::BlockKind::Group) out += fmt::format("  children: {}\n", c->children.size());
  }
  return out;
}

}  // namespace

kk::Result<std::string> Engine::adapt_estimate(const std::string& scope_in, bool direct) {
  auto& m = *impl_;
  auto s = m.schema();
  if (!s) return std::unexpected(s.error());
  const std::string scope = scope_in == "root" || scope_in == "all" ? std::string() : scope_in;
  if (!scope.empty() && (s->find(scope) == nullptr || s->find(scope)->kind != core::BlockKind::Group)) {
    return kk::fail("adapt", "not a group: " + scope);
  }
  std::string out;
  std::size_t total = 0;
  const auto system = m.prompt("adapt", {{"target", "x"}});
  for (const auto& g : adapt_groups(*s, scope)) {
    std::lock_guard lk(m.mu);
    auto tokens = core::estimate_tokens(system) + core::estimate_tokens(adapt_context(*m.idx, *s, g));
    total += tokens;
    out += fmt::format("  {:<32} ~{} tokens in\n", g.empty() ? std::string("(top level)") : g, tokens);
  }
  out = fmt::format("adapt {}: {} groups, ~{} input tokens for the first requests ({} mode; reading code in agent mode adds more)\n",
                    scope.empty() ? std::string("the project") : scope, adapt_groups(*s, scope).size(), total, direct ? "direct" : "agent") +
        out;
  return out;
}

kk::Result<std::string> Engine::adapt(const std::string& scope_in, bool direct, bool apply) {
  auto& m = *impl_;
  auto s = m.schema();
  if (!s) return std::unexpected(s.error());
  const std::string scope = scope_in == "root" || scope_in == "all" ? std::string() : scope_in;
  if (!scope.empty() && (s->find(scope) == nullptr || s->find(scope)->kind != core::BlockKind::Group)) {
    return kk::fail("adapt", "not a group: " + scope);
  }
  std::string out;
  std::vector<std::string> queue = adapt_groups(*s, scope);
  const auto stamp = fmt::format("{}", core::unix_now());
  for (std::size_t qi = 0; qi < queue.size(); ++qi) {
    const std::string group = queue[qi];
    s = m.schema();
    if (!s) return std::unexpected(s.error());
    if (!group.empty() && s->find(group) == nullptr) {
      out += fmt::format("group {}: gone (renamed or moved by an earlier edit), skipped\n", group);
      continue;
    }
    if (s->children(group).empty()) continue;
    const std::string label = group.empty() ? std::string("(top level)") : group;
    AgentSpec spec;
    spec.role = Role::Architect;
    spec.role_name = "adapt";
    spec.block = group.empty() ? "root" : group;
    spec.tier = m.tier_for("adapt", "strong", group);
    spec.system_text = m.prompt("adapt", {{"target", label}});
    {
      std::lock_guard lk(m.mu);
      spec.context_text = adapt_context(*m.idx, *s, group);
    }
    spec.context_text += core::pinned_section(group, core::pins_for(*s, group));
    spec.task_text = direct ? "Adapt the children of " + label + " from what you see above, then call submit_adaptation once."
                            : "Adapt the children of " + label + ": read what you need (view, read_file), then call submit_adaptation once.";
    spec.max_steps = direct ? 2 : cfg_.max_steps_architect;
    spec.max_tokens = cfg_.max_tokens_per_run;
    spec.timeout = std::chrono::seconds(cfg_.run_timeout_s);
    AdaptToolHost host(*m.idx, *s, group, direct);
    auto res = m.runner().run(spec, host);
    if (res.outcome == "cancelled") return kk::fail("cancelled", "adapt stopped by the user");
    if (res.outcome == "error") return kk::fail("adapt", res.error);
    if (res.terminal_tool != "submit_adaptation") {
      out += fmt::format("group {}: no adaptation submitted ({})\n", label, res.outcome);
      continue;
    }
    // Keep only the edits of this group's children; the rest is dropped and named.
    auto inside = [&](const std::string& id) { return group.empty() ? !id.empty() && id != "root" : core::Schema::is_under(group, id) && id != group; };
    std::vector<std::string> kept, dropped;
    for (const auto& raw : core::split(host.script(), '\n')) {
      std::string line(core::trim(raw));
      if (line.empty() || line.starts_with('#')) continue;
      auto words = core::split(line, ' ');
      std::erase_if(words, [](const std::string& w) { return w.empty(); });
      bool ok = false;
      if (words.size() >= 3) {
        const auto& cmd = words[0];
        const auto& id = words[1];
        if (cmd == "purpose") ok = inside(id) || id == group;
        if (cmd == "rename" || cmd == "add-group") ok = inside(id);
        if (cmd == "move") ok = inside(id) && (words[2] == (group.empty() ? "root" : group) || inside(words[2]));
      }
      (ok ? kept : dropped).push_back(line);
    }
    // Guarantees of leaves and shared blocks inside the group: one proposed change for the human.
    std::map<std::string, std::vector<std::string>> invs;
    for (const auto& raw : core::split(host.guarantees(), '\n')) {
      std::string line(core::trim(raw));
      if (!line.starts_with("inv ")) continue;
      auto rest = std::string(core::trim(line.substr(4)));
      auto sp = rest.find(' ');
      if (sp == std::string::npos) continue;
      auto id = rest.substr(0, sp);
      const auto* b = s->find(id);
      if (b == nullptr || !inside(id) || !(b->kind == core::BlockKind::Leaf || b->kind == core::BlockKind::Shared)) {
        dropped.push_back(line);
        continue;
      }
      invs[id].push_back(std::string(core::trim(rest.substr(sp + 1))));
    }
    std::string change_note;
    if (!invs.empty()) {
      std::string diff;
      for (const auto& [id, list] : invs) {
        diff += "~ @block " + id + "\n";
        for (const auto& t : list) diff += "+ inv     " + t + "\n";
      }
      auto c = propose_change(root_, "adapt", "guarantees proposed by karkas adapt for " + label, diff);
      change_note = c ? fmt::format(", guarantees proposed as {}", c->id) : ", guarantees not proposed: " + c.error().message;
    }
    std::string script = fmt::format("# karkas adapt {} — {}\n", label, core::trim(host.report()));
    for (const auto& k : kept) script += k + "\n";
    auto file = root_ / ".karkas" / "adapt" / fmt::format("{}-{}.edit", stamp, group.empty() ? std::string("top") : group);
    if (!kept.empty()) (void)core::write_file(file, script);
    out += fmt::format("group {}: {} edits{}{}{}\n", label, kept.size(), dropped.empty() ? std::string() : fmt::format(" ({} dropped)", dropped.size()),
                       change_note, kept.empty() ? std::string() : " — " + core::rel_str(root_, file));
    for (const auto& d : dropped) out += "  dropped: " + d + "\n";
    if (apply && !kept.empty()) {
      auto r = apply_edit_script(root_, script);
      m.reindex();
      out += fmt::format("  applied {} edits{}\n", r.applied, r.error.empty() ? std::string() : "; stopped: " + r.error);
    }
  }
  if (!apply) out += "Review the scripts, then apply them in this order: karkas edit batch <file> (guarantees: karkas approve C-NNNN)\n";
  return out;
}

kk::Result<std::string> Engine::expand(const std::string& block, bool all, const Sketch* sketch) {
  auto& m = *impl_;
  if (sketch != nullptr && (all || sketch->scope != block)) return kk::fail("expand", "the prototype is drawn on " + (sketch->scope.empty() ? std::string("the top level") : sketch->scope) + ": expand that group alone");
  auto expand_one = [&](const std::string& id) -> std::string {
    auto s = m.schema();
    if (!s) return s.error().message;
    const auto* b = s->find(id);
    if (b == nullptr) return "unknown block " + id + "\n";
    bool group = b->kind == core::BlockKind::Group;
    AgentSpec spec;
    spec.role = Role::Architect;
    spec.role_name = "architect";
    spec.block = id;
    spec.tier = m.tier_for("architect", "strong", id);
    std::error_code ec;
    auto api_dir = s->block_dir(id) / s->project.dirs.api;
    bool has_api = !group && fs::is_directory(api_dir, ec) && !fs::is_empty(api_dir, ec);
    const bool files_only = Impl::flat(*s);
    std::string job = files_only ? group ? fmt::format("decompose group {} into 2-9 children (ids {}.<child>): their cards, with the fn lines, ports, links "
                                                       "and invariants of every leaf",
                                                       id, id)
                                         : fmt::format("complete the card of {}: its fn lines, ports, links and invariants", id)
                      : group ? fmt::format("decompose group {} into 2-9 children (ids {}.<child>) and write api/ headers "
                                          "for every child that is a leaf",
                                          id, id)
                      : has_api ? fmt::format("update the api/ headers of leaf {} to its card: keep the existing style, "
                                              "namespace and declarations, add or change only what the card requires",
                                              id)
                                : fmt::format("write the api/ headers of leaf {} from its card", id);
    spec.system_text = m.prompt("architect", {{"job", job}, {"target", id}});
    spec.context_text = m.context_for(Role::Architect, id);
    spec.task_text = "Do it now: " + job + ". Keep links consistent with the neighbors shown above.";
    if (group) spec.task_text += sketch != nullptr ? prototype_rules(*sketch) : prototype_hints(root_, *s, id);
    spec.max_steps = cfg_.max_steps_architect;
    spec.max_tokens = cfg_.max_tokens_per_run * 2;
    spec.timeout = std::chrono::seconds(cfg_.run_timeout_s);
    ArchitectToolHost host(root_, *m.idx, id, frozen_set(root_));
    if (sketch != nullptr && group) host.set_sketch(*sketch);
    auto res = m.runner().run(spec, host);
    m.reindex();
    m.say(fmt::format("expand {}: {} files, outcome {}", id, host.written().size(), res.outcome));
    std::string text = fmt::format("expand {}: {} files written ({}), ${:.4f}\n", id, host.written().size(), res.outcome, res.cost);
    if (sketch != nullptr && group) {
      if (auto after = m.schema()) text += prototype_summary(root_, *sketch, *after, host, "expand");
    }
    return text;
  };
  // L0 must be approved first (13.1 step 3).
  auto st = index::StateStore(root_).load();
  auto s = m.schema();
  if (!s) return std::unexpected(s.error());
  std::string out;
  if (st && st->l0_hash.empty()) out += "warning: L0 is not approved yet (karkas approve L0)\n";
  if (st && !st->l0_hash.empty() && st->l0_hash != index::l0_hash(*s)) out += "warning: L0 changed since it was approved\n";
  if (!all) return out + expand_one(block);
  std::set<std::string> done;
  for (int round = 0; round < 64; ++round) {
    if (core::cancel_requested()) return kk::fail("cancelled", out + "expand stopped by the user");
    auto cur = m.schema();
    if (!cur) return std::unexpected(cur.error());
    auto files = index::collect_code_files(*cur);
    std::string next;
    for (const auto& b : cur->blocks) {
      if (done.contains(b.id)) continue;
      if (!block.empty() && block != "all" && !core::Schema::is_under(block, b.id)) continue;
      bool group_empty = b.kind == core::BlockKind::Group && b.children.empty();
      bool leaf_no_api = !Impl::flat(*cur) && (b.kind == core::BlockKind::Leaf || (b.kind == core::BlockKind::Shared && b.id != "shared.probe")) &&
                         index::block_api_hash(files, b.id).empty();
      if (group_empty || leaf_no_api) {
        next = b.id;
        break;
      }
    }
    if (next.empty()) break;
    done.insert(next);
    out += expand_one(next);
  }
  auto fin = m.schema();
  if (fin) out += issues_text(core::check_schema(*fin));
  if (fin && Impl::flat(*fin)) {  // a file is its own interface: no headers to write and to freeze (docs/adr/0086)
    out += done.empty() ? "nothing to expand: no group is without children, and outside C/C++ the card of a leaf is its whole contract\n" : "";
    return out + "STOP: review the schema, then: karkas implement all\n";
  }
  out += "STOP: review the schema and the api/ headers, then: karkas approve api\n";
  return out;
}

kk::Result<std::string> Engine::approve(const std::string& what, const std::string& block) {
  auto& m = *impl_;
  auto s = m.schema();
  if (!s) return std::unexpected(s.error());
  index::StateStore store(root_);
  if (what == "L0") {
    auto issues = core::check_schema(*s);
    if (core::has_errors(issues)) {
      if (card_errors(issues)) return kk::fail("approve", "fix the schema errors first:\n" + issues_text(issues) + kCorrectCards);
    }
    if (auto r = store.approve_l0(index::l0_hash(*s)); !r) return std::unexpected(r.error());
    const bool empty_groups = std::any_of(s->blocks.begin(), s->blocks.end(), [](const core::Block& b) { return b.kind == core::BlockKind::Group && b.children.empty(); });
    if (!Impl::flat(*s) || empty_groups) return std::string("L0 approved. next: karkas expand --all\n");
    return "L0 approved.\n" + m.flat_skeletons(*s);
  }
  if (what == "api") {
    auto files = index::collect_code_files(*s);
    auto issues = core::check_schema(*s);
    if (core::has_errors(issues)) return kk::fail("approve", "fix the schema errors first:\n" + issues_text(issues) + kCorrectCards);
    std::string out;
    if (Impl::flat(*s)) {
      for (const auto& b : s->blocks) {
        if (b.has_code() && (block.empty() || core::Schema::is_under(block, b.id))) (void)store.clear_review(b.id);
      }
      return "nothing to freeze: outside C/C++ the fn lines of the cards are the contract\n" + m.flat_skeletons(*s);
    }
    int n = 0;
    for (const auto& b : s->blocks) {
      if (!b.has_code()) continue;
      if (!block.empty() && !core::Schema::is_under(block, b.id)) continue;
      // Approving the contracts also confirms blocks marked needs_review, including blocks
      // without an api/ of their own (the entry), which have nothing to freeze.
      (void)store.clear_review(b.id);
      auto h = index::block_api_hash(files, b.id);
      if (h.empty()) continue;
      if (auto r = store.freeze_api(b.id, h); !r) return std::unexpected(r.error());
      ++n;
    }
    out += fmt::format("api frozen for {} blocks\n", n);
    if (code::has_own_cmake(root_)) {
      // An imported project keeps its own build: skeletons and mocks of native leaves only, no
      // probe and no CMakeLists.txt (ADR 0016).
      auto s2 = m.schema();
      if (!s2) return std::unexpected(s2.error());
      (void)code::write_skel(*s2, "all");
      (void)code::write_mocks(*s2, "all");
      m.reindex();
      out += "the project has its own CMakeLists.txt: Karkas does not generate it (add new source files to it yourself)\n"
             "next: contract tests in the project's test suite, then the code of one leaf at a time\n";
      return out;
    }
    // 13.1 step 7: deterministic generation.
    auto s2 = m.schema();
    if (!s2) return std::unexpected(s2.error());
    (void)code::write_probe(*s2);
    auto s3 = m.schema();
    if (!s3) return std::unexpected(s3.error());
    (void)code::write_skel(*s3, "all");
    (void)code::write_mocks(*s3, "all");
    auto g = code::write_cmake(*s3);
    if (!g) return std::unexpected(g.error());
    m.reindex();
    out += cfg_.mcp() ? "generated: probe, skeletons, mocks, CMakeLists.txt\nnext: kk_implement (MCP; or `karkas implement all` in the background)\n"
                      : "generated: probe, skeletons, mocks, CMakeLists.txt\nnext: karkas implement all\n";
    return out;
  }
  if (what.starts_with("C-")) {
    auto c = m.changes.load(what);
    if (!c) return std::unexpected(c.error());
    if (c->status.value != "pending") return kk::fail("approve", fmt::format("{} is {}", what, c->status.value));
    auto r = apply_diff(root_, c->diff);
    if (!r) return std::unexpected(r.error());
    if (!r->issues.empty()) return kk::fail("approve", "the change breaks the schema:\n" + issues_text(r->issues));
    if (auto w = m.changes.set_status(what, "approved"); !w) return std::unexpected(w.error());
    std::string out = fmt::format("{} approved: {} card(s) written\n", what, r->files.size());
    // Contract changes of frozen blocks: unfreeze and mark dependents (12.4). Only card lines
    // touch a contract; a block that gains constants only keeps its frozen api/ (ADR 0026).
    auto st = store.load();
    std::set<std::string> touched;
    std::vector<std::string> fresh;
    std::string current;
    for (const auto& d : c->diff) {
      if (d.text.starts_with("@block ")) {
        current = std::string(core::trim(std::string_view(d.text).substr(7)));
        if (d.op == '+') fresh.push_back(current);
        continue;
      }
      if (!current.empty() && !is_const_line(d.text) &&
          std::find(fresh.begin(), fresh.end(), current) == fresh.end()) {
        touched.insert(current);
      }
    }
    // The mechanical part of the change, written by the program (ADR 0026): its constants, and the
    // declarations of new fn whose types the header can take. The workers find them done.
    std::vector<std::string> mech;
    std::set<std::string> const_blocks;
    if (auto consts = change_constants(c->diff); consts && !consts->empty()) {
      if (auto sc = core::load_schema(root_)) {
        if (auto w = write_constants(*sc, *consts)) {
          mech.insert(mech.end(), w->begin(), w->end());
        } else {
          out += "constants not written (the worker adds them): " + w.error().message + "\n";
        }
      }
      for (const auto& k : *consts) const_blocks.insert(k.block);
    }
    if (auto sd = core::load_schema(root_)) {
      auto decl = write_declarations(*sd, c->diff);
      mech.insert(mech.end(), decl.begin(), decl.end());
    }
    for (const auto& line : mech) out += line + "\n";
    // New constants keep a frozen contract: the frozen hash follows the header (no D05).
    if (auto sf = core::load_schema(root_)) {
      auto files = index::collect_code_files(*sf);
      for (const auto& id : const_blocks) {
        if (touched.contains(id) || !st || !st->frozen_api.contains(id)) continue;
        if (auto h = index::block_api_hash(files, id); !h.empty()) (void)store.freeze_api(id, h);
      }
    }
    m.reindex();
    for (const auto& id : touched) {
      if (st && st->frozen_api.contains(id)) {
        (void)store.unfreeze_api(id);
        for (const auto& dep : m.idx->dependent_blocks(id)) (void)store.mark_review(dep, "contract of " + id + " changed by " + what);
        out += fmt::format("{}: api unfrozen, dependents marked needs_review\n", id);
      }
    }
    // Note on the originating ticket ("orchestrator T-0051"), naming the blocks it opened: the
    // orchestrator reads it and goes there, not to a block unfrozen long before.
    std::vector<std::string> opened;
    for (const auto& id : touched) {
      if (st && st->frozen_api.contains(id)) opened.push_back(id);
    }
    for (const auto& part : core::split_ws(c->from.value)) {
      if (core::is_record_id(part) && part[0] == 'T') {
        m.note(part, what + " approved" +
                         (opened.empty() ? std::string() : ": api of " + core::join(opened, ", ") + " unfrozen, its worker updates it") +
                         (mech.empty() ? std::string() : "; written by the program: " + core::join(mech, "; ")));
      }
    }
    // New blocks need an api/ from the architect, except imported code (files), which
    // already has it; groups made only of imported blocks need nothing either.
    auto fresh_schema = core::load_schema(root_);
    auto needs_expand = [&](const std::string& id) {
      if (!fresh_schema) return true;
      const auto* b = fresh_schema->find(id);
      if (b == nullptr) return false;
      if (b->external()) return false;
      if (Impl::flat(*fresh_schema)) return b->kind == core::BlockKind::Group && b->children.empty();
      if (b->kind == core::BlockKind::Group) {
        auto leaves = fresh_schema->leaves_under(id);
        return leaves.empty() || std::any_of(leaves.begin(), leaves.end(), [](const core::Block* l) { return !l->external(); });
      }
      return true;
    };
    std::size_t imported = 0;
    for (const auto& id : fresh) {
      if (needs_expand(id)) {
        out += fmt::format("next: karkas expand {}  (architect writes the api/)\n", id);
      } else {
        ++imported;
      }
    }
    if (fresh_schema && Impl::flat(*fresh_schema)) {
      if (auto g = code::write_skel(*fresh_schema, "all"); g && !g->written.empty()) out += "generated: " + core::join(g->written, ", ") + "\n";
    } else if (imported > 0 && imported == fresh.size()) {
      out += "the blocks describe existing code (files): see them with karkas gui or karkas view\n";
      m.reindex();
      return out;
    }
    // A change that came from a ticket continues there: the worker of each unfrozen block
    // brings its api/ in line with the card and implements it (ADR 0020).
    std::vector<std::string> from_tickets;
    for (const auto& part : core::split_ws(c->from.value)) {
      if (core::is_record_id(part) && part[0] == 'T') from_tickets.push_back(part);
    }
    if (!from_tickets.empty() && !touched.empty()) {
      for (const auto& tid : from_tickets) {
        const auto names = core::join(std::vector<std::string>(touched.begin(), touched.end()), ", ");
        out += fresh_schema && Impl::flat(*fresh_schema)
                   ? fmt::format("next: karkas ticket run {}  (the workers bring {} in line with the cards)\n", tid, names)
                   : fmt::format("next: karkas ticket run {}  (the workers update the api/ of {} to the cards)\n", tid, names);
      }
      if (!fresh_schema || !Impl::flat(*fresh_schema)) out += "then: karkas approve api (freezes the updated contracts)\n";
      m.reindex();
      return out;
    }
    if (fresh_schema && Impl::flat(*fresh_schema)) {
      out += "next: karkas implement <block>, or karkas task \"...\" for a block that has its code\n";
      m.reindex();
      return out;
    }
    for (const auto& id : touched) out += fmt::format("next: karkas expand {}  (the architect updates the api/ to the new card)\n", id);
    out += "then: karkas approve api, karkas implement <block>\n";
    m.reindex();
    return out;
  }
  return kk::fail("approve", "approve L0 | api [block] | C-NNNN");
}

kk::Result<std::string> Engine::reject(const std::string& change_id) {
  if (auto r = impl_->changes.set_status(change_id, "rejected"); !r) return std::unexpected(r.error());
  impl_->reindex();
  return change_id + " rejected\n";
}

kk::Result<std::string> Engine::implement(const std::string& target) {
  auto& m = *impl_;
  auto s = m.schema();
  if (!s) return std::unexpected(s.error());
  std::string scope = target == "all" ? "" : target;
  auto issues = core::check_schema(*s);
  if (core::has_errors(issues)) return kk::fail("implement", "schema errors block the agents:\n" + issues_text(issues) + kCorrectCards);
  if (Impl::flat(*s)) return implement_flat(target);
  auto st = index::StateStore(root_).load();
  auto files = index::collect_code_files(*s);
  std::vector<std::string> leaves;
  std::vector<std::string> not_frozen;
  for (const auto& b : s->blocks) {
    if (!core::Schema::is_under(scope, b.id)) continue;
    bool impl_needed = b.kind == core::BlockKind::Leaf ||
                       (b.kind == core::BlockKind::Shared && std::any_of(b.ports.begin(), b.ports.end(), [](const core::Port& p) {
                          return p.dir == core::PortDir::Fn;
                        }));
    if (!impl_needed) continue;
    leaves.push_back(b.id);
    if (!st || !st->frozen_api.contains(b.id)) not_frozen.push_back(b.id);
  }
  if (!not_frozen.empty()) {
    return kk::fail("implement", "api/ is not frozen for: " + core::join(not_frozen, ", ") + " (karkas approve api)");
  }
  (void)code::write_probe(*s);
  (void)code::write_skel(*s, scope.empty() ? "all" : scope);
  (void)code::write_mocks(*s, scope.empty() ? "all" : scope);
  (void)code::write_cmake(*s);
  m.reindex();
  std::string out;
  std::mutex out_mu;
  auto parallel = [&](const std::vector<std::string>& items, const std::function<std::string(const std::string&)>& fn) {
    std::counting_semaphore<64> sem(std::clamp(cfg_.max_parallel_agents, 1, 64));
    std::vector<std::future<void>> futs;
    for (const auto& id : items) {
      futs.push_back(std::async(std::launch::async, [&, id] {
        sem.acquire();
        auto line = core::cancel_requested() ? fmt::format("{}: skipped (stopped by the user)\n", id) : fn(id);
        sem.release();
        std::lock_guard lk(out_mu);
        out += line;
      }));
    }
    for (auto& f : futs) f.get();
  };
  auto has_contract = [&](const std::string& id) {
    auto dir = s->block_dir(id) / s->project.dirs.tests / "contract";
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
      if (core::is_code_file(e.path())) return true;
    }
    return false;
  };
  // Phase 1: contract tests before the implementation (12.1); none while the tester is switched off (docs/adr/0093).
  std::vector<std::string> need_tests;
  for (const auto& id : leaves) {
    const auto* b = s->find(id);
    if (b->kind == core::BlockKind::Leaf && !has_contract(id)) need_tests.push_back(id);
  }
  if (!cfg_.tester_on && !need_tests.empty()) {
    out += fmt::format("no contract tests for {} leaves: the tester is switched off\n", need_tests.size());
    need_tests.clear();
  }
  m.say(fmt::format("implement: {} leaves, {} need contract tests", leaves.size(), need_tests.size()));
  parallel(need_tests, [&](const std::string& id) {
    auto r = m.run_tester(id, "");
    return fmt::format("tester {}: {} tier={} ${:.4f}\n", id, r.status, r.tier, r.cost);
  });
  if (auto s2 = m.schema()) {
    (void)code::write_mocks(*s2, scope.empty() ? "all" : scope);
    (void)code::write_cmake(*s2);
  }
  m.reindex();
  // Phase 2: workers, in parallel: interfaces are frozen, so every leaf only needs
  // the api/ of its neighbors (13.1 step 9).
  std::vector<std::string> todo;
  {
    std::lock_guard lk(m.mu);
    auto snap = m.idx->snapshot();
    for (const auto& id : leaves) {
      const auto* row = snap.block(id);
      if (row == nullptr || row->status != "passing") todo.push_back(id);
    }
  }
  if (core::cancel_requested()) return kk::fail("cancelled", "implement stopped by the user:\n" + out);
  parallel(todo, [&](const std::string& id) {
    auto r = m.run_worker(id, "",
                          has_contract(id) ? "Implement the api/ contract of this leaf in impl/ so that every contract test passes."
                                           : "Implement the api/ contract of this leaf in impl/: every function and guarantee of its card.",
                          "");
    return fmt::format("worker {}: {} tier={} attempts={} ${:.4f}\n", id, r.status, r.tier, r.attempts, r.cost);
  });
  m.reindex();
  if (core::cancel_requested()) return kk::fail("cancelled", "implement stopped by the user:\n" + out);
  // Phase 3: composition root by a medium worker (13.1 step 10).
  for (const auto& b : s->blocks) {
    if (b.kind != core::BlockKind::Entry || !core::Schema::is_under(scope, b.id)) continue;
    auto impl_files = index::collect_code_files(*s);
    bool skeleton = std::none_of(impl_files.begin(), impl_files.end(), [&](const index::CodeFile& f) {
      return f.block == b.id && f.role == "impl" && !f.skeleton;
    });
    if (!skeleton) continue;
    auto r = m.run_worker(b.id, "", "Write the composition root: create all leaves and wire them along the links.", "",
                          "composer", m.tier_for("composer", "medium", b.id));
    out += fmt::format("composer {}: {} ${:.4f}\n", b.id, r.status, r.cost);
  }
  // Phase 4: integration tests of groups (12.3), unless the tester is switched off (docs/adr/0093).
  std::vector<std::string> groups;
  for (const auto& b : s->blocks) {
    if (!cfg_.tester_on) break;
    if (b.kind != core::BlockKind::Group || !core::Schema::is_under(scope, b.id) || b.id == "shared") continue;
    auto dir = root_ / "tests" / "integration" / b.id;
    std::error_code ec;
    if (!fs::exists(dir, ec)) groups.push_back(b.id);
  }
  if (core::cancel_requested()) return kk::fail("cancelled", "implement stopped by the user:\n" + out);
  parallel(groups, [&](const std::string& id) {
    auto r = m.run_tester(id, "", true);
    return fmt::format("integration tester {}: {} ${:.4f}\n", id, r.status, r.cost);
  });
  auto fin = m.tests->build_and_test(scope.empty() ? std::vector<std::string>{} : std::vector<std::string>{scope});
  m.reindex();
  out += fin ? fin->text : "final test run failed: " + fin.error().message + "\n";
  if (fin && fin->ok && scope.empty()) {
    out += m.design_after_implement(s->project.idea.value, [&]() -> std::string {
      auto now = m.tests->build_and_test({});
      m.reindex();
      if (!now) return "the project could not be checked: " + now.error().message;
      return now->ok ? std::string() : shorten(now->text, 400);
    }, nullptr);
  }
  out += m.idx->status().value_or("");
  return out;
}

// Outside C/C++ (docs/adr/0086): no header to freeze, so a block is written after the blocks it uses, blocks that do not
// wait for each other at the same time; then the entry block, then the stylesheet, which reads the classes the others
// use. What is left broken becomes a ticket: one agent repairs it over all blocks.
kk::Result<std::string> Engine::implement_flat(const std::string& target) {
  auto& m = *impl_;
  auto s = m.schema();
  if (!s) return std::unexpected(s.error());
  const std::string scope = target == "all" ? "" : target;
  if (!scope.empty() && s->find(scope) == nullptr) return kk::fail("implement", "unknown block " + scope);
  std::string out;
  if (auto g = code::write_skel(*s, scope.empty() ? "all" : scope); g && !g->written.empty()) out += "generated: " + core::join(g->written, ", ") + "\n";
  m.reindex();
  std::map<std::string, bool> written;  // block -> it has a file that is no skeleton
  std::vector<std::string> blocks, entries, styles;
  auto to_write = [&] {
    blocks.clear(), entries.clear(), styles.clear();
    written.clear();
    for (const auto& f : index::collect_code_files(*s)) {
      if (f.role != "test" && f.role != "mock" && !f.skeleton) written[f.block] = true;
    }
    std::lock_guard lk(m.mu);
    const auto snap = m.idx->snapshot();
    for (const auto& b : s->blocks) {
      if (!b.has_code() || b.external() || !core::Schema::is_under(scope, b.id)) continue;
      const auto* row = snap.block(b.id);
      const bool unfinished = row != nullptr && row->review.starts_with(index::kUnfinished);
      if (written[b.id] && !unfinished && (row == nullptr || row->status != "failing")) continue;
      (b.kind == core::BlockKind::Entry ? entries : core::is_style_block(s->project, b, root_) ? styles : blocks).push_back(b.id);
    }
    blocks = dependency_order(*s, std::move(blocks));
    return blocks.size() + entries.size() + styles.size();
  };
  // A small project is one session's work (docs/adr/0092); what it leaves unwritten goes to an agent per block.
  const auto scoped = core::scope_blocks(scope);
  if (const auto one = to_write() > 1 ? m.one_session(*s, scoped) : std::nullopt) {
    const std::string tier = *one;
    std::string history;
    for (int n = 1; n <= 3 && !core::cancel_requested(); ++n) {
      std::vector<std::string> open = blocks;
      open.insert(open.end(), entries.begin(), entries.end());
      open.insert(open.end(), styles.begin(), styles.end());
      m.say(fmt::format("implement: {} block(s) to write in one session, tier {}", open.size(), tier));
      auto r = m.run_builder("", "Write these blocks, every function and guarantee of their cards: " + core::join(open, ", ") +
                                     ". Then the whole program works when it is started, as the idea of the project says.",
                             scoped, tier, n, history, true, {});
      out += fmt::format("builder: {} tier={} ${:.4f}{}\n", r.status, r.tier, r.cost, r.status == "done" || r.status == "fixed" ? "" : "\n  " + shorten(r.cause, 300));
      m.reindex();
      const auto left = to_write();
      if (r.status != "unfinished" || left == 0) break;
      history += fmt::format("session {}: ended on a limit ({}); files: {}\n", n, shorten(r.cause, 200), r.files.empty() ? "none" : r.files);
      if (r.files.empty()) break;
    }
  }
  if (const auto left = blocks.size() + entries.size() + styles.size(); left > 0 || out.empty()) m.say(fmt::format("implement: {} block(s) to write", left));
  std::mutex out_mu;
  // What a written block still needs of others (`left`): the block reads it when its turn comes, the rest is a ticket.
  std::map<std::string, std::vector<std::string>> asked;
  auto wave = [&](const std::vector<std::string>& items, const std::string& task, const std::string& role) {
    std::counting_semaphore<64> sem(std::clamp(cfg_.max_parallel_agents, 1, 64));
    std::vector<std::future<void>> futs;
    for (const auto& id : items) {
      futs.push_back(std::async(std::launch::async, [&, id] {
        sem.acquire();
        std::string line = fmt::format("{}: skipped (stopped by the user)\n", id);
        if (!core::cancel_requested()) {
          std::vector<std::string> mine;
          {
            std::lock_guard lk(out_mu);
            mine = std::exchange(asked[id], {});
          }
          auto r = m.run_worker(id, "", mine.empty() ? task : task + "\nOther blocks need this from yours:\n- " + core::join(mine, "\n- "), "", role,
                                role == "composer" ? m.tier_for("composer", "medium", id) : std::string());
          line = fmt::format("{} {}: {} tier={} attempts={} ${:.4f}\n", role, id, r.status, r.tier, r.attempts, r.cost);
          const bool done = r.status == "done" || r.status == "fixed";
          if (!done && !r.cause.empty()) line += "  " + shorten(r.cause, 300) + "\n";
          std::lock_guard lk(out_mu);
          if (!done) asked[id].insert(asked[id].end(), mine.begin(), mine.end());
          for (const auto& [b, what] : r.left) {
            line += fmt::format("  {} still needs: {}\n", b, what);
            if (done && b != id) asked[b].push_back(fmt::format("{} (asked by {})", shorten(what, 300), id));
          }
        }
        sem.release();
        std::lock_guard lk(out_mu);
        out += line;
      }));
    }
    for (auto& f : futs) f.get();
    m.reindex();
  };
  const std::string task =
      "Write this block: every function and guarantee of its card, in its folder, with unit tests of what can go wrong. The blocks it uses are "
      "written and in your context.";
  while (!blocks.empty() && !core::cancel_requested()) {
    // Everything that waits for none of the others; a circle goes one by one.
    std::vector<std::string> ready, rest;
    for (const auto& b : blocks) {
      const auto uses = written_before(*s, b);
      (std::any_of(blocks.begin(), blocks.end(), [&](const std::string& o) { return o != b && uses.contains(o); }) ? rest : ready).push_back(b);
    }
    if (ready.empty()) {
      ready.push_back(rest.front());
      rest.erase(rest.begin());
    }
    wave(ready, task, "worker");
    blocks = std::move(rest);
  }
  // Names that do not meet (docs/adr/0091): each worker was told once, so what is left is for the entry block, which passes the data on.
  auto unmet = [&] {
    std::vector<std::string> out_lines;
    auto now = m.schema();
    if (!now) return out_lines;
    for (const auto& i : code::handed_key_issues(*now, index::collect_code_files(*now))) {
      if (core::Schema::is_under(scope, i.block)) out_lines.push_back(i.block + " " + i.message);
    }
    return out_lines;
  };
  if (entries.size() == 1) {
    for (auto& line : unmet()) asked[entries.front()].push_back(line + ": pass the data on under the names it reads, where it is the same thing");
  }
  if (!core::cancel_requested()) wave(entries, "Write the entry block: the whole program works when it is started, as the idea of the project says: " + s->project.idea.value, "composer");
  if (!core::cancel_requested()) {
    wave(styles, "Write the stylesheet: a finished look for everything the pages and scripts show, at phone and desktop width, with visible keyboard "
                 "focus. Style the class names and ids they use.", "worker");
  }
  if (core::cancel_requested()) return kk::fail("cancelled", "implement stopped by the user:\n" + out);
  auto run = m.tests->check_project();
  m.reindex();
  if (!run) return out + "the project could not be checked: " + run.error().message + "\n" + m.idx->status().value_or("");
  Baseline clean;
  clean.known = true;
  auto v = m.judge(*run, clean, {}, {}, {}, scope.empty());
  out += run->text;
  if (!v.open.empty() && scope.empty()) {
    out += "not whole yet: " + core::join(v.open, "; ") + "\n";
    // Only words for the build (build_ask): one agent over all blocks, and the ticket closes when the project is whole.
    auto t = this->task("Fix the errors of the project until it builds and its tests pass");
    out += t ? *t : "the repair did not start: " + t.error().message + "\n";
  }
  std::string open;
  for (const auto& [b, whats] : asked) {
    for (const auto& w : whats) open += fmt::format("\n- {}: {}", b, w);
  }
  const auto names = unmet();
  if (!names.empty()) out += "names of data that do not meet (karkas check, D12):\n- " + core::join(names, "\n- ") + "\n";
  // A whole program with nothing left open: the designer looks at it (docs/adr/0093).
  if (v.open.empty() && open.empty() && scope.empty()) {
    std::string broken;
    out += m.design_after_implement(s->project.idea.value, [&]() -> std::string {
      auto now = m.tests->check_project();
      m.reindex();
      if (!now) return "the project could not be checked: " + now.error().message;
      return core::join(m.judge(*now, clean, {}, {}, {}, true).open, "; ");
    }, &broken);
    if (!broken.empty() && !core::cancel_requested()) {
      auto t = this->task("Fix the errors of the project until it builds and its tests pass");
      out += t ? *t : "the repair did not start: " + t.error().message + "\n";
    }
  }
  if (!open.empty() && scope.empty() && !core::cancel_requested()) {
    for (const auto& n : names) open += "\n- " + n;
    auto t = this->task("All blocks are written, and some still need something of others. Do what is not in place yet:" + open);
    out += t ? *t : "the ticket for the rest did not start: " + t.error().message + "\n";
  }
  out += m.idx->status().value_or("");
  return out;
}

// --- tickets (13.2, 13.3) --------------------------------------------------------------------

namespace {
kk::VoidResult checked_agent(const std::string& agent) {
  if (agent.empty() || core::is_ticket_agent(agent)) return {};
  return kk::fail("ticket", "no agent " + agent + " to name for a request: worker, tester or architect");
}

// The blocks the human selected and the links between them: what the orchestrator decides over.
std::string selection_text(const core::Schema& s, const std::vector<std::string>& blocks) {
  std::string out = "\n--- the blocks the human selected\n";
  for (const auto& id : blocks) {
    const auto* b = s.find(id);
    if (b != nullptr) out += fmt::format("{} ({}): {}\n", id, b->kind ? core::to_string(*b->kind) : "block", b->purpose.value);
  }
  std::set<std::string> links;
  auto owner = [&](const std::string& id) -> std::string {
    for (const auto& b : blocks) {
      if (core::Schema::is_under(b, id)) return b;
    }
    return {};
  };
  for (const auto& l : s.links()) {
    auto from = owner(l.src_block), to = owner(l.dst_block);
    if (!from.empty() && !to.empty() && from != to) links.insert(from + " -> " + to);
  }
  if (!links.empty()) out += "links between them: " + core::join(std::vector<std::string>(links.begin(), links.end()), ", ") + "\n";
  return out;
}
}  // namespace

kk::Result<std::string> Engine::notes(const std::string& request, const std::string& scope) { return impl_->notes(request, scope); }

kk::Result<std::string> Engine::task(const std::string& description, const std::string& scope, const std::string& agent) {
  // A notes project has no tickets of code: its requests go to the notes assistant (docs/adr/0039).
  if (auto s = impl_->schema(); s && core::is_notes_project(s->project)) return impl_->notes(description, scope);
  auto s = impl_->schema();
  if (!s) return std::unexpected(s.error());
  auto sc = core::checked_scope(scope, *s);
  if (!sc) return std::unexpected(sc.error());
  if (auto a = checked_agent(agent); !a) return std::unexpected(a.error());
  auto t = impl_->tickets.create(core::TicketKind::Feature, "human", description, {}, *sc, agent);
  if (!t) return std::unexpected(t.error());
  impl_->say("created " + t->id);
  return run_ticket(t->id);
}

kk::Result<std::string> Engine::debug(const std::string& symptom, const std::vector<std::string>& facts,
                                      const std::string& origin, const std::string& scope, const std::string& agent) {
  if (auto s = impl_->schema(); s && core::is_notes_project(s->project)) {
    return kk::fail("notes", "notes have no code to debug: write a request to the notes assistant (karkas notes \"...\")");
  }
  auto s = impl_->schema();
  if (!s) return std::unexpected(s.error());
  auto sc = core::checked_scope(scope, *s);
  if (!sc) return std::unexpected(sc.error());
  if (auto a = checked_agent(agent); !a) return std::unexpected(a.error());
  auto t = impl_->tickets.create(core::TicketKind::Bug, origin, symptom, facts, *sc, agent);
  if (!t) return std::unexpected(t.error());
  impl_->say("created " + t->id);
  return run_ticket(t->id);
}

kk::Result<std::string> Engine::run_ticket(const std::string& id, bool force, const std::string& note, const std::string& named) {
  auto& m = *impl_;
  if (auto a = checked_agent(named); !a) return std::unexpected(a.error());
  auto lock = m.tickets.lock(id, "karkas run_ticket");
  if (!lock) return std::unexpected(lock.error());
  // The human's message about the ticket (the chat in ticket mode): a fact every agent sees, and
  // a reason to run again whatever the last run ended with.
  if (!core::trim(note).empty()) {
    if (auto r = m.tickets.add_human_fact(id, note); !r) return std::unexpected(r.error());
    // Each message names its agent or none; a run without a message (after a stop, an approval) keeps it.
    if (auto r = m.tickets.set_agent(id, named); !r) return std::unexpected(r.error());
    force = true;
    m.say(id + ": the human's message added as a fact");
  } else if (!named.empty()) {
    if (auto r = m.tickets.set_agent(id, named); !r) return std::unexpected(r.error());
  }
  auto t = m.tickets.load(id);
  if (!t) return std::unexpected(t.error());
  // The graph of tickets (docs/adr/0063): a ticket waits until every ticket it needs is closed.
  if (auto waits = core::open_needs(*t, m.tickets); !waits.empty() && !force) {
    return kk::fail("ticket", fmt::format("{} waits for {} (needs); run those first, or run it anyway with --force", id,
                                          core::join(waits, ", ")));
  }
  // A closed ticket runs again only on purpose (--force): its result did not convince the human, or
  // it closed too early (flappy T-0014 before its fix of the engine closed with its HUD part undone).
  if (t->status.value == "closed" && !force) return id + " is closed (karkas ticket run " + id + " --force reopens it)\n";
  // Statuses, drift and test freshness as the project is now (a human may have edited cards or
  // code since the last command): the agents' tools and notes read the index.
  m.reindex();
  auto s0 = m.schema();
  if (!s0) return std::unexpected(s0.error());
  // Named here: karkas-gui shows this text, and its user has no terminal for `karkas check`.
  auto issues = core::check_schema(*s0);
  std::string waits_for;
  if (core::has_errors(issues)) {
    // The cards are the architect's until the human approves L0, and with Auto after it (docs/adr/0086): it corrects them
    // here. Approved cards, and those outside the scope of the ticket, are the human's.
    const auto scope = t->scope.set ? core::scope_blocks(t->scope.value) : std::vector<std::string>{};
    const bool inside = std::all_of(issues.begin(), issues.end(), [&](const core::Issue& i) {
      return i.severity != 'E' || scope.empty() || (!i.block.empty() && core::in_scope(scope, i.block));
    });
    const auto st = index::StateStore(root_).load();
    if (inside && (cfg_.auto_approve || (st && st->l0_hash.empty()))) {
      m.say(id + ": the cards have errors, the architect corrects them first");
      const auto done = m.correct_cards(*s0, id, scope);
      if (!done.files.empty()) m.note(id, "the architect corrected the cards: " + done.files);
      if (done.cancelled) return kk::fail("cancelled", id + " stopped by the user while the cards were corrected");
      if (!done.error.empty()) m.note(id, "the architect could not correct the cards: " + shorten(done.error, 300));
      if (!done.change.empty() && cfg_.auto_approve) {
        auto a = approve(done.change);
        m.note(id, a ? done.change + " approved automatically (auto_approve)"
                     : fmt::format("auto-approval of {} failed: {}", done.change, shorten(a.error().message, 200)));
      } else if (!done.change.empty()) {
        waits_for = fmt::format("The architect proposes {0} for it: karkas approve {0}, then run the ticket again.\n", done.change);
      }
      s0 = m.schema();
      if (!s0) return std::unexpected(s0.error());
      issues = core::check_schema(*s0);
    }
  }
  if (core::has_errors(issues)) {
    std::string text = "schema errors (E) block the agents; fix the cards:\n";
    std::size_t errors = 0;
    for (const auto& i : issues) {
      if (i.severity != 'E') continue;
      if (++errors <= 10) text += i.str() + "\n";
    }
    if (errors > 10) text += fmt::format("... and {} more (karkas check lists all)\n", errors - 10);
    return kk::fail("ticket", text + (waits_for.empty() ? kCorrectCards : waits_for));
  }
  // The same run twice gives the same answer: when the last run stopped on something only a
  // human resolves and nothing changed since, no model is started (ADR 0020).
  if (!force) {
    if (auto why = m.blocked_reason(*t); !why.empty()) return kk::fail("ticket", why);
  }
  bool bug = t->kind_enum() == core::TicketKind::Bug;
  // The blocks the human limited the ticket to (docs/adr/0034, 0072): the descent stays inside them.
  const std::vector<std::string> limit = t->scope.set ? core::scope_blocks(t->scope.value) : std::vector<std::string>{};
  const std::string limit_text = core::join(limit, ", ");
  for (const auto& b : limit) {
    if (s0->find(b) == nullptr) {
      return kk::fail("ticket", fmt::format("{}: its scope {} is not a block any more (edit the ticket's scope line)", id, b));
    }
  }
  // A change of cards outside them is refused: the blocks of a diff that lie outside ("" when none).
  auto outside_limit = [&limit](const std::string& diff) -> std::string {
    std::vector<std::string> out;
    for (const auto& line : core::split(diff, '\n')) {
      auto at = line.find("@block ");
      if (limit.empty() || at == std::string::npos) continue;
      auto words = core::split_ws(std::string_view(line).substr(at + 7));
      if (!words.empty() && !core::in_scope(limit, words.front()) && std::find(out.begin(), out.end(), words.front()) == out.end()) {
        out.push_back(words.front());
      }
    }
    return core::join(out, ", ");
  };
  // The agent the human named (docs/adr/0072): the orchestrator picks the block, the agent takes the request there.
  const std::string agent = t->agent.set ? t->agent.value : std::string();
  // A tester switched off writes no new test; one the human named still runs (docs/adr/0093).
  const bool testers = cfg_.tester_on || agent == "tester";
  auto unfit = [&m, &agent, this](const std::string& block) -> std::string {
    auto s = m.schema();
    const auto* b = s ? s->find(block) : nullptr;
    if (b == nullptr) return {};
    const bool group = b->kind == core::BlockKind::Group;
    if (agent == "worker" && group) return fmt::format("the human asked for the worker: {} is a group, name a block with code inside it", block);
    if (agent == "architect" && (b->external() || b->kind == core::BlockKind::Entry)) {
      return fmt::format("the human asked for the architect: {} is {}, its card is changed with propose_change", block,
                         b->external() ? "imported" : "the entry block");
    }
    if (agent == "tester" && b->kind == core::BlockKind::Entry && !b->external()) {
      return fmt::format("the human asked for the tester: the entry block {} has no contract tests, name a leaf or a group", block);
    }
    if (agent == "tester" && b->external() && (group || cfg_.test_dir.empty())) {
      return fmt::format("the human asked for the tester: {} is imported, {}", block,
                         group ? "name a block with code inside it" : "and [test] dir of karkas.toml names no folder for its tests");
    }
    return {};
  };
  m.set_status(id, core::TicketStatus::Descending);
  std::string current = "root";
  std::string difficulty;
  std::map<std::string, int> not_here;         // scope → count of children that said not_here
  std::map<std::string, std::string> answered;  // block → what it answered in this run (not sent again)
  std::vector<core::ResultLine> done_lines;     // leaves finished in this run (a feature over blocks)
  std::vector<std::string> done_blocks;
  std::set<std::string> inv_tested;             // leaves whose new invariants went to the tester in this run
  std::map<std::string, std::string> retask;    // leaf → what its next worker run must do first
  // What the blocks done in this run say others still need (docs/adr/0086): the ticket does not close on its plan while
  // something is asked, the orchestrator decides with it, and the worker of the block reads it.
  std::map<std::string, std::vector<std::string>> asked;  // block → "what (asked by whom)"
  std::map<std::string, int> sent_again;                  // block → how often an ask made it free for one more send
  // The plan of a feature (ADR 0026): the blocks the orchestrator listed in `next`, sent one after
  // another without asking it again; it hears of the ticket only when a block does not end done.
  struct PlanStep {
    std::string block, difficulty, why;
  };
  std::deque<PlanStep> plan;
  bool planned = false;
  int plan_no = 0;
  std::string plan_why;   // what its first block is to do
  bool one_tried = false;  // one agent for all blocks of the ticket had its turn (docs/adr/0092)
  int plan_total = 0;
  bool reviewed = false;     // one review of the orchestrator's change by its leaves per run
  std::string review_gaps;   // what the leaves found, for the orchestrator's next decision
  bool linted = false;          // one check of the orchestrator's change for fns named only in notes (ADR 0029)
  bool behavior_tested = false;  // the behaviour test of an imported feature ran (ADR 0029)
  std::string behavior_failure;  // its failure, for the orchestrator's next decision
  std::string behavior_retask;   // and for the worker it sends to fix it
  int behavior_fixes = 0;        // sends left to fix a failing behaviour test, each a tier higher (ADR 0029)
  bool behavior_fix_now = false; // the worker of this step fixes it
  std::string behavior_passed;   // the fix made the test pass: said to the orchestrator once
  bool escalate_orch = false;   // a decision of the orchestrator came back: the next ones are a tier higher (ADR 0029)
  bool escalation_said = false;
  int root_visits = 0;
  int build_repairs = 0;  // full builds of an imported project sent back to a block (ADR 0028)
  std::string build_failure;  // a full build no error of which names a block's file: for the orchestrator (ADR 0030)
  std::string build_retask;   // and for the worker it sends next
  constexpr int kMaxRootVisits = 8;  // orchestrator decisions in one run (leaves of a feature + bounces)
  constexpr int kMaxLeavesDone = 10;  // leaves of one feature in one run (a plan has up to 9)
  constexpr int kLikelyBlocks = 8;    // candidates the code index gives the orchestrator (ADR 0028)
  metrics::Tokens total;
  double cost = 0;
  const std::int64_t started = core::unix_now();  // the runs of this ticket from now on (its cost line)
  // The behaviour tests of this ticket for the project's test command (ADR 0029): a list of another
  // ticket is gone, this ticket's goes when it ends.
  const fs::path ticket_tests = root_ / ".karkas" / "cache" / "ticket_tests.txt";
  if (auto old_list = core::read_file(ticket_tests);
      old_list && !old_list->starts_with("# " + id + "\n") && !old_list->starts_with("# " + id + " ")) {
    std::error_code ec;
    fs::remove(ticket_tests, ec);
  }
  // The ticket's cost line. In mode mcp with launched sessions (ADR 0029) the sessions' own cost, read when they
  // have ended (docs/adr/0031): the estimate from the turns was 3-5x below it on Endless Sky.
  auto cost_line = [&]() -> std::string {
    if (cfg_.mcp() && m.launcher) {
      (void)m.launcher->settle(30);
      auto tc = ticket_cost(m.root, id, started);
      if (tc.sessions > 0) {
        return fmt::format("in={} out={} cache_write={} cache_read={} usd={:.4f} ({} of {} run(s) by what their sessions "
                           "reported, at list prices{}{})",
                           tc.input, tc.output, tc.cache_write, tc.cache_read, tc.usd, tc.sessions, tc.runs,
                           tc.unpriced > 0 ? fmt::format("; {} without a known price", tc.unpriced) : std::string(),
                           tc.sessions < tc.runs ? "; the others estimated from their turns" : "");
      }
    }
    return fmt::format("in={} out={} cache_write={} cache_read={} usd={:.4f}{}", total.input, total.output, total.cache_write(),
                       total.cache_read, cost, cfg_.mcp() ? " (MCP: an estimate of the client's tokens from the turns)" : "");
  };
  auto finish = [&](core::TicketStatus st, std::vector<core::ResultLine> lines) -> std::string {
    {
      std::error_code ec;
      fs::remove(ticket_tests, ec);
    }
    // The status line stays first: it starts a result block (the path view finds the latest).
    if (!done_lines.empty()) lines.insert(lines.begin() + (lines.empty() ? 0 : 1), done_lines.begin(), done_lines.end());
    lines.push_back({"state", m.state_hash(), {}, 0});
    lines.push_back({"cost", cost_line(), {}, 0});
    // Pins kept only while this ticket ran come off now (docs/adr/0059).
    if (st == core::TicketStatus::Closed) {
      if (auto s = m.schema()) {
        for (const auto& ref : core::release_pins(*s, id)) lines.push_back({"note", "unpinned " + ref, {}, 0});
      }
      m.clear_unfinished([&](const std::string&, const std::string& reason) { return core::contains(reason, "(" + id + ")"); });
    }
    (void)m.tickets.add_result(id, lines);
    m.set_status(id, st);
    if (st == core::TicketStatus::Closed) (void)finish_requests(root_);  // docs/adr/0064
    m.reindex();
    auto fin = m.tickets.load(id);
    return fin ? core::write_ticket(*fin) : id + "\n";
  };
  // Stopped by the user (ADR 0019): a note on the trail, the ticket open again so that
  // `karkas ticket run` continues it; no escalation.
  auto stopped = [&](const std::string& role, const std::string& at) -> kk::Result<std::string> {
    m.note(id, fmt::format("stopped by the user at {}{}", at, role.empty() ? "" : " (" + role + ")"));
    // Blocks finished before the stop keep their result lines (what changed, which files).
    if (!done_lines.empty()) {
      std::vector<core::ResultLine> lines = {{"status", "stopped", {}, 0}};
      lines.insert(lines.end(), done_lines.begin(), done_lines.end());
      // The fingerprint like any result: the next run tells "the project changed since" from
      // "nothing changed" (without it, the orchestrator was told "an older run").
      lines.push_back({"state", m.state_hash(), {}, 0});
      lines.push_back({"cost", cost_line(), {}, 0});
      (void)m.tickets.add_result(id, lines);
    }
    m.set_status(id, core::TicketStatus::Open);
    m.reindex();
    m.say(id + " stopped by the user");
    return kk::fail("cancelled", fmt::format("{} stopped by the user at {}; continue with: karkas ticket run {}", id, at, id));
  };
  // What a leaf answered goes on the trail as a fact right after its outcome: the agents
  // above see it in their path view (earlier descents), not only the human in the result.
  auto answer_fact = [&](const std::string& block, const std::string& status, const std::string& text) {
    if (text.empty()) return;
    core::TrailEntry f;
    f.type = core::TrailEntry::Type::Fact;
    f.text = shorten(block + " " + status + ": " + text, 240);
    m.trail(id, f);
  };
  // --- the project before the first agent (docs/adr/0085) ---
  // Imported code keeps its own way (its build may take minutes, its blocks are checked by compiling their files).
  const std::string request = t->task.set ? t->task.value : t->symptom.value;
  const bool whole = std::none_of(s0->blocks.begin(), s0->blocks.end(), [](const core::Block& b) { return b.external(); }) &&
                     (agent.empty() || agent == "worker");
  Baseline before;
  TestRun first;                             // the check it comes from
  std::vector<std::string> missing_headers;  // the program could not write them from the card
  std::set<std::string> api_changed;         // by the repair agent
  int repairs = 0;                           // sessions of the repair agent in this run
  constexpr int kMaxRepairs = 4;
  if (whole) {
    m.say(id + ": the project is built and tested as it is, before any agent");
    auto run = m.tests->check_project();
    if (run && !run->build_ok) {
      if (auto api = write_missing_api(*s0, limit)) {
        for (const auto& f : api->written) m.note(id, "Karkas wrote " + f + " from the card: its block had code and no header");
        missing_headers = api->left;
        if (!api->written.empty()) run = m.tests->check_project();
      }
    }
    if (core::cancel_requested()) return stopped("", current);
    if (run) {
      before = baseline_of(*run);
      first = std::move(*run);
      m.reindex();
      before.pages = m.page_faults();
      if (!before.ok) {
        m.note(id, before.broken.empty() ? (before.build_ok ? "before the work: the project builds, some tests fail" : "before the work: the project does not build")
                                         : fmt::format("before the work these blocks did not build: {}", core::join(first.broken, ", ")));
      }
    } else {
      m.note(id, "the project could not be checked before the work: " + shorten(run.error().message, 300));
    }
  }
  auto changed_blocks = [&]() { return std::set<std::string>(done_blocks.begin(), done_blocks.end()); };
  auto ask_block = [&](const std::string& block, const std::string& what, const std::string& by) {
    if (!core::in_scope(limit, block)) {
      done_lines.push_back({"note", fmt::format("{} names work outside the scope: {}: {}", by, block, shorten(what, 200)), {}, 0});
      return;
    }
    auto& list = asked[block];
    const auto text = fmt::format("{} (asked by {})", shorten(what, 300), by);
    if (std::find(list.begin(), list.end(), text) == list.end()) list.push_back(text);
    // It may be sent once more for it, twice in a run: two blocks that ask each other end at the orchestrator.
    if (answered.contains(block) && ++sent_again[block] <= 2) answered.erase(block);
  };
  auto asked_text = [&](const std::string& sep) {
    std::vector<std::string> out;
    for (const auto& [blk, whats] : asked) {
      for (const auto& w : whats) out.push_back(blk + ": " + w);
    }
    return core::join(out, sep);
  };
  // An approved change of the cards is news for its blocks: what they answered before it does not stand any more, and a
  // block that was done is asked for the rest.
  auto card_changed = [&](const std::string& change, const std::string& by) {
    auto c = m.changes.load(change);
    if (!c) return;
    const std::set<std::string> done(done_blocks.begin(), done_blocks.end());
    for (const auto& d : c->diff) {
      if (!d.text.starts_with("@block ")) continue;
      const auto blk = std::string(core::trim(std::string_view(d.text).substr(7)));
      if (blk == by) continue;
      if (done.contains(blk)) {
        ask_block(blk, fmt::format("its card changed after it was done ({}: {})", change, shorten(c->reason.value, 160)), by.empty() ? "the change" : by);
      } else {
        answered.erase(blk);
      }
    }
  };
  // A block of this ticket that uses one whose code is only the generated skeleton does not work yet: asked once.
  std::set<std::string> skeletons_said;
  auto ask_skeletons = [&]() {
    auto now = m.schema();
    if (!now) return;
    std::map<std::string, bool> only_skeleton;
    for (const auto& f : index::collect_code_files(*now)) {
      if (f.role != "impl" || f.block.empty()) continue;
      auto [it, fresh] = only_skeleton.try_emplace(f.block, true);
      it->second = it->second && f.skeleton;
    }
    const auto changed = changed_blocks();
    for (const auto& l : now->links()) {
      if (l.kind != core::LinkKind::Call && l.kind != core::LinkKind::Use) continue;
      auto it = only_skeleton.find(l.dst_block);
      if (it == only_skeleton.end() || !it->second || !changed.contains(l.src_block) || answered.contains(l.dst_block)) continue;
      if (!core::in_scope(limit, l.dst_block) || !skeletons_said.insert(l.dst_block).second) continue;
      ask_block(l.dst_block, fmt::format("its code is still the generated skeleton and {} uses it", l.src_block), "the program");
    }
  };
  // "Auto" ([agents] auto_approve): a proposed change is approved at once and the descent goes
  // back to the orchestrator, which now finds the unfrozen api/ in its scope. At most 3 per run.
  int auto_approved = 0;
  auto auto_approve = [&](const std::string& change) -> bool {
    if (!cfg_.auto_approve || auto_approved >= 3) return false;
    auto a = approve(change);
    if (!a) {
      m.note(id, fmt::format("auto-approval of {} failed: {}", change, shorten(a.error().message, 200)));
      return false;
    }
    ++auto_approved;
    card_changed(change, "");
    m.note(id, change + " approved automatically (auto_approve)");
    m.say(fmt::format("{}: {} approved automatically", id, change));
    current = "root";
    return true;
  };
  // Auto approves a worker's card diff in its own run, which goes on with the new card (ADR 0026).
  auto approve_now = [&](const std::string& block) -> LeafToolHost::ApproveNow {
    if (!cfg_.auto_approve) return {};
    return [&, block](const std::string& reason, const std::string& diff) -> kk::Result<std::string> {
      if (auto_approved >= 3) return kk::fail("auto", "three changes were approved automatically in this run already");
      if (auto out = outside_limit(diff); !out.empty()) {
        return kk::fail("scope", fmt::format("the human limited this ticket to {}: the cards of {} may not change", limit_text, out));
      }
      auto c = propose_change(root_, "worker " + id, shorten(reason.empty() ? "contract change requested by the worker" : reason, 200), diff);
      if (!c) return std::unexpected(c.error());
      auto a = approve(c->id);
      if (!a) {
        m.note(id, fmt::format("auto-approval of {} failed: {}", c->id, shorten(a.error().message, 200)));
        return std::unexpected(a.error());
      }
      ++auto_approved;
      card_changed(c->id, block);
      m.note(id, fmt::format("{} approved automatically (auto_approve); the worker of {} goes on in the same run", c->id, block));
      m.say(fmt::format("{}: {} approved automatically", id, c->id));
      m.reindex();
      if (block == "root") {  // the repair agent works on every block (docs/adr/0085)
        return fmt::format("{} approved automatically (Auto): the cards read as you asked and the api/ of their blocks is unfrozen. Go on.", c->id);
      }
      std::string card;
      {
        std::lock_guard lk(m.mu);
        auto v = m.idx->view(block, 2);
        card = v ? *v : "";
      }
      std::string written;
      for (const auto& line : core::split(*a, '\n')) {
        if (core::contains(line, "written to api/") || core::contains(line, ": declared `")) written += line + "\n";
      }
      // An imported block has headers, not api/, and a change of it may only give it files (ADR 0027).
      auto now = m.schema();
      const auto* nb = now ? now->find(block) : nullptr;
      if (nb != nullptr && nb->external()) {
        return fmt::format("{} approved automatically (Auto). The card of {} now reads:\n{}\n{}The headers of this block are "
                           "unfrozen for this change and every file of its card (a new one too) is writable: add the "
                           "declarations the card names, if any, do your part and report done (api=changed only when you "
                           "changed a declaration of a header). Other blocks of the change are sent after yours.",
                           c->id, block, card, written.empty() ? "" : "Written by the program:\n" + written);
      }
      if (now && Impl::flat(*now)) {
        return fmt::format("{} approved automatically (Auto). The card of {} now reads:\n{}\nBring the files of the block in line with it and report "
                           "done when the tests pass. Other blocks of the change are sent after yours.",
                           c->id, block, card);
      }
      return fmt::format("{} approved automatically (Auto). The card of {} now reads:\n{}\n{}api/ is unfrozen for this change: "
                         "bring it in line with the card, then the impl, and report done with api=changed when the tests "
                         "pass. Other blocks of the change are sent after yours.",
                         c->id, block, card, written.empty() ? "" : "Written by the program:\n" + written);
    };
  };
  auto read_plan = [](const json& in) {
    std::deque<PlanStep> out;
    if (in.contains("next") && in["next"].is_array()) {
      for (const auto& st : in["next"]) {
        if (st.is_object()) out.push_back({sget(st, "block"), sget(st, "difficulty"), sget(st, "why")});
      }
    }
    return out;
  };
  auto plan_text = [](const std::deque<PlanStep>& steps) {
    std::vector<std::string> parts;
    for (const auto& st : steps) parts.push_back(st.block + " (" + st.difficulty + ")");
    return core::join(parts, ", ");
  };
  // Sends the next block of the plan, as if the orchestrator dispatched it.
  auto start_step = [&]() {
    auto st = plan.front();
    plan.pop_front();
    ++plan_no;
    m.trail(id, level_entry(0, "orchestrator",
                            {{"at", "root"}, {"pick", st.block}, {"difficulty", st.difficulty}, {"why", shorten(st.why, 160)},
                             {"plan", fmt::format("{}/{}", plan_no, plan_total)}}));
    m.say(fmt::format("plan {}/{}: {}", plan_no, plan_total, st.block));
    difficulty = st.difficulty;
    plan_why = st.why;
    current = st.block;
  };
  // Blocks the approved changes of this ticket change in their cards that no run of the ticket
  // finished: a plan that skipped one goes back to the orchestrator instead of closing.
  auto scope_not_done = [&]() {
    std::set<std::string> done(done_blocks.begin(), done_blocks.end());
    if (auto tk = m.tickets.load(id)) {
      for (const auto& r : tk->result) {
        if (r.key != "fix" && r.key != "files") continue;
        auto colon = r.text.find(':');
        if (colon != std::string::npos) done.insert(r.text.substr(0, colon));
      }
    }
    std::vector<std::string> out;
    if (auto cs = m.changes.list()) {
      for (const auto& c : *cs) {
        if (c.status.value != "approved") continue;
        auto from = core::split_ws(c.from.value);
        if (std::find(from.begin(), from.end(), id) == from.end()) continue;
        std::string at;
        for (const auto& d : c.diff) {
          if (d.text.starts_with("@block ")) {
            at = std::string(core::trim(std::string_view(d.text).substr(7)));
            continue;
          }
          if (at.empty() || is_const_line(d.text) || done.contains(at)) continue;
          if (std::find(out.begin(), out.end(), at) == out.end()) out.push_back(at);
        }
      }
    }
    return out;
  };
  // One agent makes the project whole (docs/adr/0085): it works on all blocks at once, the program checks after each
  // session, a session without progress goes to a stronger model. Sets `v` to what the last check says; returns the
  // ticket when it ends here (stopped, or a card change waits for a human).
  auto repair = [&](Impl::Verdict& v, bool build_ticket, const std::string& why) -> std::optional<kk::Result<std::string>> {
    m.set_status(id, core::TicketStatus::Fixing);
    std::string tier = m.tier_for("repair", m.tier_for("worker", "medium"));
    std::string history;
    // First what needs no model (docs/adr/0088); a ticket the human limited to blocks keeps the others as they are.
    for (int n = 0; n < 3 && limit.empty() && !v.open.empty(); ++n) {
      auto now = m.schema();
      if (!now) break;
      const auto fixed = fix_simple(*now, v.run);
      if (fixed.empty()) break;
      const auto what = core::join(fixed, "; ");
      m.note(id, "repaired without a model: " + shorten(what, 400));
      m.say(fmt::format("{}: repaired without a model: {}", id, shorten(what, 200)));
      done_lines.push_back({"fix", "program: " + shorten(what, 400), {}, 0});
      auto run = m.tests->check_project();
      m.reindex();
      if (core::cancel_requested()) return stopped("repair", "root");
      if (!run) {
        v.open = {"the project could not be checked: " + run.error().message};
        break;
      }
      v = m.judge(*run, before, limit, changed_blocks(), api_changed, build_ticket);
    }
    for (int n = 0; n < 3 && repairs < kMaxRepairs && !v.open.empty(); ++n) {
      if (core::cancel_requested()) return stopped("repair", "root");
      ++repairs;
      m.say(fmt::format("{}: repair {}: {} thing(s) to fix in {} block(s), tier {}", id, repairs, v.open.size(), v.run.broken.size(), tier));
      auto lo = m.run_repair(id, v, limit, tier, repairs, why, missing_headers, history, approve_now("root"));
      total += lo.tokens;
      cost += lo.cost;
      if (lo.status == "cancelled") return stopped("repair", "root");
      m.trail(id, level_entry(0, "repair", {{"at", "root"}, {"model", tier}, {"attempt", std::to_string(repairs)}, {"outcome", lo.status}}));
      const std::string said = lo.fix.empty() ? lo.cause : lo.fix;
      if (!lo.files.empty()) {
        done_lines.push_back({"fix", "repair: " + (said.empty() ? lo.status : said), {}, 0});
        done_lines.push_back({"files", "repair: " + lo.files, {}, 0});
      }
      if (!said.empty()) answer_fact("repair", lo.status, said);
      for (const auto& b : core::split(lo.api, ',')) {
        if (!core::trim(b).empty()) api_changed.emplace(core::trim(b));
      }
      if (!lo.proposal.empty()) {
        const auto diff = core::join(lo.proposal, "\n");
        auto out = outside_limit(diff);
        auto c = out.empty() ? propose_change(root_, "repair " + id, shorten(lo.cause.empty() ? "asked by the repair of the build" : lo.cause, 200), diff)
                             : kk::Result<core::Change>(kk::fail("scope", fmt::format("the cards of {} are outside the scope {} the human gave", out, limit_text)));
        if (!c || !auto_approve(c->id)) {
          return finish(core::TicketStatus::Escalated,
                        {{"status", c ? "waiting" : "escalated", {}, 0},
                         {"cause", lo.cause, {}, 0},
                         {"note", c ? c->id + " needs human approval (karkas approve " + c->id + ")" : "the change of the cards is not applicable: " + c.error().message, {}, 0}});
        }
      }
      const auto was = v.all();
      auto run = m.tests->check_project();
      m.reindex();
      if (core::cancel_requested()) return stopped("repair", "root");
      if (!run) {
        v.open = {"the project could not be checked: " + run.error().message};
        break;
      }
      v = m.judge(*run, before, limit, changed_blocks(), api_changed, build_ticket);
      if (v.open.empty()) break;
      if (lo.status == "unavailable") {
        v.open.push_back("the repair agent did not answer: " + shorten(lo.cause, 400));
        break;
      }
      const bool progress = made_progress(was, v.all());
      history += fmt::format("session {} ({}): {} - {}; files: {}\n", repairs, tier, lo.status, shorten(said, 400), lo.files.empty() ? "none" : lo.files);
      if (progress) continue;
      auto up = next_tier(cfg_, tier);
      if (up.empty() || cfg_.tier(up) == nullptr) break;
      m.say(fmt::format("{}: the repair made no progress, {} -> {}", id, tier, up));
      tier = up;
    }
    current = "root";
    return std::nullopt;
  };
  // The end of a ticket whose work is done: closed only when the whole project builds, nothing that was whole before
  // fails, and the blocks it changed make the calls of their cards. What is left goes to the repair agent once.
  // Then the designer looks at the program (docs/adr/0093): a ticket that changed blocks, not given to another agent by the human.
  // What it finds is fixed, and the project is checked again before the ticket closes.
  auto close = [&](std::vector<core::ResultLine> lines, bool build_ticket = false) -> kk::Result<std::string> {
    bool looked = !cfg_.designer_on || !(agent.empty() || agent == "worker") || done_blocks.empty();
    std::vector<core::ResultLine> checked;  // what the last check of the whole project said
    for (;;) {
      checked.clear();
      if (whole && before.known) {
        m.set_status(id, core::TicketStatus::Verifying);
        auto run = m.tests->check_project();
        m.reindex();
        if (core::cancel_requested()) return stopped("", "root");
        Impl::Verdict v;
        if (run) {
          v = m.judge(*run, before, limit, changed_blocks(), api_changed, build_ticket);
        } else {
          v.open = {"the project could not be checked: " + run.error().message};
        }
        if (run && !v.open.empty()) {
          m.note(id, "not closed yet: " + shorten(core::join(v.open, "; "), 400));
          if (auto end = repair(v, build_ticket, "The blocks of this ticket are done and the ticket waits for the whole project:")) return *end;
        }
        for (std::size_t i = 0; i < v.before.size() && i < 8; ++i) checked.push_back({"note", v.before[i], {}, 0});
        if (!v.open.empty()) {
          lines.insert(lines.end(), checked.begin(), checked.end());
          for (auto& l : lines) {
            if (l.key == "status") l.text = "escalated";
          }
          lines.push_back({"cause", "not closed, this is left: " + shorten(core::join(v.open, "; "), 1200), {}, 0});
          return finish(core::TicketStatus::Escalated, std::move(lines));
        }
        checked.push_back({"verify", "the whole project: " + shorten(v.run.text, 300), {}, 0});
      }
      if (looked) break;
      looked = true;
      auto check = [&]() -> std::string {
        if (!whole || !before.known) return {};
        auto run = m.tests->check_project();
        m.reindex();
        if (!run) return "the project could not be checked: " + run.error().message;
        return core::join(m.judge(*run, before, limit, changed_blocks(), api_changed, build_ticket).open, "; ");
      };
      auto d = m.design_rounds(id, request, limit, check, approve_now("root"));
      total += d.tokens;
      cost += d.cost;
      lines.insert(lines.end(), d.lines.begin(), d.lines.end());
      if (d.cancelled) return stopped("designer", "root");
      if (!d.fixed) break;
    }
    lines.insert(lines.end(), checked.begin(), checked.end());
    return finish(core::TicketStatus::Closed, std::move(lines));
  };
  // The blocks of a plan in the order of their links: a block after the blocks it uses (docs/adr/0085).
  auto in_order = [&](std::deque<PlanStep> steps) {
    auto now = m.schema();
    if (!now) return steps;
    std::vector<std::string> ids;
    for (const auto& st : steps) ids.push_back(st.block);
    auto order = dependency_order(*now, ids);
    // The stylesheet comes after the pages and scripts whose classes it styles (docs/adr/0086).
    std::stable_partition(order.begin(), order.end(), [&](const std::string& b) { return !core::is_style_block(now->project, *now->find(b), root_); });
    if (order == ids) return steps;
    std::deque<PlanStep> out;
    for (const auto& b : order) {
      auto it = std::find_if(steps.begin(), steps.end(), [&](const PlanStep& st) { return st.block == b; });
      out.push_back(*it);
      steps.erase(it);
    }
    m.note(id, "the plan in the order of the links: " + core::join(order, ", "));
    return out;
  };
  // After a finished leaf of a feature: the next block of the plan, the end of the plan, or the
  // orchestrator. Returns the finished ticket when the plan closes it.
  auto after_done = [&]() -> std::optional<kk::Result<std::string>> {
    // The named agent did the request: its ticket is over without one more decision (docs/adr/0072).
    if (!planned && agent.empty()) {
      current = "root";
      return std::nullopt;
    }
    if (!plan.empty()) {
      start_step();
      return std::nullopt;
    }
    planned = false;
    if (auto missing = scope_not_done(); !missing.empty()) {
      m.note(id, "the plan is done, but the approved changes of this ticket also change " + core::join(missing, ", ") +
                     ": back to the orchestrator");
      current = "root";
      return std::nullopt;
    }
    ask_skeletons();
    if (!asked.empty()) {
      m.note(id, "the plan is done, but other blocks are still asked for something: back to the orchestrator: " + shorten(asked_text("; "), 300));
      current = "root";
      return std::nullopt;
    }
    const std::string why = agent.empty() ? std::string("the planned blocks are done") : "the " + agent + " did the request";
    m.trail(id, level_entry(0, "orchestrator", {{"at", "root"}, {"outcome", "closed"}, {"why", why}}));
    return close({{"status", "done", {}, 0}, {"note", why + ": " + core::join(done_blocks, ", "), {}, 0}});
  };
  // A plan that waited for a human's approval goes on after it (the orchestrator is not asked again).
  auto plan_file = m.root / ".karkas" / "tickets" / (id + ".plan.json");
  if (std::error_code ec; fs::exists(plan_file, ec)) {
    auto j = json::parse(core::read_file(plan_file).value_or("{}"), nullptr, false);
    auto change = j.is_object() ? sget(j, "change") : std::string();
    auto c = change.empty() ? kk::Result<core::Change>(kk::fail("plan", "none")) : m.changes.load(change);
    if (c && c->status.value == "approved" && !bug) {
      plan = in_order(read_plan(j));
      planned = !plan.empty();
      plan_total = static_cast<int>(plan.size());
      if (planned) {
        m.note(id, change + " approved: the plan goes on with " + plan_text(plan));
        start_step();
      }
    }
    if (!c || c->status.value != "pending") fs::remove(plan_file, ec);
  }
  // A scoped ticket's first run starts at its block: no orchestrator decision is needed to pick it
  // (deterministic first, 0.2); later runs and anything that comes back up go to the orchestrator,
  // which may pick only inside the scope. Several blocks, or an agent the human named, are the orchestrator's
  // to place first (docs/adr/0072).
  if (limit.size() == 1 && agent.empty() && !planned &&
      std::none_of(t->trail.begin(), t->trail.end(), [](const core::TrailEntry& e) { return e.type == core::TrailEntry::Type::Level; })) {
    m.trail(id, level_entry(0, "human", {{"at", "root"}, {"pick", limit.front()}, {"why", "the human limited the request to this block"}}));
    m.say(fmt::format("{}: scoped to {}", id, limit_text));
    current = limit.front();
  }
  // One agent does the ticket over all its blocks (docs/adr/0092): no orchestrator, no session per block. Returns the ticket when it
  // ends here; nothing when the agent could not do it, and the orchestrator takes over with what it said.
  auto by_one = [&](const std::vector<std::string>& blocks, const std::string& tier, const std::string& plan_words) -> std::optional<kk::Result<std::string>> {
    one_tried = true;
    m.set_status(id, core::TicketStatus::Fixing);
    std::string history;
    const std::string what = (bug ? "Find and fix the cause of the bug in the ticket. First add a test that reproduces it.\n" : "Do what the ticket asks for, in every block it touches.\n") +
                             request + (plan_words.empty() ? "" : "\nThe plan:\n" + plan_words);
    std::vector<std::string> fixes;
    for (int n = 1; n <= 4; ++n) {
      if (core::cancel_requested()) return stopped("builder", "root");
      m.say(fmt::format("{}: one agent for {}, session {}, tier {}", id, blocks.empty() ? std::string("the whole project") : core::join(blocks, ", "), n, tier));
      auto lo = m.run_builder(id, what, blocks, tier, n, history, false, approve_now("root"));
      total += lo.tokens;
      cost += lo.cost;
      if (lo.status == "cancelled") return stopped("builder", "root");
      m.trail(id, level_entry(0, "builder", {{"at", "root"}, {"model", tier}, {"attempt", std::to_string(n)}, {"outcome", lo.status}}));
      m.reindex();
      const std::string said = lo.fix.empty() ? lo.cause : lo.fix;
      if (!lo.files.empty()) {
        done_lines.push_back({"files", "builder: " + lo.files, {}, 0});
        if (auto now = m.schema()) {
          for (const auto& b : now->blocks) {
            const auto wrote = [&](const std::string& f) { return core::trim(f).starts_with(b.dir + "/"); };
            const auto files = core::split(lo.files, ',');
            if (!b.has_code() || std::none_of(files.begin(), files.end(), wrote)) continue;
            if (std::find(done_blocks.begin(), done_blocks.end(), b.id) == done_blocks.end()) done_blocks.push_back(b.id);
          }
        }
      }
      if (!said.empty()) answer_fact("builder", lo.status, said);
      if (!lo.proposal.empty()) {
        const auto diff = core::join(lo.proposal, "\n");
        auto outside = outside_limit(diff);
        auto c = outside.empty() ? propose_change(root_, "builder " + id, shorten(lo.cause.empty() ? "asked by the builder" : lo.cause, 200), diff)
                                 : kk::Result<core::Change>(kk::fail("scope", fmt::format("the cards of {} are outside the scope {} the human gave", outside, limit_text)));
        if (c && auto_approve(c->id)) {
          history += fmt::format("session {}: asked for {}, which is approved: the cards read so now\n", n, c->id);
          continue;
        }
        return finish(core::TicketStatus::Escalated,
                      {{"status", c ? "waiting" : "escalated", {}, 0},
                       {"cause", lo.cause, {}, 0},
                       {"note", c ? c->id + " needs human approval (karkas approve " + c->id + ")" : "the change of the cards is not applicable: " + c.error().message, {}, 0}});
      }
      if (lo.status == "unavailable") {
        return finish(core::TicketStatus::Escalated, {{"status", "escalated", {}, 0}, {"cause", "no agent answered: " + shorten(lo.cause, 400), {}, 0}});
      }
      if (lo.status == "done" || lo.status == "fixed") {
        if (cfg_.done_needs_change && done_blocks.empty()) {
          m.note(id, "one agent reported " + lo.status + " but changed no file: the orchestrator decides");
          return std::nullopt;
        }
        done_lines.push_back({"fix", "builder: " + said, {}, 0});
        if (auto now = m.schema()) {
          for (const auto& b : done_blocks) {  // the history of the cards (3.10); a shared card takes none (E08)
            const auto* card = now->find(b);
            if (card == nullptr || (card->kind != core::BlockKind::Leaf && card->kind != core::BlockKind::Entry)) continue;
            if (auto own = core::load_block_file(now->block_dir(b) / "block.ksl", b)) {
              own->add_hist(id, shorten(lo.cause.empty() ? lo.fix : lo.cause + " -> " + lo.fix, 120));
              (void)core::write_file(now->block_dir(b) / "block.ksl", core::write_block(*own));
            }
          }
        }
        for (const auto& [blk, need] : lo.left) {
          if (!core::in_scope(blocks, blk)) ask_block(blk, need, "the builder");
        }
        if (!asked.empty()) {
          m.note(id, "its blocks are done, others are asked for something: the orchestrator goes on: " + shorten(asked_text("; "), 300));
          return std::nullopt;
        }
        return close({{"status", bug ? "fixed" : "done", {}, 0}, {"note", "one agent did it: " + core::join(done_blocks, ", "), {}, 0}});
      }
      if (lo.status != "unfinished") break;  // it says why it cannot
      history += fmt::format("session {} ({}): ended on a limit ({}); files: {}\n", n, tier, shorten(lo.cause, 200), lo.files.empty() ? "none" : lo.files);
      if (lo.files.empty()) break;
    }
    m.note(id, "one agent did not do it: the orchestrator takes over");
    return std::nullopt;
  };
  // A ticket that asks for the build of a project that does not build, or whose code leaves out calls of its cards: no
  // orchestrator picks a block for it, one agent gets all of it (docs/adr/0085).
  if (const auto wanted_build = agent.empty() ? build_ask(request) : BuildAsk::No; wanted_build != BuildAsk::No && before.known && !planned) {
    auto v = m.judge(first, before, limit, {}, {}, true);
    if (!v.open.empty()) {
      m.note(id, "the ticket asks for the build: one agent repairs all blocks, no orchestrator");
      if (auto end = repair(v, true, "The ticket asks for a project that builds:")) return *end;
      const bool built = v.open.empty();
      if (built && wanted_build == BuildAsk::Also) {
        before = baseline_of(v.run);
        before.pages = m.page_faults();
        m.note(id, "the whole project builds now; the rest of the request goes to the orchestrator");
        current = limit.size() == 1 ? limit.front() : "root";
      } else {
        std::vector<core::ResultLine> lines = {{"status", built ? "fixed" : "escalated", {}, 0}};
        for (std::size_t i = 0; i < v.before.size() && i < 8; ++i) lines.push_back({"note", v.before[i], {}, 0});
        if (built) {
          lines.push_back({"verify", "the whole project: " + shorten(v.run.text, 300), {}, 0});
        } else {
          lines.push_back({"cause", "the build is not whole, this is left: " + shorten(core::join(v.open, "; "), 1200), {}, 0});
        }
        return finish(built ? core::TicketStatus::Closed : core::TicketStatus::Escalated, std::move(lines));
      }
    }
  }
  const bool one_agent = whole && before.known && agent.empty();
  if (one_agent && !planned && current == "root" && limit.size() != 1) {
    if (const auto tier = m.one_session(*s0, limit)) {
      if (auto end = by_one(limit, *tier, "")) return *end;
    }
  }
  std::set<std::string> stale_project_tests_checked;
  for (int guard = 0; guard < 30; ++guard) {
    if (core::cancel_requested()) return stopped("", current);
    auto s = m.schema();
    if (!s) return std::unexpected(s.error());
    auto ticket = m.tickets.load(id);
    if (!ticket) return std::unexpected(ticket.error());
    if (current != "root" && !core::in_scope(limit, current)) {
      // Going up past the scope (not_here twice on its level): the orchestrator decides, inside the scope.
      m.note(id, fmt::format("{} is outside the scope {} the human gave: back to the orchestrator", current, limit_text));
      current = "root";
    }
    const core::Block* b = current == "root" ? nullptr : s->find(current);
    if (current != "root" && b == nullptr) return kk::fail("ticket", "unknown block " + current);

    if (b != nullptr && (agent == "tester" || agent == "architect")) {
      // The agent the human named takes the request at the block the orchestrator picked (docs/adr/0072).
      m.set_status(id, core::TicketStatus::Fixing);
      const bool group = b->kind == core::BlockKind::Group;
      m.say(fmt::format("{}: the {} of {} takes the request", id, agent, current));
      LeafOutcome lo;
      if (agent == "architect") {
        lo = m.run_architect(current, id);
      } else {
        const std::string job =
            "The human gave the request of the ticket to you, the tester of this block. Write or correct the tests it asks for; keep "
            "every other test and never weaken what one checks. Run test() and report done when the tests pass. When a test is right "
            "and fails because the code breaks what it checks, keep the test and report done with the failure in cause: you do not "
            "change code.";
        lo = b->external() ? m.run_behavior_tester(current, id, fmt::format("Ticket {}: {}\n{}", id, ticket->task.set ? ticket->task.value : ticket->symptom.value, job))
                           : m.run_tester(current, id, group, job);
      }
      total += lo.tokens;
      cost += lo.cost;
      if (lo.status == "cancelled") return stopped(agent, current);
      m.trail(id, level_entry(core::trail_level(current), agent,
                              {{"at", current}, {"model", lo.tier}, {"attempt", "1"}, {"outcome", lo.status}}));
      m.reindex();
      if (!lo.proposal.empty()) {
        // The architect met a frozen api/: its change goes the way of every other one.
        const auto diff = core::join(lo.proposal, "\n");
        auto out = outside_limit(diff);
        auto c = out.empty() ? propose_change(root_, "architect " + id, shorten(lo.cause.empty() ? "asked by the architect" : lo.cause, 200), diff)
                             : kk::Result<core::Change>(kk::fail("scope", fmt::format("the cards of {} are outside the scope {} the human gave", out, limit_text)));
        if (c && auto_approve(c->id)) continue;
        return finish(core::TicketStatus::Escalated,
                      {{"status", c ? "waiting" : "escalated", {}, 0},
                       {"cause", lo.cause, {}, 0},
                       {"note", c ? c->id + " needs human approval (karkas approve " + c->id + ")" : "the architect's change is not applicable: " + c.error().message, {}, 0}});
      }
      const std::string what = shorten(lo.fix.empty() ? lo.cause : lo.fix, 300);
      bool good = lo.status == "done" || lo.status == "fixed";
      std::string verify, next;
      if (agent == "architect") {
        auto now = m.schema();
        auto card_issues = now ? core::check_schema(*now) : std::vector<core::Issue>{};
        good = good && now && !core::has_errors(card_issues);
        verify = !now ? now.error().message : core::has_errors(card_issues) ? shorten(issues_text(card_issues), 300) : "the schema has no errors";
        next = good ? "review the cards and api/, then karkas approve api " + current : "correct the cards, then karkas approve api " + current;
      } else {
        auto tr = m.tests->build_and_test({current});
        verify = tr ? shorten(tr->text, 300) : tr.error().message;
        if (good && !(tr && tr->ok)) {
          good = false;
          next = "the new tests fail: give the ticket to the worker when the code is wrong (karkas ticket run " + id +
                 " --agent worker --note \"...\"), or correct the test";
        }
      }
      if (good) {
        done_lines.push_back({"fix", current + ": " + what, {}, 0});
        if (!lo.files.empty()) done_lines.push_back({"files", current + ": " + lo.files, {}, 0});
        done_lines.push_back({"verify", current + ": " + verify, {}, 0});
        if (!next.empty()) done_lines.push_back({"note", next, {}, 0});
        done_blocks.push_back(current);
        answered[current] = "done: " + shorten(what, 160);
        answer_fact(current, lo.status, what);
        if (auto fin = after_done()) return *fin;
        continue;
      }
      std::vector<core::ResultLine> lines = {{"status", "escalated", {}, 0}};
      if (!lo.cause.empty()) lines.push_back({"cause", lo.cause, {}, 0});
      if (!lo.fix.empty()) lines.push_back({"fix", lo.fix, {}, 0});
      if (!lo.files.empty()) lines.push_back({"files", lo.files, {}, 0});
      lines.push_back({"verify", verify, {}, 0});
      lines.push_back({"note", next.empty() ? fmt::format("the {} of {} did not finish the request", agent, current) : next, {}, 0});
      return finish(core::TicketStatus::Escalated, lines);
    }

    if (current == "root" || b->kind == core::BlockKind::Group) {
      bool orch = current == "root";
      if (orch && ++root_visits > kMaxRootVisits) {
        m.note(id, fmt::format("the orchestrator decided {} times in one run without an end", kMaxRootVisits));
        return finish(core::TicketStatus::Escalated,
                      {{"status", "escalated", {}, 0},
                       {"note", "the descent did not converge in one run; the earlier descents are in the path view (karkas ticket show " + id + " --path --at root)", {}, 0}});
      }
      std::string role = orch ? "orchestrator" : "navigator";
      std::string tier = orch ? m.tier_for("orchestrator", "strong", "")
                              : (m.navigator_tier.contains(current) ? m.navigator_tier[current]
                                                                    : m.tier_for("navigator", "medium", current));
      // A cheaper orchestrator whose change or block came back decides again a tier higher (ADR 0029).
      if (orch && escalate_orch) {
        if (auto up = next_tier(cfg_, tier); !up.empty()) {
          if (!escalation_said) {
            m.note(id, fmt::format("the orchestrator decides on tier {} from here (was {}): a decision of it came back", up, tier));
            escalation_said = true;
          }
          tier = up;
        }
      }
      // A decision below the strongest tier gets its change reviewed by the leaves it touches.
      const bool weaker_orchestrator = orch && !next_tier(cfg_, tier).empty();
      AgentSpec spec;
      spec.role = orch ? Role::Orchestrator : Role::Navigator;
      spec.role_name = role;
      spec.block = current;
      spec.ticket = id;
      spec.tier = tier;
      spec.system_text = m.prompt(role, {{"block", current}});
      spec.context_text = m.context_for(spec.role, current);
      std::string decide;
      if (!orch) {
        decide = "\nDecide: dispatch to a child or report not_here.";
      } else if (!done_blocks.empty()) {
        decide = fmt::format("\nFinished in this run: {}. Decide: dispatch the next block that still has to change for "
                             "this ticket, or close with verdict done when the whole request is in place (escalate if "
                             "only a human can go on).",
                             core::join(done_blocks, ", "));
      } else {
        decide = "\nDecide: dispatch, propose_change, escalate or close.";
      }
      // Is the last result still about the project as it is? Its advice ("a human adds X")
      // may be done already: the state fingerprint tells.
      if (orch && root_visits == 1 && !ticket->result.empty()) {
        std::string last_state;
        for (const auto& r : ticket->result) {
          if (r.key == "status") last_state.clear();
          if (r.key == "state") last_state = r.text;
        }
        if (last_state.empty()) {
          decide += "\nThe last result comes from an older run without a state fingerprint: check the current status of "
                    "the blocks it names before you act on its advice.";
        } else if (last_state != m.state_hash()) {
          decide += "\nThe cards or api/ changed since the last result: its advice may be done or outdated; check the "
                    "current status of the blocks it names before you act on it.";
        } else {
          decide += "\nNothing changed in the cards or api/ since the last result.";
        }
        if (force) {
          decide += "\nThe human ran this ticket again on purpose (--force): the last result's conclusion did not convince "
                    "them. Check the current status yourself before you repeat it.";
        }
      }
      // The agreed scope of a feature: the approved changes of this ticket, their reasons and
      // blocks. A worker's "other blocks need X" is checked against it, not taken as an order.
      if (orch) {
        if (auto cs = m.changes.list()) {
          std::string scope;
          for (const auto& c : *cs) {
            if (c.status.value != "approved") continue;
            auto from = core::split_ws(c.from.value);
            if (std::find(from.begin(), from.end(), id) == from.end()) continue;
            std::vector<std::string> blocks;
            for (const auto& d : c.diff) {
              if (d.text.starts_with("@block ")) blocks.push_back(std::string(core::trim(std::string_view(d.text).substr(7))));
            }
            scope += fmt::format("\n- {} ({}): {}", c.id, core::join(blocks, ", "), shorten(c.reason.value, 200));
          }
          if (!scope.empty()) {
            decide += "\nApproved changes of this ticket (the agreed scope; a block outside it needs a reason in the ticket, "
                      "not only a worker's guess):" + scope;
          }
        }
      }
      if (orch && !done_blocks.empty()) ask_skeletons();
      if (orch && !asked.empty()) {
        decide += "\nThe request does not work yet, say the blocks done in this run; still asked of other blocks:\n- " + asked_text("\n- ") +
                  "\nDispatch them (a block done before may be sent again for this; its worker reads what is asked), or close when it is "
                  "in place already or the request does not need it.";
      }
      if (orch && !plan.empty()) {
        decide += "\nPlanned and not sent yet: " + plan_text(plan) + " (a new dispatch replaces the plan; list them in next to keep them).";
      }
      if (orch && !behavior_failure.empty() && behavior_failure.starts_with("The behaviour test is in doubt")) {
        decide += "\n" + behavior_failure +
                  "\nClose with verdict done when the facts show the request is in place, or escalate for a human to check "
                  "the test.";
        behavior_failure.clear();
      }
      if (orch && !behavior_failure.empty()) {
        decide += "\n" + behavior_failure +
                  "\nDispatch the block whose code must change — a block done in this run may get it once more, with the test's "
                  "output as its task (the test stays as it is; its worker can run it with test()) — or escalate when the test is "
                  "what is wrong.";
        behavior_failure.clear();
      }
      if (orch && !behavior_passed.empty()) {
        decide += "\n" + behavior_passed + " Close the ticket when the whole request is in place.";
        behavior_passed.clear();
      }
      if (orch && !build_failure.empty()) {
        decide += "\n" + build_failure +
                  "\nDispatch the block whose files must change (a block done in this run may get it once more; its worker "
                  "gets these errors as its task), or escalate when no block's code can fix them.";
        build_failure.clear();
      }
      if (orch && behavior_fixes > 0 && behavior_failure.empty() && !behavior_retask.empty()) {
        decide += fmt::format("\nThe behaviour test still fails: {} more send(s) to fix it, each with a stronger model and the "
                              "test's output. Put the cause you see into why (the file, the condition, what to change): the worker "
                              "reads only its block.",
                              behavior_fixes);
      }
      if (orch && !review_gaps.empty()) {
        decide += "\nThe blocks of your change found gaps; it was set aside. Propose it again with them closed:\n- " + review_gaps;
        review_gaps.clear();
      }
      if (!answered.empty()) {
        decide += "\nAlready answered in this run (do not send them the ticket again):";
        for (const auto& [blk, why] : answered) decide += "\n- " + blk + ": " + why;
      }
      // The blocks the code index finds for the words of the ticket (ADR 0028): on a big imported project
      // the orchestrator otherwise viewed whole groups to find the place (Endless Sky: 157K characters).
      std::string likely;
      if (orch && root_visits == 1 && done_blocks.empty() && limit.empty()) {  // a scoped ticket names its place
        std::lock_guard lk(m.mu);
        auto found = m.idx->locate(ticket->symptom.set ? ticket->symptom.value : ticket->task.value, kLikelyBlocks);
        if (found.starts_with("@locate")) {
          likely = "\n--- blocks the code index finds for the words of the ticket (a hint, not a decision)\n" +
                   found.substr(found.find('\n') + 1);
        }
      }
      if (orch && !limit.empty()) {
        if (root_visits == 1 && done_blocks.empty()) likely = selection_text(*s, limit);
        decide += fmt::format("\nThe human limited this ticket to {} and the blocks inside: dispatch only those, and a change may touch "
                              "only their cards (and add blocks inside them); escalate when the request needs a block outside, and name it.",
                              limit_text);
      }
      if (orch && !agent.empty()) {
        decide += agent == "worker"
                      ? "\nThe human asked for the worker by name: dispatch the block with code (never a group) whose worker takes the request."
                  : agent == "tester"
                      ? "\nThe human asked for the tester by name: dispatch the leaf whose tests the request is about (a group for the "
                        "integration tests of its blocks). Its tester takes the request and changes tests only."
                      : "\nThe human asked for the architect by name: dispatch the group (or the leaf) whose design the request is about. "
                        "Its architect changes the cards and the api/ inside it and writes no code.";
        decide += fmt::format(" Put into why what the request means there{}. The ticket ends when the {} is done.",
                              bug ? "" : "; more blocks go into next", agent);
      }
      spec.task_text = core::path_view(*ticket, current) + likely + decide;
      spec.max_steps = orch ? cfg_.max_steps_orchestrator : cfg_.max_steps_navigator;
      spec.max_tokens = cfg_.max_tokens_per_run;
      spec.timeout = std::chrono::seconds(cfg_.run_timeout_s);
      auto cbs = m.callbacks(id, &answered);
      cbs.plans = orch && !bug;
      cbs.limit = limit;
      if (orch && !agent.empty()) cbs.unfit = unfit;
      if (orch && !limit.empty()) {
        cbs.check_change = [&, base = cbs.check_change](const std::string& diff) -> std::string {
          if (auto out = outside_limit(diff); !out.empty()) {
            return fmt::format("the human limited this ticket to {}, the cards of {} are outside; do it inside, or escalate and name what "
                               "must change there",
                               limit_text, out);
          }
          return base ? base(diff) : std::string();
        };
      }
      cbs.analyzer = m.analyzer;
      SchemaToolHost host(*m.idx, spec.role, current, std::move(cbs));
      auto res = m.runner().run(spec, host);
      total += res.tokens;
      cost += res.cost;
      if (res.outcome == "cancelled") return stopped(role, current);
      auto in = json::parse(res.terminal_input.empty() ? "{}" : res.terminal_input, nullptr, false);
      int level = core::trail_level(current);
      if (res.terminal_tool == "dispatch") {
        std::string pick = sget(in, "block");
        std::vector<core::Attr> attrs = {{"at", current},
                                         {"suspect", core::join(sarr(in, "suspect"), ",")},
                                         {"ruled_out", core::join(sarr(in, "ruled_out"), ",")},
                                         {"pick", pick},
                                         {"difficulty", sget(in, "difficulty")},
                                         {"why", shorten(sget(in, "why"), 160)}};
        if (orch) {
          // A new decision of the orchestrator replaces any plan; `next` makes the new one.
          plan = bug ? std::deque<PlanStep>{} : read_plan(in);
          if (!plan.empty()) {
            plan.push_front({pick, sget(in, "difficulty"), sget(in, "why")});
            plan = in_order(std::move(plan));
            if (plan.front().block != pick) {
              pick = plan.front().block;
              for (auto& a : attrs) {
                if (a.key == "pick") a.value = pick;
                if (a.key == "difficulty") a.value = plan.front().difficulty;
                if (a.key == "why") a.value = shorten(plan.front().why, 160);
              }
              in["difficulty"] = plan.front().difficulty;
              in["why"] = plan.front().why;
            }
            plan.pop_front();
          }
          planned = !plan.empty();
          plan_why = sget(in, "why");
          plan_no = 1;
          plan_total = 1 + static_cast<int>(plan.size());
          if (planned) {
            attrs.push_back({"plan", fmt::format("1/{}", plan_total)});
            attrs.push_back({"then", core::join([&] {
                               std::vector<std::string> names;
                               for (const auto& st : plan) names.push_back(st.block);
                               return names;
                             }(), ",")});
          }
        }
        m.trail(id, level_entry(level, role, attrs), sarr(in, "new_facts"));
        m.say(fmt::format("{} {} -> {}", role, current, pick));
        // Team mode (docs/adr/0065): a block a member owns is theirs to change; the ticket goes to them with its
        // path and facts, and waits as delegated.
        if (auto team = core::load_team(root_); team && team->has_value()) {
          if (const auto* a = (*team)->assignment_of(pick)) {
            m.trail(id, level_entry(level + 1, "delegate", {{"at", a->block}, {"to", a->member}, {"pick", pick}}));
            m.say(fmt::format("{}: delegated to {} ({})", id, a->member, a->block));
            return finish(core::TicketStatus::Delegated,
                          {{"status", "delegated", {}, 0},
                           {"note", fmt::format("{} belongs to {}: karkas team update {} --to <their workspace> gives them the ticket", a->block,
                                                a->member, a->member),
                            {}, 0}});
          }
        }
        difficulty = sget(in, "difficulty");
        current = pick;
        continue;
      }
      if (orch && res.terminal_tool == "propose_change") {
        // The same checks as a worker's proposal (the tool already refused a bad diff).
        auto c = propose_change(root_, "orchestrator " + id, shorten(sget(in, "reason"), 200), sget(in, "diff"));
        if (!c) {
          m.note(id, "orchestrator proposal refused: " + c.error().message);
          return finish(core::TicketStatus::Escalated,
                        {{"status", "escalated", {}, 0}, {"note", "the orchestrator's change is not applicable: " + c.error().message, {}, 0}});
        }
        m.trail(id, level_entry(0, role, {{"at", "root"}, {"outcome", "change"}, {"why", shorten("proposed " + c->id, 160)}}));
        // A note that names a fn the change does not declare: the Sonnet orchestrator of Endless Sky's C2
        // wrote "fn ships_destroyed() -> int64_t" into a note only, and the panel's worker had to ask for
        // the fn and call lines. Found here without a model; the change goes back once (ADR 0029).
        if (!linted) {
          linted = true;
          if (auto gaps = fns_only_in_notes(*c, *s); !gaps.empty()) {
            (void)m.changes.set_status(c->id, "rejected");
            m.note(id, c->id + " set aside: " + shorten(core::join(gaps, "; "), 400));
            review_gaps = core::join(gaps, "\n- ");
            escalate_orch = true;
            continue;  // back to the orchestrator, which amends the change
          }
        }
        // review_changes: the leaves the change touches say whether their card is enough, before
        // anyone approves it — cheaper than a second change after a worker finds the gap. On by itself
        // when a cheaper tier than the strongest decided (ADR 0029).
        if ((cfg_.review_changes || weaker_orchestrator) && !reviewed) {
          reviewed = true;
          std::map<std::string, std::vector<std::string>> lines_of;
          std::string at;
          for (const auto& d : c->diff) {
            if (d.text.starts_with("@block ")) {
              at = d.op == '~' ? std::string(core::trim(std::string_view(d.text).substr(7))) : std::string();
              continue;
            }
            if (!at.empty()) lines_of[at].push_back(std::string(1, d.op) + " " + d.text);
          }
          std::vector<std::string> gaps;
          for (const auto& [blk, lines] : lines_of) {
            const auto* lb = s->find(blk);
            if (lb == nullptr || lb->kind != core::BlockKind::Leaf || lb->external()) continue;
            auto q = fmt::format("The ticket: {}\nThe change of your card:\n{}\nIs this card enough for your block's part of the "
                                 "ticket (the declarations your code and tests will need)? Answer \"yes\", or name the card line "
                                 "that is missing.",
                                 shorten(ticket->task.set ? ticket->task.value : ticket->symptom.value, 400), core::join(lines, "\n"));
            auto a = m.ask(blk, q, id);
            if (!core::to_lower(std::string(core::trim(a))).starts_with("yes")) gaps.push_back(blk + ": " + shorten(a, 300));
          }
          if (!gaps.empty()) {
            (void)m.changes.set_status(c->id, "rejected");
            m.note(id, c->id + " set aside after its blocks reviewed it: " + shorten(core::join(gaps, "; "), 400));
            review_gaps = core::join(gaps, "\n- ");
            escalate_orch = true;
            continue;  // back to the orchestrator, which amends the change
          }
        }
        auto steps = bug ? std::deque<PlanStep>{} : read_plan(in);
        if (auto_approve(c->id)) {
          if (!steps.empty()) {
            plan = in_order(std::move(steps));
            planned = true;
            plan_no = 0;
            plan_total = static_cast<int>(plan.size());
            start_step();
          }
          continue;
        }
        if (!steps.empty()) {
          // Kept for the run after the approval, which goes on with it.
          json pj = {{"change", c->id}, {"next", json::array()}};
          for (const auto& st : steps) pj["next"].push_back({{"block", st.block}, {"difficulty", st.difficulty}, {"why", st.why}});
          (void)core::write_file(plan_file, pj.dump(2) + "\n");
          m.note(id, "planned after the approval of " + c->id + ": " + plan_text(steps));
        }
        return finish(core::TicketStatus::Escalated,
                      {{"status", "waiting", {}, 0}, {"note", c->id + " needs human approval (karkas approve " + c->id + ")", {}, 0}});
      }
      if (orch && res.terminal_tool == "close") {
        m.trail(id, level_entry(0, role, {{"at", "root"}, {"outcome", "closed"}, {"why", shorten(sget(in, "note"), 160)}}));
        std::vector<core::ResultLine> lines = {{"status", sget(in, "verdict"), {}, 0},
                                               {"note", sget(in, "note").empty() ? "closed by the orchestrator" : sget(in, "note"), {}, 0}};
        // "Done" is checked; not a bug, a duplicate or a refusal says nothing about the code.
        if (sget(in, "verdict") != "done" && done_blocks.empty()) return finish(core::TicketStatus::Closed, std::move(lines));
        return close(std::move(lines), agent.empty() && build_ask(request) != BuildAsk::No);
      }
      if (orch && res.terminal_tool == "escalate") {
        auto why = sget(in, "note");
        m.trail(id, level_entry(0, role, {{"at", "root"}, {"outcome", "escalated"}, {"why", shorten(why, 160)}}));
        return finish(core::TicketStatus::Escalated, {{"status", "escalated", {}, 0}, {"note", why, {}, 0}});
      }
      if (!orch && res.terminal_tool == "report") {
        m.trail(id, level_entry(level, role, {{"at", current}, {"outcome", "not_here"}, {"why", shorten(sget(in, "cause"), 160)}}));
        answered[current] = "not_here: " + shorten(sget(in, "cause"), 160);
        std::string up = b->parent.empty() ? "root" : b->parent;
        if (++not_here[up] >= 2) {
          // Twice not_here on one level: go one more level up with a stronger navigator (11.3).
          auto nt = next_tier(cfg_, m.navigator_tier.contains(up) ? m.navigator_tier[up] : m.tier_for("navigator", "medium", up));
          if (!nt.empty()) m.navigator_tier[up] = nt;
          not_here[up] = 0;
          up = up == "root" ? "root" : (s->find(up) != nullptr && !s->find(up)->parent.empty() ? s->find(up)->parent : "root");
        }
        current = up;
        continue;
      }
      // No decision: stronger model for this level, then the human (11.3).
      if (!orch) {
        auto nt = next_tier(cfg_, tier);
        if (!nt.empty() && cfg_.tier(nt) != nullptr) {
          m.navigator_tier[current] = nt;
          continue;
        }
      }
      m.note(id, fmt::format("{} at {} gave no decision ({})", role, current, res.outcome));
      return finish(core::TicketStatus::Escalated, {{"status", "escalated", {}, 0}, {"note", role + " failed: " + res.outcome + " " + res.error, {}, 0}});
    }

    // A plan of several blocks in a larger project: they change together, so one agent has them all (docs/adr/0092).
    if (one_agent && !one_tried && planned && plan_no == 1 && !plan.empty()) {
      std::vector<std::string> together = {current};
      std::string words = fmt::format("- {}: {}\n", current, plan_why);
      for (const auto& st : plan) {
        if (std::find(together.begin(), together.end(), st.block) == together.end()) together.push_back(st.block);
        words += fmt::format("- {}: {}\n", st.block, st.why);
      }
      if (const auto tier = m.one_session(*s, together)) {
        plan.clear();
        planned = false;
        current = "root";
        if (auto end = by_one(together, *tier, words)) return *end;
        continue;
      }
    }

    // What this block uses does not build: its worker could neither compile nor check its part, and three stronger models
    // after it neither. The build comes first (docs/adr/0085).
    if (before.known && !before.broken.empty() && repairs == 0) {
      const auto uses = uses_of(*s, current);
      std::vector<std::string> in_way;
      for (const auto& x : before.broken) {
        if (x != current && uses.contains(x) && core::in_scope(limit, x)) in_way.push_back(x);
      }
      if (!in_way.empty()) {
        m.note(id, fmt::format("{} uses {}, which did not build before the ticket: the build is repaired first", current, core::join(in_way, ", ")));
        const auto next = current;
        auto v = m.judge(first, before, limit, {}, {}, false);
        if (auto end = repair(v, false, fmt::format("The ticket is about {}, which cannot be built or tested before the blocks it uses build:", next))) {
          return *end;
        }
        if (!v.open.empty()) {
          return finish(core::TicketStatus::Escalated,
                        {{"status", "escalated", {}, 0},
                         {"cause", fmt::format("the blocks {} uses do not build, this is left: {}", next, shorten(core::join(v.open, "; "), 1200)), {}, 0}});
        }
        before = baseline_of(v.run);
        before.pages = m.page_faults();
        current = next;
      }
    }
    // Leaf: worker with routing and escalation.
    m.set_status(id, core::TicketStatus::Fixing);
    std::string task = bug ? "Find and fix the cause of the bug in the ticket. Add a unit test that reproduces it first."
                           : "Implement the part of the ticket's change that belongs to this block. If other blocks must "
                             "change too, do not wait for them: finish this block and name them in left.";
    if (auto rt = retask.find(current); rt != retask.end()) {
      task = rt->second + "\n" + task;
      retask.erase(rt);
    } else if (!build_retask.empty()) {
      task = build_retask + "\n" + task;  // the block the orchestrator chose for a failing full build
    }
    build_retask.clear();
    if (!before.broken.empty()) {
      task += before.broken.contains(current)
                  ? "\nThis block did not build before the ticket (the errors are in the last build/test): your part includes making it build."
                  : fmt::format("\nBroken before this ticket and not yours: {}. Do not fix or work around them; a check that fails only there "
                                "does not hold your part.",
                                core::join(std::vector<std::string>(before.broken.begin(), before.broken.end()), ", "));
    }
    // A send after a failing behaviour test: the test's output with the orchestrator's why, and a stronger model
    // (Endless Sky C3: two cheap fixes missed that Actor() is empty for kills the orchestrator had explained).
    std::string fix_tier;
    behavior_fix_now = behavior_fixes > 0 && !behavior_retask.empty();
    if (behavior_fix_now) {
      task = behavior_retask + "\n" + task;
      fix_tier = behavior_fixes == 2 ? "medium" : "strong";
      if (cfg_.tier(fix_tier) == nullptr) fix_tier.clear();
      --behavior_fixes;
      if (behavior_fixes == 0) behavior_retask.clear();
    }
    if (auto a = asked.find(current); a != asked.end()) task += "\nOther blocks of this ticket need this from yours:\n- " + core::join(a->second, "\n- ");
    const auto files_before = cfg_.done_needs_change ? block_files_state(root_, *s, *b) : std::map<std::string, std::string>{};
    auto lo = m.run_worker(current, id, task, difficulty, "worker", fix_tier, approve_now(current), before);
    total += lo.tokens;
    cost += lo.cost;
    if (lo.status == "cancelled") return stopped("worker", current);
    if (lo.status == "done" || lo.status == "fixed" || lo.status == "needs_tester") {
      for (const auto& [blk, what] : lo.left) {
        if (blk != current) ask_block(blk, what, current);
      }
    }
    // A done or fixed with no file of the block changed (and no change of its card) did nothing: the orchestrator
    // hears it instead of the plan going on as if the part were in place (docs/adr/0031, bugs.txt 14).
    if (cfg_.done_needs_change && (lo.status == "done" || lo.status == "fixed") && lo.api_note.empty()) {
      auto card = core::load_block_file(s->block_dir(current) / "block.ksl", current);
      if (block_files_state(root_, *s, card ? *card : *b) == files_before) {
        const std::string said = lo.fix.empty() ? lo.cause : lo.fix;
        answer_fact(current, "not_here", "reported " + lo.status + " but changed no file of the block: " + said);
        answered[current] = "reported " + lo.status + " without changing a file: " + shorten(said, 160);
        m.note(id, fmt::format("{} reported {} but changed no file of its block: back to the orchestrator", current, lo.status));
        current = "root";
        continue;
      }
    }
    if (lo.status == "done" || lo.status == "fixed") asked.erase(current);  // its worker read what was asked of it
    // A fix worker that blames the behaviour test (it names the test's file) in a not_here found a flaw in the test,
    // not a block to go to: the behaviour tester corrects it (Endless Sky C3 run 5: the target of the test was
    // disabled from the start, the worker said so in a not_here, and the ticket went up to the orchestrator).
    if (behavior_fix_now && behavior_tested && (lo.status == "not_here" || lo.status == "needs_info")) {
      const std::string said = lo.cause + "\n" + lo.fix;
      for (const auto& l : core::split(core::read_file(ticket_tests).value_or(""), '\n')) {
        auto entry = std::string(core::trim(l));
        if (entry.empty() || entry.starts_with("#")) continue;
        if (core::contains(said, entry) || core::contains(said, fs::path(entry).filename().string())) {
          m.note(id, fmt::format("{} blames the behaviour test {} ({}): it goes to the behaviour tester", current, entry,
                                 lo.status));
          lo.status = "needs_tester";
          break;
        }
      }
    }
    // An imported worker that reports needs_tester before this ticket's behaviour test ran is blocked by an
    // existing project test in [test] dir (no card lists it, and Karkas has no contract tester for imported blocks;
    // bugs.txt 26 / T-0006). Let the behaviour tester inspect and update the stale test if it checked old behaviour.
    if (lo.status == "needs_tester" && !behavior_tested && b->external() && !cfg_.test_dir.empty()) {
      auto card_now = core::load_block_file(s->block_dir(current) / "block.ksl", current);
      const bool worker_wrote = !cfg_.done_needs_change || !lo.api_note.empty() ||
                                block_files_state(root_, *s, card_now ? *card_now : *b) != files_before;
      auto stale = tests_of_no_block(*s, cfg_.test_dir, lo.cause + "\n" + lo.fix + "\n" + lo.test_text);
      const std::string ticket_req = ticket ? (ticket->task.set ? ticket->task.value : ticket->symptom.value) : std::string();
      std::string what = fmt::format(
          "Ticket {}: {}\nThe worker of {} reported needs_tester because an existing test of the project fails:\n{}{}\n"
          "Failing test(s): {}\nRead the failing test(s) in {} and the changed code. If a test checks old behaviour that "
          "this ticket changes on purpose (for example, grepping an old source line) or has the flaw the worker describes, "
          "update that test to check the new behaviour (check behaviour where possible, not exact source lines) and keep "
          "everything else it checks. If the worker's code broke behaviour that should still hold, leave the test unchanged "
          "and report failed with the cause. Run test() and report done when it passes.",
          id, shorten(ticket_req, 600), current, shorten(lo.cause, 1000),
          lo.fix.empty() ? "" : "\nWorker note: " + shorten(lo.fix, 600),
          stale.empty() ? "(see " + cfg_.test_dir + ")" : core::join(stale, " "), cfg_.test_dir);
      auto bt = m.run_behavior_tester(current, id, what);
      total += bt.tokens;
      cost += bt.cost;
      if (bt.status == "cancelled") return stopped("tester", current);
      m.trail(id, level_entry(core::trail_level(current), "tester",
                              {{"at", current}, {"model", bt.tier}, {"attempt", "1"}, {"outcome", bt.status}}));
      auto tr_bt = m.tests->build_and_test({current});
      stale_project_tests_checked.insert(current);
      if (tr_bt && tr_bt->ok) {
        m.note(id, fmt::format("the tester updated the project's test(s) after {} reported needs_tester ({})", current,
                               shorten(bt.fix.empty() ? bt.cause : bt.fix, 200)));
        if (worker_wrote) {
          lo.status = bug ? "fixed" : "done";
          if (lo.fix.empty()) lo.fix = lo.cause;
        } else {
          retask[current] = "The tester updated the failing project test (" +
                            shorten(bt.fix.empty() ? bt.cause : bt.fix, 240) +
                            "); it passes now. Implement this block's part of the ticket.";
          continue;
        }
      } else {
        answer_fact(current, "needs_tester",
                    lo.cause + " (tester " + bt.status + ": " +
                        shorten(!bt.cause.empty() ? bt.cause : (tr_bt ? tr_bt->text : tr_bt.error().message), 240) + ")");
        answered[current] = "needs_tester: " + shorten(lo.cause, 160);
        m.note(id, fmt::format("the project's test still fails after {} reported needs_tester: back to the orchestrator", current));
        if (!bug) {
          current = "root";
          continue;
        }
        return finish(core::TicketStatus::Escalated,
                      {{"status", "escalated", {}, 0},
                       {"cause", lo.cause, {}, 0},
                       {"note", "tester could not resolve the failing project test: " +
                                    shorten(!bt.cause.empty() ? bt.cause : (tr_bt ? tr_bt->text : tr_bt.error().message), 300),
                        {},
                        0}});
      }
    }
    if (lo.status == "fixed" || lo.status == "done") {
      m.set_status(id, core::TicketStatus::Verifying);
      // A new source file of an imported block reaches the project's own build: Karkas adds it to the
      // CMakeLists.txt that names the files of its folder (no worker may edit it; docs/adr/0030).
      if (b->external()) {
        std::vector<std::string> files;
        if (auto card = core::load_block_file(s->block_dir(current) / "block.ksl", current)) files = card->file_list();
        for (const auto& f : core::split(lo.files, ',')) files.emplace_back(core::trim(f));
        if (auto added = add_sources_to_build(root_, files); !added.empty()) {
          m.note(id, "Karkas added the new file(s) of " + current + " to the project's build: " + core::join(added, "; "));
          lo.fix += (lo.fix.empty() ? "" : " ") + std::string("(Karkas added to the build: ") + core::join(added, "; ") + ")";
        }
      }
      // An imported block of a feature with blocks still to come was checked by compiling its files in its
      // run; the project's full build and tests run once, after the last block (ADR 0028): Endless Sky's
      // release build with LTO took 3-5 min after every block.
      const bool defer_full = b->external() && !bug && planned && !plan.empty();
      // An edited api/ (constant values or the card's declarations) is re-tested with every
      // dependent (12.4): a tuned number is checked where it is used.
      auto regression = regression_plan(*s, m.idx->dependent_blocks(current), current, !lo.api_note.empty());
      auto tr = defer_full ? kk::Result<TestRun>(TestRun{true, true, "", {}, "compile check ok; the full build and tests run after the last block\n"})
                           : m.tests->build_and_test(regression.labels);
      std::string verify = tr ? shorten(tr->text, 300) : tr.error().message;
      bool green = tr && tr->ok;
      // Against the state before the ticket (docs/adr/0085): what was broken then is no failure of this block, and what
      // its work broke elsewhere does not end the plan — a later block of it may be the other half of the change, and
      // the check before closing sees the rest.
      std::set<std::string> broke;
      if (!green && tr && before.known && block_ok(*tr, current)) {
        for (auto& r : regressions(*s, before, *tr)) broke.insert(std::move(r.text));
        green = true;
        verify = current + " builds and its tests pass; " +
                 (broke.empty() ? std::string("what still fails was broken before the ticket")
                                : "to settle before closing: " + shorten(core::join(std::vector<std::string>(broke.begin(), broke.end()), "; "), 300));
        if (!broke.empty()) m.note(id, fmt::format("after {}: {}", current, shorten(core::join(std::vector<std::string>(broke.begin(), broke.end()), "; "), 400)));
      }
      // For imported C++ blocks run_worker only ran compile_check; the project's test suite runs here. If an
      // existing unowned test in [test] dir fails because it checked old behaviour changed by this ticket, let
      // the behaviour tester inspect it once before failing (bugs.txt 26 / T-0006).
      if (!green && tr && tr->build_ok && b->external() && !behavior_tested && !cfg_.test_dir.empty() &&
          !stale_project_tests_checked.contains(current)) {
        if (auto stale = tests_of_no_block(*s, cfg_.test_dir, tr->text); !stale.empty()) {
          stale_project_tests_checked.insert(current);
          m.say(fmt::format("ticket {}: the project's tests {} fail after {}; they belong to no block: the tester looks at them",
                            id, core::join(stale, " "), current));
          const std::string ticket_req = ticket ? (ticket->task.set ? ticket->task.value : ticket->symptom.value) : std::string();
          std::string what = fmt::format(
              "Ticket {}: {}\nThe worker of {} made this change:\n{}\nAfter it the project's tests {} fail. They belong to no "
              "block, so no worker may change them:\n{}\nRead the tests and the changed code. If a test checks old behaviour "
              "that this ticket changes on purpose, update it to the new behaviour (check behaviour where possible, not exact "
              "source lines) and keep everything else it checks. If the change broke behaviour that should still hold, leave "
              "the test as it is and report failed with the cause. Run test() and report done when it passes.",
              id, shorten(ticket_req, 600), current, shorten(lo.fix.empty() ? lo.cause : lo.fix, 600),
              core::join(stale, " "), shorten(tr->text, 1500));
          auto bt = m.run_behavior_tester(current, id, what);
          total += bt.tokens;
          cost += bt.cost;
          if (bt.status == "cancelled") return stopped("tester", current);
          m.trail(id, level_entry(core::trail_level(current), "tester",
                                  {{"at", current}, {"model", bt.tier}, {"attempt", "1"}, {"outcome", bt.status}}));
          tr = m.tests->build_and_test(regression.labels);
          verify = tr ? shorten(tr->text, 300) : tr.error().message;
          green = tr && tr->ok;
          if (green) {
            m.note(id, fmt::format("the project's tests {} checked old behaviour; the tester updated them ({})",
                                   core::join(stale, " "), shorten(bt.fix.empty() ? bt.cause : bt.fix, 200)));
          }
        }
      }
      // The full build of an imported project fails: the block whose file an error names gets the errors
      // as its task (twice at most) instead of the human at once (ADR 0028).
      if (!green && tr && !tr->build_ok && b->external() && build_repairs < 2) {
        auto fresh = m.schema();  // the worker's card may have gained files in its run
        if (auto owner = block_of_build_error(fresh ? *fresh : *s, tr->build_summary); !owner.empty()) {
          ++build_repairs;
          if (owner != current) {
            // This block's part is in place; the error is in another block's file.
            std::string what = lo.fix.empty() ? lo.cause : lo.fix;
            done_lines.push_back({"fix", current + ": " + what, {}, 0});
            if (!lo.files.empty()) done_lines.push_back({"files", current + ": " + lo.files, {}, 0});
            done_blocks.push_back(current);
            answered[current] = "done: " + shorten(what, 160);
          }
          m.note(id, fmt::format("the full build fails in a file of {}: its worker gets the errors", owner));
          retask[owner] = "The project's full build fails after the changes of this ticket:\n" + shorten(tr->build_summary, 1500) +
                          "\nFix these errors in your files (the rest of the change is in place).";
          current = owner;
          continue;
        }
        // No error names a block's file: the orchestrator gets the build's errors once, not the human at once
        // (Endless Sky's round 3 escalated on a linker error right after its last block; docs/adr/0030).
        ++build_repairs;
        std::string what = lo.fix.empty() ? lo.cause : lo.fix;
        done_lines.push_back({"fix", current + ": " + what, {}, 0});
        if (!lo.files.empty()) done_lines.push_back({"files", current + ": " + lo.files, {}, 0});
        done_blocks.push_back(current);
        for (const auto& blk : done_blocks) answered.erase(blk);
        build_failure = "The project's full build fails after the blocks of this ticket, and no error names a file of a block:\n" +
                        shorten(tr->build_summary, 1500);
        build_retask = "The project's full build fails after the changes of this ticket:\n" + shorten(tr->build_summary, 1500) +
                       "\nFix in your files what causes these errors (the rest of the change is in place).";
        m.note(id, "the full build fails and no error names a block's file: back to the orchestrator");
        current = "root";
        continue;
      }
      // History of the leaf, written by the program (3.10); only kinds whose card takes hist
      // lines (leaf, entry): a hist line in a shared card is a schema error (E08) that stops
      // every agent afterwards.
      if (b->kind == core::BlockKind::Leaf || b->kind == core::BlockKind::Entry) {
        if (auto blk = core::load_block_file(s->block_dir(current) / "block.ksl", current)) {
          blk->add_hist(id, shorten(lo.cause.empty() ? lo.fix : lo.cause + " -> " + lo.fix, 120));
          (void)core::write_file(s->block_dir(current) / "block.ksl", core::write_block(*blk));
        }
      }
      // New invariants of this leaf, agreed in this ticket: the worker writes no contract tests
      // (12.1), so the tester adds theirs now — or the new promises stay unchecked (flappy
      // T-0013: rules.columns gained four inv lines, its contract tests stayed 12/12).
      std::string inv_line;
      if (!bug && green && b->kind == core::BlockKind::Leaf && b->external() && !inv_tested.contains(current)) {
        // No Karkas contract tests in imported code (ADR 0027): its new promises are the project's own
        // tests' business, and the ticket says so.
        if (auto invs = ticket_invariants(m.changes, id, current); !invs.empty()) {
          inv_tested.insert(current);
          inv_line = fmt::format("{}: {} new invariant(s), checked only by the project's own tests (imported block)", current,
                                 invs.size());
        }
      } else if (!bug && green && b->kind == core::BlockKind::Leaf && !inv_tested.contains(current)) {
        auto invs = ticket_invariants(m.changes, id, current);
        if (!invs.empty() && !testers) {
          inv_tested.insert(current);
          inv_line = fmt::format("{}: {} new invariant(s), not covered by tests: the tester is switched off", current, invs.size());
        } else if (!invs.empty()) {
          inv_tested.insert(current);
          std::string tt = "The card of this leaf gained these invariants in this ticket (approved changes):\n- " +
                           core::join(invs, "\n- ") +
                           "\nThe worker has implemented them. Add a contract TEST_CASE for each one to tests/contract/, "
                           "through the api/ only; keep the existing tests (change one only when a changed or removed inv "
                           "of the card makes it wrong). Run test() and report done when the tests of the block pass; if "
                           "a new test fails because the code breaks the invariant, report done with that in cause.";
          auto tf = m.run_tester(current, id, false, tt);
          total += tf.tokens;
          cost += tf.cost;
          if (tf.status == "cancelled") return stopped("tester", current);
          m.trail(id, level_entry(core::trail_level(current), "tester",
                                  {{"at", current}, {"model", tf.tier}, {"attempt", "1"}, {"outcome", tf.status}}));
          auto tr2 = m.tests->build_and_test(regression.labels);
          verify = tr2 ? shorten(tr2->text, 300) : tr2.error().message;
          green = tr2 && tr2->ok;
          if (!green && tr2 && before.known && block_ok(*tr2, current)) {
            const auto now = regressions(*s, before, *tr2);
            green = std::all_of(now.begin(), now.end(), [&](const Regression& r) { return broke.contains(r.text); });
          }
          if (green) {
            inv_line = tf.status == "done"
                           ? fmt::format("{}: contract tests for {} new invariant(s) by the tester", current, invs.size())
                           : fmt::format("{}: no contract tests for its {} new invariant(s) yet (tester {}: {})", current,
                                         invs.size(), tf.status, shorten(tf.cause, 160));
          } else if (tf.status == "done") {
            // The new tests fail against the code: once more to the worker, with the failures.
            answer_fact(current, "tester", "contract tests for the new invariants added; they fail: " + verify);
            retask[current] = "The tester added contract tests for the new invariants of this block and they fail:\n" + verify +
                              "\nMake them pass without touching tests/contract; if a test checks what the card does not "
                              "say, report needs_tester with the flaw.";
            continue;
          }
        }
      }
      // The behaviour of the finished feature of an imported project (ADR 0029): after its last block and the
      // full build, a test in the project's own framework. Compiling is not enough (Endless Sky, method B: a
      // counter that compiled, saved and showed, and never counted). A failing test goes to the orchestrator.
      if (!bug && green && b->external() && plan.empty() && !behavior_tested && !testers && !cfg_.test_dir.empty() &&
          !cfg_.test_command.empty()) {
        behavior_tested = true;
        inv_line = "no behaviour test of the feature: the tester is switched off";
      }
      if (!bug && green && b->external() && plan.empty() && !behavior_tested && !cfg_.test_dir.empty() &&
          !cfg_.test_command.empty()) {
        behavior_tested = true;
        std::string what = fmt::format("Ticket {}: {}\nWhat the workers did:\n", id,
                                       ticket ? (ticket->task.set ? ticket->task.value : ticket->symptom.value) : std::string());
        for (const auto& l : done_lines) {
          if (l.key == "fix") what += "- " + l.text + "\n";
        }
        what += "- " + current + ": " + (lo.fix.empty() ? lo.cause : lo.fix) + "\n";
        // From here the test command gets the files the tester writes into the test folder: its own test()
        // runs its test (KK_TEST_FILES; "since" = files written from now on).
        const std::string list_head = fmt::format("# {} since={}\n", id, core::unix_now());
        (void)core::write_file(ticket_tests, list_head);
        auto bt = m.run_behavior_tester(current, id, what);
        total += bt.tokens;
        cost += bt.cost;
        if (bt.status == "cancelled") return stopped("tester", current);
        m.trail(id, level_entry(core::trail_level(current), "tester",
                                {{"at", current}, {"model", bt.tier}, {"attempt", "1"}, {"outcome", bt.status}}));
        std::vector<std::string> files;
        for (const auto& f : core::split(bt.files, ',')) {
          auto path = std::string(core::trim(f));
          std::error_code ec;
          if (!path.empty() && core::is_within(root_ / cfg_.test_dir, root_ / path) && fs::is_regular_file(root_ / path, ec)) {
            files.push_back(path);
          }
        }
        if (!files.empty()) (void)core::write_file(ticket_tests, list_head + core::join(files, "\n") + "\n");
        auto tr3 = files.empty() ? kk::Result<TestRun>(kk::fail("tester", "no test file in the test folder"))
                                 : m.tests->build_and_test({current});
        if (tr3 && tr3->ok) {
          inv_line = fmt::format("behaviour test {} passes: {}", core::join(files, " "), shorten(bt.fix, 200));
        } else if (tr3 && tr3->build_ok) {
          // The project builds, the feature does not do what the test checks.
          behavior_failure = fmt::format("The behaviour test {} written for this ticket fails after the last block:\n{}{}",
                                         core::join(files, " "), shorten(tr3->text, 1500),
                                         bt.cause.empty() ? "" : "\nThe tester: " + shorten(bt.cause, 400));
          behavior_fixes = 2;
          behavior_retask = fmt::format("The behaviour test {} of this ticket fails after the blocks were done:\n{}\nMake your block's part "
                                        "do what the test checks; run test() (it runs the test too) and do not change the test. "
                                        "If the test itself is wrong (what it waits for cannot happen, or it checks what the "
                                        "request does not ask), report status=needs_tester with the flaw in cause.",
                                        core::join(files, " "), shorten(tr3->text, 1500));
          std::string done_what = lo.fix.empty() ? lo.cause : lo.fix;
          done_lines.push_back({"fix", current + ": " + done_what, {}, 0});
          if (!lo.files.empty()) done_lines.push_back({"files", current + ": " + lo.files, {}, 0});
          done_lines.push_back({"tests", "behaviour test " + core::join(files, " ") + " fails", {}, 0});
          done_blocks.push_back(current);
          // The failing test is news: every block done in this run may be sent once more to fix it (the no-circles
          // rule kept the orchestrator of Endless Sky's C3 from sending the block it had found the cause in).
          for (const auto& blk : done_blocks) answered.erase(blk);
          m.note(id, "the behaviour test " + core::join(files, " ") + " fails: back to the orchestrator");
          current = "root";
          continue;
        } else {
          inv_line = fmt::format("no behaviour test (tester {}: {})", bt.status,
                                 shorten(!bt.cause.empty() ? bt.cause : (tr3 ? tr3->text : tr3.error().message), 200));
        }
      }
      if (!bug && green && behavior_fix_now) {
        // The fix passed the build and the test command, which runs the behaviour test (KK_TEST_FILES): the test
        // passes now; no more sends for it, and the orchestrator hears it (C3 run 3 was told "still fails").
        behavior_fixes = 0;
        behavior_retask.clear();
        behavior_passed = fmt::format("The behaviour test passes now, after the fix of {}.", current);
        inv_line = "behaviour test passes after the fix of " + current;
        m.note(id, behavior_passed);
      }
      if (!bug && green) {
        // A feature often spans blocks: the orchestrator sees what is done and sends the
        // next block, or closes the ticket (11.3 for features; ADR 0020).
        std::string what = lo.fix.empty() ? lo.cause : lo.fix;
        done_lines.push_back({"fix", current + ": " + what, {}, 0});
        if (!lo.files.empty()) done_lines.push_back({"files", current + ": " + lo.files, {}, 0});
        if (!lo.api_note.empty()) done_lines.push_back({"api", current + ": " + lo.api_note, {}, 0});
        if (!inv_line.empty()) done_lines.push_back({"tests", inv_line, {}, 0});
        done_lines.push_back({"verify", current + ": " + verify, {}, 0});
        done_blocks.push_back(current);
        answered[current] = "done: " + shorten(what, 160);
        answer_fact(current, lo.status, what);
        if (static_cast<int>(done_blocks.size()) >= kMaxLeavesDone) {
          return close({{"status", "done", {}, 0},
                        {"note", fmt::format("{} blocks done in one run; run the ticket again if more must change", kMaxLeavesDone), {}, 0}});
        }
        if (auto fin = after_done()) return *fin;
        continue;
      }
      std::vector<core::ResultLine> lines = {{"status", lo.status, {}, 0}};
      if (!lo.cause.empty()) lines.push_back({"cause", lo.cause, {}, 0});
      if (!lo.fix.empty()) lines.push_back({"fix", lo.fix, {}, 0});
      if (!lo.files.empty()) lines.push_back({"files", lo.files, {}, 0});
      lines.push_back({"api", lo.api_note.empty() ? "unchanged" : lo.api_note, {}, 0});
      lines.push_back({"verify", (green ? "" : "REGRESSION ") + verify, {}, 0});
      if (!green) return finish(core::TicketStatus::Escalated, lines);
      done_blocks.push_back(current);
      ask_skeletons();
      if (!asked.empty()) {
        // The bug is fixed in this block and not gone: another one still has to change (docs/adr/0086).
        const std::string what = lo.fix.empty() ? lo.cause : lo.fix;
        done_lines.push_back({"fix", current + ": " + what, {}, 0});
        if (!lo.files.empty()) done_lines.push_back({"files", current + ": " + lo.files, {}, 0});
        done_lines.push_back({"verify", current + ": " + verify, {}, 0});
        answered[current] = lo.status + ": " + shorten(what, 160);
        answer_fact(current, lo.status, what);
        m.note(id, "not over yet, other blocks are still asked for something: back to the orchestrator: " + shorten(asked_text("; "), 300));
        current = "root";
        continue;
      }
      return close(std::move(lines));
    }
    if (lo.status == "needs_tester" && behavior_tested) {
      // The worker found the flaw in the behaviour test of this ticket, not in its block. An imported project has
      // no contract tests: the contract tester failed at once there (Endless Sky's C3 run 4, a test that waited for
      // a kill that seldom came). The behaviour tester corrects its test with the finding (ADR 0029).
      answer_fact(current, lo.status, lo.cause);
      std::string list = core::read_file(ticket_tests).value_or("");
      std::vector<std::string> test_files;
      for (const auto& l : core::split(list, '\n')) {
        auto entry = std::string(core::trim(l));
        if (!entry.empty() && !entry.starts_with("#")) test_files.push_back(entry);
      }
      std::string what = fmt::format(
          "The worker of {} found that the behaviour test of this ticket is wrong, not the code:\n{}{}\nThe test: {}\n"
          "Correct the test so that it checks the request reliably: what it waits for must happen for certain, and its "
          "check must hold only when the feature works. Never drop or weaken the check of the request. Run test() and "
          "report done when it passes, failed with the cause otherwise.",
          current, shorten(lo.cause, 1200), lo.fix.empty() ? "" : "\nSuggested: " + shorten(lo.fix, 600),
          test_files.empty() ? "(see the test folder)" : core::join(test_files, " "));
      auto bt = m.run_behavior_tester(current, id, what);
      total += bt.tokens;
      cost += bt.cost;
      if (bt.status == "cancelled") return stopped("tester", current);
      m.trail(id, level_entry(core::trail_level(current), "tester",
                              {{"at", current}, {"model", bt.tier}, {"attempt", "2"}, {"outcome", bt.status}}));
      for (const auto& f : core::split(bt.files, ',')) {
        auto path = std::string(core::trim(f));
        std::error_code ec;
        if (!path.empty() && core::is_within(root_ / cfg_.test_dir, root_ / path) && fs::is_regular_file(root_ / path, ec) &&
            std::find(test_files.begin(), test_files.end(), path) == test_files.end()) {
          test_files.push_back(path);
          list += path + "\n";
        }
      }
      (void)core::write_file(ticket_tests, list);
      auto tr4 = m.tests->build_and_test({current});
      behavior_fixes = 0;  // the test was in doubt: no more sends of code for it
      behavior_retask.clear();
      if (tr4 && tr4->ok) {
        behavior_passed = fmt::format("The behaviour test passes now: {} found a flaw in it and the tester corrected it ({}).",
                                      current, shorten(bt.fix.empty() ? bt.cause : bt.fix, 300));
        done_lines.push_back({"tests", fmt::format("behaviour test {} passes after the tester corrected it: {}",
                                                   core::join(test_files, " "), shorten(bt.fix, 200)), {}, 0});
        m.note(id, fmt::format("the tester corrected the behaviour test ({} found the flaw); it passes", current));
      } else {
        behavior_failure = fmt::format(
            "The behaviour test is in doubt: {} found a flaw in it ({}) and the tester could not correct it:\n{}",
            current, shorten(lo.cause, 300), shorten(tr4 ? tr4->text : tr4.error().message, 800));
        m.note(id, "the tester could not correct the behaviour test: back to the orchestrator");
      }
      current = "root";
      continue;
    }
    if (lo.status == "needs_tester") {
      // The cause is in a contract test of this block: the tester owns tests/contract and
      // fixes it without reading impl/ (12.1); the worker's finding is its task.
      answer_fact(current, lo.status, lo.cause);
      std::string fix_task = "The worker of this block found the cause of the ticket in a contract test (tests/contract): " +
                             lo.cause + (lo.fix.empty() ? "" : "\nSuggested fix: " + lo.fix) +
                             "\nCorrect the contract test so that it checks its invariant without this flaw. Never weaken or "
                             "drop an invariant. Run test() and report done when the tests of the block pass, failed otherwise.";
      // New invariants of the leaf in this feature go to the same tester run, not to a second one.
      std::vector<std::string> invs;
      if (!bug && testers && b->kind == core::BlockKind::Leaf && !b->external() && !inv_tested.contains(current)) {
        invs = ticket_invariants(m.changes, id, current);
        if (!invs.empty()) {
          inv_tested.insert(current);
          fix_task += "\nThe card of this leaf also gained these invariants in this ticket: add a contract TEST_CASE for each one, "
                      "through the api/ only:\n- " +
                      core::join(invs, "\n- ");
        }
      }
      auto tf = m.run_tester(current, id, false, fix_task);
      total += tf.tokens;
      cost += tf.cost;
      if (tf.status == "cancelled") return stopped("tester", current);
      m.trail(id, level_entry(core::trail_level(current), "tester",
                              {{"at", current}, {"model", tf.tier}, {"attempt", "1"}, {"outcome", tf.status}}));
      auto regression = regression_plan(*s, m.idx->dependent_blocks(current), current, false);
      auto tr = m.tests->build_and_test(regression.labels);
      std::string verify = tr ? shorten(tr->text, 300) : tr.error().message;
      const bool checked = tr && (tr->ok || (before.known && block_ok(*tr, current)));  // the rest is checked before closing (docs/adr/0085)
      bool green = tf.status == "done" && checked;
      // What both changed: the worker's files and api/ (it may have done its part before it found
      // the flawed test), then the tester's.
      std::string files = lo.files;
      std::string tester_files = tf.files.empty() ? "tests/contract (tester)" : tf.files;
      files += (files.empty() ? "" : ", ") + tester_files;
      if (!bug && green) {
        // A feature goes on (flappy T-0014 closed here with its HUD part undone): this leaf is done,
        // the orchestrator sends the next block or closes.
        std::string what = shorten(tf.fix.empty() ? lo.fix : tf.fix, 300);
        done_lines.push_back({"fix", current + ": " + what, {}, 0});
        done_lines.push_back({"files", current + ": " + files, {}, 0});
        if (!lo.api_note.empty()) done_lines.push_back({"api", current + ": " + lo.api_note, {}, 0});
        if (!invs.empty()) {
          done_lines.push_back({"tests", fmt::format("{}: contract tests for {} new invariant(s) by the tester", current, invs.size()), {}, 0});
        }
        done_lines.push_back({"verify", current + ": " + verify, {}, 0});
        done_blocks.push_back(current);
        answered[current] = "done (after the tester fixed a contract test): " + shorten(what, 140);
        answer_fact(current, "done", what);
        if (static_cast<int>(done_blocks.size()) >= kMaxLeavesDone) {
          return close({{"status", "done", {}, 0},
                        {"note", fmt::format("{} blocks done in one run; run the ticket again if more must change", kMaxLeavesDone), {}, 0}});
        }
        if (auto fin = after_done()) return *fin;
        continue;
      }
      std::vector<core::ResultLine> lines = {{"status", green ? "fixed" : "escalated", {}, 0}, {"cause", lo.cause, {}, 0}};
      if (!tf.fix.empty() || !lo.fix.empty()) lines.push_back({"fix", tf.fix.empty() ? lo.fix : tf.fix, {}, 0});
      lines.push_back({"files", files, {}, 0});
      lines.push_back({"api", lo.api_note.empty() ? "unchanged" : lo.api_note, {}, 0});
      lines.push_back({"verify", (green ? "" : "REGRESSION ") + verify, {}, 0});
      if (!green) {
        lines.push_back({"note", "the tester could not make the contract tests pass; a human checks the test", {}, 0});
        return finish(core::TicketStatus::Escalated, lines);
      }
      done_blocks.push_back(current);
      return close(std::move(lines));
    }
    if ((lo.status == "not_here" || lo.status == "needs_info") && behavior_fix_now) {
      // The orchestrator picked this block for the failing test: its answer goes back to it, not up the tree,
      // and the block may be sent again with a stronger model (ADR 0029).
      answer_fact(current, lo.status, lo.cause);
      m.note(id, fmt::format("{} could not fix the behaviour test ({}): back to the orchestrator", current, shorten(lo.cause, 200)));
      current = "root";
      continue;
    }
    if ((lo.status == "not_here" || lo.status == "needs_info") && (planned || !plan.empty() || !agent.empty())) {
      // A block of the orchestrator's plan: its answer goes back to the orchestrator, who planned the feature with
      // the whole ticket in view, not up the tree to a navigator that sees one group (Endless Sky round 3: the
      // needs_info of flight.engine went up to flight, down to flight.combat.ship_event, whose worker did nothing;
      // bugs.txt 13, docs/adr/0031). The plan's remaining blocks are in its next decision.
      answer_fact(current, lo.status, lo.cause);
      answered[current] = lo.status + ": " + shorten(lo.cause, 160);
      m.note(id, fmt::format("{}{} answered {}: back to the orchestrator", current, agent.empty() ? " of the plan" : "", lo.status));
      current = "root";
      continue;
    }
    if (lo.status == "not_here" || lo.status == "needs_info") {
      answer_fact(current, lo.status, lo.cause);
      answered[current] = lo.status + ": " + shorten(lo.cause, 160);
      std::string up = b->parent.empty() ? "root" : b->parent;
      ++not_here[up];
      if (up == "root") escalate_orch = true;  // the orchestrator sent it to the wrong block
      current = up;
      continue;
    }
    if (lo.status == "needs_contract_change") {
      // Only a KSL card diff that passes the same checks as propose_change becomes a @change.
      std::string rejected = lo.proposal_error;
      if (auto out = outside_limit(core::join(lo.proposal, "\n")); !out.empty()) {
        rejected = fmt::format("the cards of {} are outside the scope {} the human gave", out, limit_text);
      } else if (!lo.proposal.empty()) {
        auto reason = shorten(lo.cause.empty() ? "contract change requested by the worker" : lo.cause, 200);
        auto c = propose_change(root_, "worker " + id, reason, core::join(lo.proposal, "\n"));
        if (c && auto_approve(c->id)) {
          answer_fact(current, lo.status, lo.cause);
          continue;
        }
        if (c) {
          return finish(core::TicketStatus::Escalated,
                        {{"status", "needs_contract_change", {}, 0}, {"cause", lo.cause, {}, 0},
                         {"note", c->id + " needs human approval (karkas approve " + c->id + ")", {}, 0}});
        }
        rejected = c.error().message;
      }
      // No applicable card diff: up to the orchestrator (11.3), which sees the worker's cause
      // and proposes the change itself, sends another block or gives the ticket to the human.
      // The block is not sent the same ticket again in this run.
      std::string cause = lo.cause;
      auto add = [&cause](const std::string& part) {
        if (part.empty()) return;
        if (!cause.empty()) cause += "; ";
        cause += part;
      };
      add(lo.fix);
      if (!rejected.empty()) add("proposal rejected: " + rejected);
      answer_fact(current, lo.status, cause);
      answered[current] = "needs_contract_change: " + shorten(cause, 200);
      escalate_orch = true;  // the orchestrator's change was not enough for this block
      current = "root";
      continue;
    }
    return finish(core::TicketStatus::Escalated,
                  {{"status", "escalated", {}, 0},
                   {"cause", lo.cause, {}, 0},
                   {"note",
                    fmt::format("the worker of {} ended with {}{}; a human gets the ticket with its full history", current,
                                lo.status.empty() ? "no result" : lo.status,
                                lo.tokens.input + lo.tokens.output + lo.tokens.cache_write() + lo.tokens.cache_read == 0
                                    ? " before any model call"
                                    : ""),
                    {}, 0}});
  }
  return finish(core::TicketStatus::Escalated, {{"status", "escalated", {}, 0}, {"note", "descent did not converge", {}, 0}});
}

}  // namespace kk::agents
