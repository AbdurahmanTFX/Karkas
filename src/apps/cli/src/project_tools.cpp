#include "project_tools.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <fmt/format.h>
#include <string>
#include <vector>

#include "app.hpp"
#include "kk/agents/brief.hpp"
#include "kk/agents/engine.hpp"
#include "kk/agents/router.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/cut.hpp"
#include "kk/edit/init.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/models/chat.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"
#include "kk/shop/taking.hpp"
#include "spec.hpp"

namespace kk::cli {

// Provided by cmd_test.cpp when the test pipeline is available.
std::string mcp_run_tests_text(const fs::path& root, const std::string& block);
bool have_test_pipeline();
// Provided by cmd_check.cpp.
std::string check_summary(const fs::path& root);
// Provided by cmd_done.cpp.
Result<std::string> done_text(const fs::path& root, const std::string& summary, const std::string& ask);

namespace {

// [agents] auto_approve in mode tool (docs/adr/0123): the change was checked, and a snapshot is there to go back to.
Result<std::string> apply_at_once(const fs::path& root, const project::Config& cfg, const std::string& id) {
  agents::EngineOptions o;
  o.analyzer = analyzer();
  auto e = agents::Engine::create(root, cfg, o);
  if (!e) return std::unexpected(e.error());
  auto said = (*e)->approve(id);
  if (!said) return kk::fail("propose", fmt::format("{} was proposed and could not be applied: {}", id, said.error().message));
  return fmt::format("applied {}\n{}", id, *said);
}

}  // namespace

Result<std::string> cut_piece(const fs::path& root, const std::string& who, const std::vector<std::string>& what, const std::string& id, const std::string& purpose) {
  const auto cfg = project::load_config(root);
  if (!cfg) return std::unexpected(cfg.error());
  const auto cut = edit::plan_cut(root, {what, id, purpose});
  if (!cut) return std::unexpected(cut.error());
  const auto change = edit::propose_change(root, who, "cut out of the uncut code: " + cut->card.id, cut->diff);
  if (!change) return std::unexpected(change.error());
  auto out = edit::to_text(*cut);
  if (!cfg->tool() || !cfg->auto_approve) return out + fmt::format("proposed {}. Stop here: the user has to approve it (karkas-gui, tab Changes, or `karkas approve {}`)\n", change->id, change->id);
  if (const auto done = apply_at_once(root, *cfg, change->id); !done) return std::unexpected(done.error());
  return out + fmt::format("applied {}. Before you change its code write tests of what others rely on, as it is now, in tests/border/{}/, and say on its card how they run "
                           "(kk_propose_change: ~ @block {}, - border wanted, + border \"<command>\"; {{out}} in it is an empty folder outside of the project). kk_done runs them against "
                           "the code as it was before this task and against yours. Where no test can reach: border none \"<why>\"\n",
                           change->id, cut->card.id, cut->card.id);
}

mcp::ServerOptions project_tools(const fs::path& root, analysis::Index& idx, const std::string& who) {
  mcp::ServerOptions o;
  o.version = KARKAS_VERSION;
  o.analyzer = analyzer();
  if (have_test_pipeline()) {
    o.run_tests = [root](const std::string& block) { return mcp_run_tests_text(root, block); };
  }
  o.check = [root] { return check_summary(root); };
  o.done = [root](const std::string& summary, const std::string& ask) { return done_text(root, summary, ask); };
  o.apply = [root](const std::string& id) -> Result<std::string> {
    const auto cfg = project::load_config(root);  // the person may have changed it since the last call
    if (!cfg) return std::unexpected(cfg.error());
    return cfg->tool() && cfg->auto_approve ? apply_at_once(root, *cfg, id) : std::string();
  };
  o.propose_change = [root, who](const std::string& reason, const std::string& diff, const std::string& lang) -> Result<std::string> {
    auto c = shop::propose_change(root, who, reason, diff, lang);
    if (!c) return std::unexpected(c.error());
    const auto cfg = project::load_config(root);
    std::string waits;
    if (cfg && cfg->tool() && cfg->auto_approve) {
      const auto schema = project::load_schema(root);
      // What others wrote is not altered behind their back: imported code has callers no card knows.
      const bool imported = schema && std::ranges::any_of(schema->blocks, [](const project::Block& b) { return b.external(); });
      if (imported) waits = edit::breaks_callers(*schema, c->diff);
      if (waits.empty()) return apply_at_once(root, *cfg, c->id);
      waits = "it is not applied at once, because " + waits + "; ";
    }
    return fmt::format("proposed {}. {}Stop here: ask the user to review and approve it (karkas-gui tab Changes, or "
                       "`karkas approve {}`). Cards it would write:\n{}",
                       c->id, waits, c->id, edit::preview_diff(root, c->diff));
  };
  if (const auto* s = idx.schema(); s != nullptr && std::ranges::any_of(s->blocks, [](const project::Block& b) { return b.box == project::Box::Open; })) {
    o.cut = [root, who](const std::vector<std::string>& what, const std::string& id, const std::string& purpose) { return cut_piece(root, who, what, id, purpose); };
  }
  o.changes = [root](const std::string& id) -> Result<std::string> {
    edit::ChangeStore store(root);
    if (id.empty()) {
      auto all = store.list();
      if (!all) return std::unexpected(all.error());
      std::string text;
      // What waits, and the last ones: the rest by its id (ADR 0088).
      constexpr std::size_t kLast = 5;
      std::size_t left = 0;
      for (std::size_t i = 0; i < all->size(); ++i) {
        const auto& c = (*all)[i];
        if (c.status.value != "pending" && i + kLast < all->size()) {
          ++left;
          continue;
        }
        text += fmt::format("{}  {:<9} {}  ({})\n", c.id, c.status.value, c.reason.value, c.from.value);
      }
      if (left > 0) text += fmt::format("({} older ones: kk_changes(id))\n", left);
      return text.empty() ? std::string("(no changes)\n") : text;
    }
    auto c = store.load(id);
    if (!c) return std::unexpected(c.error());
    return project::write_change(*c) + "\n" + edit::preview_diff(root, c->diff);
  };
  // Read karkas.toml on every call: the user may change the models while the session runs.
  o.model_for = [root, ix = &idx](const std::string& block, const std::string& role) -> Result<std::string> {
    auto cfg = project::load_config(root);
    if (!cfg) return std::unexpected(cfg.error());
    auto schema = project::load_schema(root);
    if (!schema) return std::unexpected(schema.error());
    auto c = agents::model_for(*cfg, *schema, ix->snapshot(), ix->runs(), block, role);
    if (!c) return std::unexpected(c.error());
    return agents::model_choice_text(*c);
  };
  o.model_hint = [root, ix = &idx](const std::string& block) -> std::string {
    auto cfg = project::load_config(root);
    auto schema = project::load_schema(root);
    if (!cfg || !schema) return {};
    auto c = agents::model_for(*cfg, *schema, ix->snapshot(), ix->runs(), block);
    // The block's pins come first: whoever works there follows them (docs/adr/0059).
    return project::pinned_section(block, project::pins_for(*schema, block)) + (c ? agents::model_choice_line(*c) : std::string());
  };
  // The newest chat of this project is the one that calls: it was written a moment ago.
  o.used_so_far = [root]() -> std::string {
    auto cfg = project::load_config(root);
    const auto all = models::project_chats(root, {}, 1);
    if (cfg) add_list_prices(*cfg);
    if (!cfg || all.empty() || base::unix_now() - all.front().at > 600) return {};
    return models::chat_line(*cfg, all.front());
  };
  o.ready = [root]() -> std::string {
    project::TicketStore store(root);
    auto all = store.list();
    if (!all) return all.error().str();
    auto schema = project::load_schema(root);
    return project::ticket_graph_text(project::ticket_graph(*all, schema ? &*schema : nullptr));
  };
  o.pins = [root](const std::string& block) -> std::string {
    auto schema = project::load_schema(root);
    if (!schema) return schema.error().str();
    auto text = project::pinned_section(block, project::pins_for(*schema, block));
    return text.empty() ? std::string("(no pins for ") + (block.empty() || block == "root" ? std::string("the project") : block) + ")\n" : text;
  };
  o.brief = [root, ix = &idx](const std::string& role, const std::string& block, const std::string& task) -> Result<std::string> {
    auto cfg = project::load_config(root);
    if (!cfg) return std::unexpected(cfg.error());
    if (cfg->tool()) (void)edit::renew_claude_agents(root, *cfg);  // a role of the project written since (docs/adr/0126)
    auto schema = project::load_schema(root);
    if (!schema) return std::unexpected(schema.error());
    auto order = agents::make_brief(root, *schema, *cfg, ix->snapshot(), ix->runs(), block, task, role);
    if (order && !block.empty()) *order += block_ai_text(root, block);
    return order;
  };
  o.review = [root, ix = &idx](const std::string& block) -> Result<std::string> {
    auto schema = project::load_schema(root);
    if (!schema) return std::unexpected(schema.error());
    return agents::make_review(root, *schema, ix->snapshot(), block);
  };
  // Ready blocks are for new projects: only a person brings one into imported code, karkas shop take --anyway (ADR 0096).
  if (const auto* s = idx.schema(); s != nullptr) {
    o.library = [root] { return fresh_library(root); };
    o.shop = !project::is_notes_project(s->project) && std::ranges::none_of(s->blocks, [](const project::Block& b) { return b.external(); });
  }
  // The formulas of the parts (ADR 0095), once the project has any: a dictionary or a divided block.
  if (const auto* s = idx.schema(); s != nullptr && (!s->words.own().empty() || std::ranges::any_of(s->blocks, [](const project::Block& b) { return !b.parts.empty(); }))) {
    o.spec_search = [ix = &idx](const std::string& task, int top, const std::string& why) {
      return guarantees::find_text(*open_book(*ix), task, {.top = static_cast<std::size_t>(std::max(top, 1)), .why = why});
    };
    o.spec_card = [ix = &idx](const std::string& what) -> Result<std::string> {
      const auto book = open_book(*ix);
      if (what == "words") return guarantees::words_text(book->schema().words);
      if (what == "state") return guarantees::overview_text(*book);
      return guarantees::card_text(*book, what);
    };
    o.spec_slice = [ix = &idx](const std::string& part, int budget) { return guarantees::slice_text(*open_book(*ix), part, budget); };
    o.spec_mark = [ix = &idx](const std::string& part, const std::string& formula) { return mark_part(*ix, part, formula); };
  }
  return o;
}

}  // namespace kk::cli
