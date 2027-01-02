#include "kk/agents/desk.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <fmt/format.h>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <spdlog/spdlog.h>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/loop.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/build/testing.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/connect_client.hpp"
#include "kk/models/factory.hpp"
#include "kk/models/health.hpp"
#include "kk/models/http.hpp"
#include "kk/models/launcher.hpp"
#include "kk/models/mcp_bridge.hpp"
#include "kk/models/types.hpp"
#include "kk/project/config.hpp"
#include "kk/project/own_agents.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/taking.hpp"
#include "kk/shop/telling.hpp"

namespace kk::agents {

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

Result<std::unique_ptr<Desk>> Desk::open(fs::path root, project::Config cfg, EngineOptions opts) {
  std::unique_ptr<Desk> desk(new Desk(std::move(root), std::move(cfg), std::move(opts)));
  auto idx = analysis::Index::open(desk->root);
  if (!idx) return std::unexpected(idx.error());
  desk->idx = std::move(*idx);
  desk->reindex();
  return desk;
}

Desk::Desk(fs::path r, project::Config c, EngineOptions o)
    : root(base::normalize(r)), cfg(std::move(c)), opts(std::move(o)), tickets(root), changes(root) {
  if (opts.analyzer == nullptr) own_analyzer = guarantees::code_analyzer();
  analyzer = opts.analyzer != nullptr ? opts.analyzer : own_analyzer.get();
  if (opts.tests == nullptr) own_tests = build::test_service(root, cfg);
  tests = opts.tests != nullptr ? opts.tests : own_tests.get();
  if (opts.providers) {
    providers = opts.providers;
  } else {
    http = models::make_transport_from_env();
    providers = [this](const std::string& tier) { return provider_of(tier); };
    if (cfg.has_mcp_tier()) start_clients();
  }
}

Desk::~Desk() = default;

Result<std::unique_ptr<models::IProvider>> Desk::provider_of(const std::string& tier) {
  if (!project::own_agents_on()) return kk::fail("config", project::kOwnAgentsOff);
  const auto* t = cfg.tier(tier);
  // Mode "mcp" (ADR 0024) or a per-tier MCP entry (provider = "mcp", ADR 0055): every turn goes
  // to the MCP client, allowing API and MCP tiers to be mixed across levels/blocks/roles.
  if (cfg.mcp() || (t != nullptr && t->is_mcp())) {
    return models::mcp_bridge(root / ".karkas" / "mcp", cfg.mcp_wait_s);
  }
  if (t == nullptr) return kk::fail("config", fmt::format("no [models.{}] in karkas.toml", tier));
  return models::make_provider(*t, cfg, *http);
}

// Karkas serves its agents' turns itself, without a client session (ADR 0029, ADR 0055). Where no client starts by
// itself, the clients of the project start once the user allows it for the turns that wait (ADR 0075, 0076).
void Desk::start_clients() {
  models::DiscoverOptions d = opts.discover ? *opts.discover : models::DiscoverOptions{};
  d.project_root = root;
  // A client whose config names a karkas that is not there runs without its tools and ends without a word: Karkas's own
  // entries for this project get the path of this one first (ADR 0084).
  for (const auto& r : models::repair_mcp_entries(root, d)) {
    const auto name = models::mcp_client_name(r.client);
    if (r.error.empty()) {
      spdlog::warn("launch: {} could not start Karkas (\"{}\" in {} is not there): the entry names {} now", name, r.was,
                   r.config_file.string(), r.now);
    } else {
      spdlog::warn("launch: {} cannot start Karkas (\"{}\" in {} is not there) and the entry was not changed: {}", name, r.was,
                   r.config_file.string(), r.error);
    }
  }
  auto launch = cfg;
  launch.mcp_launch = models::resolve_launch(cfg, d);
  const bool ask = launch.mcp_launch.empty();
  if (ask) launch.mcp_launch = "auto";
  std::optional<std::vector<std::string>> ready;
  if (launch.mcp_launch == "auto") ready = models::launch_clients(launch, d);
  launcher = std::make_unique<models::RunLauncher>(root, std::move(launch), ask, std::move(ready));
  launcher->start();
}

void Desk::say(const std::string& m) {
  spdlog::info("{}", m);
  if (opts.progress) opts.progress(m);
}

void Desk::say_spent(const AgentResult& r) {
  if (r.steps > 0) say(fmt::format("{} · {} step{} · ${:.4f}", r.model, r.steps, r.steps == 1 ? "" : "s", r.cost));
}

void Desk::reindex() {
  std::lock_guard lk(mu);
  if (auto r = idx->update({false, analyzer}); !r) spdlog::warn("index: {}", r.error().str());
}

Result<project::Schema> Desk::schema() { return project::load_schema(root); }

std::string Desk::prompt(const std::string& name, std::vector<std::pair<std::string, std::string>> vars) {
  std::string text;
  auto override_path = root / ".karkas" / "prompts" / (name + ".txt");
  if (fs::exists(override_path)) {
    text = base::read_file(override_path).value_or("");
  } else {
    text = std::string(base::templates::get("prompts/" + name + ".txt").value_or(""));
  }
  // The prompts say the usual names of the folders; the agent gets the ones of this project (docs/adr/0100).
  auto s = schema();
  const auto own = [dirs = s ? s->project.dirs : project::Dirs{}](std::string_view said) { return project::in_own_folders(said, dirs); };
  text = own(text);
  vars.emplace_back("ksl_reference", own(base::templates::get("prompts/ksl_reference.txt").value_or("")));
  // Language-aware test instructions for worker and tester (MLANG-04).
  const auto of = std::ranges::find(vars, "block", [](const auto& v) { return v.first; });
  const auto* mine = !s || of == vars.end() ? nullptr : s->find(of->second);
  const bool is_cpp = !s || (project::project_has_cpp(s->project) && (mine == nullptr || !project::flat_block(s->project, *mine))) || project::is_auto_lang(s->project);
  if (is_cpp) {
    vars.emplace_back("worker_test_hint",
                      own("doctest: #include <doctest/doctest.h>, TEST_CASE, CHECK; no main(): Karkas builds every "
                          "tests/**/*.cpp of the block into one test program with doctest's main, so a new file runs at "
                          "the next test(); never write CMake files"));
    vars.emplace_back("tester_test_hint", "doctest: #include <doctest/doctest.h>");
    // The include path of the generated CMake (ADR 0083): the platformer's agents guessed paths no build finds.
    vars.emplace_back("worker_code_hint",
                      own("C++: the build puts the api/ folder of this block and of every block it uses on the include "
                          "path: include a header by its file name (#include \"types.hpp\"), never by a path "
                          "(\"../../shared/types/api/types.hpp\", \"input/api/input.hpp\"). The fn lines of the card "
                          "are declared in api/<name>.hpp and defined in impl/.\n"));
  } else {
    // A block of a project in several languages is written in its own (docs/adr/0120).
    const auto* its = mine == nullptr || mine->language.empty() ? nullptr : project::language_by_id(mine->language);
    const bool several = its != nullptr && project::project_languages(s->project).size() > 1;
    std::string code = project::is_page_project(s->project) && (its == nullptr || its->id == "javascript") ? std::string(kPageHint) : std::string();
    if (several) code = fmt::format("This block is written in {}, though the project has other languages too.\n", its->name) + code;
    vars.emplace_back("worker_code_hint", code);
    const std::string lang_str = several ? its->name : s->project.lang.value.empty() ? "the project's language" : s->project.lang.value;
    const std::string test_cmd = cfg.test_command.empty() ? "[test] command in karkas.toml" : cfg.test_command;
    const std::string hint = fmt::format("in {}, run via {}", lang_str, test_cmd);
    vars.emplace_back("worker_test_hint", hint);
    vars.emplace_back("tester_test_hint", hint);
  }
  if (name == "architect") {
    auto part = [&own](const char* file) { return own(base::templates::get(file).value_or("")); };
    const bool files_only = s && project::flat_blocks(s->project);
    const bool undecided = s && project::is_auto_lang(s->project);
    std::string rules = files_only ? std::string() : part("prompts/architect_api_cpp.txt");
    if (files_only || undecided) rules += part("prompts/architect_api_files.txt");
    if (s && project::is_page_project(s->project)) rules += kPageDesignHint;
    if (!files_only) rules += part("prompts/architect_api_update.txt");
    // Who only finishes one leaf chooses no blocks.
    const auto target = std::ranges::find(vars, "target", [](const auto& v) { return v.first; });
    const auto* one = s && target != vars.end() ? s->find(target->second) : nullptr;
    if (s && (one == nullptr || one->kind == project::BlockKind::Group)) {
      if (opts.library) opts.library();
      rules += shop::offer_text(shop::offers(*s, shop::open_shop(root, cfg)), undecided);
    }
    vars.emplace_back("architect_api", rules);
  }
  return base::render_template(text, vars);
}

namespace {

std::vector<std::string> joined(std::vector<std::string> a, const std::vector<std::string>& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}

}  // namespace

std::string Desk::lay_nodes(std::vector<std::string>* blocks) {
  const auto s = schema();
  if (!s || std::ranges::none_of(s->blocks, [](const project::Block& b) { return b.from_shop().has_value(); })) return {};
  const auto library = shop::open_shop(root, cfg);
  const auto renewed = shop::to_renew(root, library);
  const auto ids = beside(renewed);
  std::optional<build::TestRun> before;  // what fails already is not the fault of the new version
  if (!ids.empty()) {
    say(fmt::format("the tests of what works with {}, before it changes: {}", base::join(renewed, ", "), base::join(ids, ", ")));
    if (auto r = tests->build_and_test(joined(ids, renewed))) before = std::move(*r);
  }
  const auto laid = shop::lay_code(root, library);
  if (!laid) return "the code of the library was not laid: " + laid.error().message + "\n";
  if (!laid->blocks.empty()) reindex();
  if (blocks != nullptr) *blocks = laid->blocks;
  return shop::to_text(*laid) + (laid->renewed.empty() || ids.empty() ? "" : tried_beside(laid->renewed, ids, before));
}

std::vector<std::string> Desk::beside(const std::vector<std::string>& blocks) {
  const auto s = schema();
  if (!s || blocks.empty()) return {};
  std::set<std::string> out;
  for (const auto& id : blocks) {
    for (const auto& x : analysis::Views(*idx).dependent_blocks(id)) out.insert(x);
    for (const auto& b : s->blocks) {  // a block of the library is handed the others, no link says so
      if (const auto from = b.from_shop(); from && std::ranges::contains(from->takes, id)) out.insert(b.id);
    }
  }
  std::erase_if(out, [&](const std::string& id) {
    const auto* b = s->find(id);
    return b == nullptr || !b->has_code() || b->external() || std::ranges::contains(blocks, id);
  });
  return {out.begin(), out.end()};
}

std::string Desk::tried_beside(const std::vector<std::string>& renewed, const std::vector<std::string>& ids, const std::optional<build::TestRun>& before) {
  const auto s = schema();
  if (!s) return {};
  const auto names = base::join(ids, ", "), fresh = base::join(renewed, ", ");
  say(fmt::format("the tests of what works with {}: {}", fresh, names));
  const auto r = tests->build_and_test(joined(ids, renewed));  // its own too: those of the others may work with stand-ins
  if (!r) return fmt::format("the tests of {} were not run with the new {}: {}\n", names, fresh, r.error().message);
  if (!r->cut.empty()) return fmt::format("nobody knows whether {} work with the new {}: {}\n", names, fresh, r->cut);
  if (!r->ok) {
    const auto faults = [](const build::TestRun& x) {
      std::set<std::string> out(x.errors.begin(), x.errors.end());
      for (const auto& b : x.blocks) {
        for (const auto& f : b.failures) out.insert(b.block + ": " + f);
      }
      return out;
    };
    const auto text = r->build_ok ? r->text : r->build_summary;
    if (before && !before->ok && before->cut.empty() && before->build_ok == r->build_ok && std::ranges::includes(faults(*before), faults(*r))) {
      return fmt::format("the tests of {} failed before the new {} too: nobody knows whether they work with it\n{}\n", names, fresh, text);
    }
    return fmt::format("NOT EVERYTHING WORKS with the new {} (karkas undo takes it back):\n{}\n", fresh, text);
  }
  std::set<std::string> with_tests;
  for (const auto& f : analysis::collect_code_files(*s)) {
    if (f.role == "test" && !f.skeleton) with_tests.insert(f.block);
  }
  std::vector<std::string> tested, bare;
  for (const auto& id : ids) (with_tests.contains(id) ? tested : bare).push_back(id);
  if (r->untested || tested.empty()) return fmt::format("no tests ran beside the new {}: nobody knows whether {} work with it\n", fresh, names);
  auto out = fmt::format("the tests of {} pass with the new {}\n", base::join(tested, ", "), fresh);
  if (!bare.empty()) out += fmt::format("{} no tests: nobody knows whether {} with the new {}\n", base::join(bare, ", ") + (bare.size() == 1 ? " has" : " have"), bare.size() == 1 ? "it works" : "they work", fresh);
  return out;
}

AgentResult Desk::run(const AgentSpec& spec, IToolHost& host) { return AgentRunner(root, cfg, providers, nullptr).run(spec, host); }

std::string Desk::state_hash() {
  auto s = schema();
  if (!s) return "";
  auto files = analysis::collect_code_files(*s);
  std::string acc;
  for (const auto& b : s->blocks) {
    acc += b.id + "\n" + analysis::card_text_without_comments(b) + "\n" + analysis::block_api_hash(files, b.id) + "\n";
  }
  if (auto st = project::StateStore(root).load()) {
    for (const auto& [id, h] : st->frozen_api) acc += "frozen " + id + " " + h + "\n";
  }
  acc += ai_fingerprint();
  return fmt::format("{:016x}", base::fnv1a64(acc));
}

std::string Desk::ai_fingerprint() const {
  std::string acc = "ai " + cfg.agents_mode + " " + cfg.mcp_client + "\n";
  for (const auto& [role, tier] : cfg.roles) acc += "role " + role + " " + tier + "\n";
  for (const auto& [level, tier] : cfg.levels) acc += fmt::format("level {} {}\n", level, tier);
  for (const auto& [block, tier] : cfg.block_tiers) acc += "block " + block + " " + tier + "\n";
  for (const auto& [name, t] : cfg.models) acc += "model " + name + " " + t.provider + " " + t.model + " " + t.base_url + " " + t.mcp_client + "\n";
  return acc;
}

std::string Desk::blocked_reason(const project::Ticket& t) {
  if (auto cs = changes.list()) {
    for (const auto& c : *cs) {
      if (c.status.value != "pending") continue;
      for (const auto& part : base::split_ws(c.from.value)) {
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
  // A model or network failure is not an answer: running again is the remedy for it. So it is for a repair that waits to be tried by
  // another agent (docs/adr/0100).
  for (const char* w : {"failed: error", "failed: timeout", "failed: budget", "failed: max_steps", "failed: refusal",
                        "failed: end_turn", "nobody but its author tried it"}) {
    if (base::contains(note, w)) return "";
  }
  if (state != state_hash()) return "";
  const auto now = schema();
  return fmt::format("{} ended with {} and nothing changed since (cards, {}/, approvals, the AI): running it again would "
                     "only repeat that run.\n{}{}Act on it first, or run again with --force.",
                     t.id, status, now ? now->project.dirs.api : project::Dirs{}.api, cause.empty() ? "" : "cause: " + cause + "\n",
                     note.empty() ? "" : "note: " + note + "\n");
}

std::string Desk::tier_for(const std::string& role, const std::string& fallback) {
  if (!cfg.task_tier.empty()) return cfg.task_tier;
  auto it = cfg.roles.find(role);
  std::string t = it == cfg.roles.end() ? fallback : it->second;
  return t == "auto" ? fallback : t;
}

std::string Desk::tier_for(const std::string& role, const std::string& fallback, std::string_view block) {
  if (auto p = cfg.pin(block, role); !p.tier.empty()) return p.tier;
  return tier_for(role, fallback);
}

void Desk::trail(const std::string& tid, const project::TrailEntry& e, const std::vector<std::string>& facts) {
  if (tid.empty()) return;
  std::vector<std::string> f(facts.begin(), facts.begin() + static_cast<long>(std::min<std::size_t>(facts.size(), 2)));
  if (auto r = tickets.append(tid, e, f); !r) spdlog::warn("ticket {}: {}", tid, r.error().message);
}

void Desk::note(const std::string& tid, const std::string& text) {
  project::TrailEntry e;
  e.type = project::TrailEntry::Type::Note;
  e.text = text;
  trail(tid, e);
}

void Desk::set_status(const std::string& tid, project::TicketStatus s) {
  if (!tid.empty()) (void)tickets.set_status(tid, s);
}

std::string Desk::last_tests(const std::string& block) {
  std::lock_guard lk(mu);
  auto st = analysis::Views(*idx).status(block);
  return st ? *st : "";
}

}  // namespace kk::agents
