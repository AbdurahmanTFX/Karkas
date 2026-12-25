#include "kk/agents/architect_tools.hpp"

#include <algorithm>
#include <filesystem>
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/prototype.hpp"
#include "kk/agents/tool_defs.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/project/compare.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"
#include "kk/project/validate.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/taking.hpp"
#include "tool_answers.hpp"

namespace kk::agents {

namespace fs = std::filesystem;

ArchitectToolHost::ArchitectToolHost(fs::path root, analysis::Index& idx, std::string scope, std::set<std::string> frozen)
    : root_(std::move(root)), idx_(idx), scope_(std::move(scope)), frozen_(std::move(frozen)) {}

bool ArchitectToolHost::may_write(const std::string& block) const {
  if (cards_) return project::in_scope(*cards_, block);
  if (scope_.empty()) return project::id_depth(block) == 1 || block.starts_with("shared.");
  return project::Schema::is_under(scope_, block);
}

std::vector<std::string> ArchitectToolHost::open_errors(const project::Schema& schema) const {
  std::vector<std::string> out;
  auto add = [&](const project::Issue& i) {
    if (i.severity == 'E' && (no_errors_ || !project::is_empty_group(i))) out.push_back(i.str());
  };
  const auto delta = project::compare_issues(before_.value_or(std::vector<project::Issue>{}), project::check_schema(schema));
  for (const auto& i : delta.added) add(i);
  for (const auto& i : delta.kept) {
    if (i.block.empty() ? scope_.empty() : may_write(i.block)) add(i);
  }
  return out;
}

std::vector<std::string> ArchitectToolHost::open_warnings(const project::Schema& schema) const {
  std::vector<std::string> out;
  for (const auto& i : project::compare_issues(before_.value_or(std::vector<project::Issue>{}), project::check_schema(schema)).added) {
    if (i.code == "W14" && may_write(i.block)) out.push_back(i.str());
  }
  return out;
}

std::vector<Tool> ArchitectToolHost::tools() const {
  std::vector<Tool> out;
  auto schema = project::load_schema(root_);
  const bool flat = schema && project::flat_blocks(schema->project);
  for (const char* n : {"view", "search", "write_card", "write_api", "propose_change", "report_architect"}) {
    if (flat && std::string_view(n) == "write_api") continue;  // a file is its own interface there (docs/adr/0086)
    out.push_back(tool_def(n));
  }
  if (sketch_) out.insert(out.end() - 1, tool_def("propose_alternative"));
  return schema ? in_own_folders(std::move(out), schema->project.dirs) : out;
}

namespace {

// Why a card is refused (a line its kind does not allow, no purpose or kind, a port named twice), "" when it is fine;
// `hint` gets what it may say better.
std::string card_errors(const project::Block& card, std::string& hint) {
  // The card's own errors (a line its kind does not allow, no purpose or kind, a port named twice) are refused now,
  // while the model can still fix them: Test_game's design ended with 6 E08 that blocked every ticket.
  project::Schema one;
  one.blocks.push_back(card);
  std::vector<std::string> own;
  for (const auto& i : project::check_schema(one)) {
    if (i.severity == 'E' && (i.code == "E02" || i.code == "E07" || i.code == "E08")) own.push_back(i.code + " " + i.message);
    if (i.code == "W04") hint += "; better: " + i.message;
  }
  if (!own.empty()) {
    // The lines its kind takes, from the table the check uses.
    std::string takes;
    if (card.kind) {
      // The lines of a formula are not the architect's: karkas spec and the marking write them (docs/adr/0095).
      static const std::set<std::string, std::less<>> kFormula = {"area", "part", "give", "need", "proof"};
      std::vector<std::string> names;
      for (const auto& d : project::directive_table()) {
        if (d.record != "block" || kFormula.contains(d.name)) continue;
        bool ok = d.kinds.empty();
        for (const auto& k : base::split(d.kinds, ',')) ok = ok || k == card.kind_name();
        if (ok) names.emplace_back(d.name);
      }
      takes = fmt::format(" {} {} block takes only: {}.", card.kind_name().starts_with('e') ? "An" : "A", card.kind_name(),
                          base::join(names, ", "));
    }
    return "the card has errors, nothing written: " + base::join(own, "; ") + "." + takes +
               " Fix the card and write it again (an entry's rules go to note).";
  }
  return {};
}

// The place of a new header in the api/ folder of a block: never outside it, also not through a symlink.
Result<fs::path> inside_api(const fs::path& root, const fs::path& api, const std::string& file) {
  fs::path fp(file);
  bool safe = !file.empty() && file.find('\\') == std::string::npos && file.find('\0') == std::string::npos &&
              fp.is_relative() && !fp.has_root_name() && !fp.has_root_directory() &&
              std::none_of(fp.begin(), fp.end(), [](const fs::path& p) { return p.empty() || p == "." || p == ".."; });
  auto ext = fp.extension().string();
  if (!safe || (ext != ".hpp" && ext != ".h")) return kk::fail("write_api", "file must be a relative .hpp or .h name");
  const fs::path root_norm = base::normalize(root);
  const fs::path api_dir = base::normalize(api);
  const fs::path lex_path = (api_dir / fp).lexically_normal();
  std::error_code ec;
  auto has_symlink_on_path = [&](const fs::path& base, const fs::path& full) {
    if (fs::is_symlink(base, ec)) return true;
    fs::path cur = base;
    for (const auto& part : full.lexically_relative(base)) {
      if (part.empty() || part == ".") continue;
      cur /= part;
      if (fs::is_symlink(cur, ec)) return true;
    }
    return false;
  };
  if (has_symlink_on_path(root_norm, lex_path)) return kk::fail("write_api", fmt::format("refusing to write {}/ through a symlink", api.filename().string()));
  const fs::path path = base::normalize(lex_path);
  if (!base::is_within(root_norm, api_dir) || !base::is_within(api_dir, path) || path == api_dir) {
    return kk::fail("write_api", fmt::format("file resolves outside the block's {}/ folder", api.filename().string()));
  }
  return path;
}

}  // namespace

ToolOutcome ArchitectToolHost::write_card(const project::Schema& schema, const nlohmann::json& in) {
  std::string id = base::json_text(in, "block");
  if (!base::is_block_path(id)) return err(fmt::format("'{}' is not a block id", id));
  if (!may_write(id)) {
    return err(fmt::format("{} is outside your scope ({})", id, cards_ ? base::join(*cards_, ", ") : scope_.empty() ? "top level" : scope_));
  }
  auto parent = project::parent_id(id);
  if (!parent.empty() && schema.find(parent) == nullptr) return err(fmt::format("write the card of {} first", parent));
  auto b = project::parse_block_text(base::json_text(in, "ksl"), id + "/block.ksl");
  if (!b) return err(b.error().str());
  if (b->id != id) return err(fmt::format("the card says @block {}, expected {}", b->id, id));
  if (b->from_shop()) {
    auto full = shop::fill_card(schema, shop::open_shop(root_), std::move(*b));
    if (!full) return err(full.error().message);
    b = std::move(full);
  }
  std::string hint;
  if (auto why = card_errors(*b, hint); !why.empty()) return err(why);
  if (const auto* old = schema.find(id); cards_ && old != nullptr && frozen_.contains(id)) {
    auto ports = [](const project::Block& x) {
      std::set<std::string> out;
      for (const auto& p : x.ports) out.insert(std::string(project::to_string(p.dir)) + " " + p.signature());
      return out;
    };
    if (ports(*old) != ports(*b)) {
      return err(fmt::format("the {}/ of {} is frozen: keep its fn, in and out lines, or change them with propose_change "
                             "('~ @block {}', then '+ fn ...' / '- fn ...')",
                             schema.project.dirs.api, id, id));
    }
  }
  auto path = schema.block_dir(id) / "block.ksl";
  if (auto r = base::write_file(path, project::write_block(*b)); !r) return err(r.error().message);
  written_.push_back(base::rel_str(root_, path));
  (void)idx_.update();
  return ok("wrote " + base::rel_str(root_, path) + hint);
}

ToolOutcome ArchitectToolHost::write_api(const project::Schema& schema, const nlohmann::json& in) {
  std::string id = base::json_text(in, "block");
  const auto* b = schema.find(id);
  if (b == nullptr) return err(fmt::format("write the card of {} first", id));
  if (!b->has_code()) return err(fmt::format("{} is a group: {}/ belongs to leaves", id, schema.project.dirs.api));
  if (!may_write(id)) return err(fmt::format("{} is outside your scope", id));
  if (frozen_.contains(id)) return err(fmt::format("{}/ of {} is frozen; propose a change instead", schema.project.dirs.api, id));
  const auto api_dir = schema.block_dir(id) / schema.project.dirs.api;
  const auto path = inside_api(root_, api_dir, base::json_text(in, "file"));
  if (!path) return err(path.error().message);
  if (auto r = base::write_file(*path, base::json_text(in, "code")); !r) return err(r.error().message);
  written_.push_back(base::rel_str(root_, *path));
  return ok("wrote " + base::rel_str(root_, *path));
}

ToolOutcome ArchitectToolHost::propose(const nlohmann::json& in) const {
  auto d = edit::parse_diff(base::json_text(in, "diff"));
  if (!d) return err(d.error().message);
  if (cards_) {
    if (auto ok_diff = shop::check_proposal(root_, base::json_text(in, "diff")); !ok_diff) return err("the change cannot be stored: " + ok_diff.error().message);
  }
  return done("change proposed; it waits for human approval");
}

ToolOutcome ArchitectToolHost::alternative(const nlohmann::json& in) {
  auto diff = base::json_text(in, "diff");
  if (auto ok_diff = shop::check_proposal(root_, diff); !ok_diff) return err("the alternative cannot be stored: " + ok_diff.error().message);
  auto ch = shop::propose_change(root_, "architect prototype", base::truncate_utf8(base::json_text(in, "title") + ": " + base::json_text(in, "reason"), 400), diff);
  if (!ch) return err("the alternative cannot be stored: " + ch.error().message);
  alternatives_.push_back(ch->id + " " + base::json_text(in, "title"));
  return ok(fmt::format("stored as {}: the human sees it on the schema and approves or rejects it", ch->id));
}

ToolOutcome ArchitectToolHost::report(const project::Schema& schema, const nlohmann::json& in) {
  // An error left in the cards blocks every ticket (docs/adr/0086): corrected here, while the model still has them in
  // its context. A model that cannot is let go after three times; the human reads the errors in the result.
  if (base::json_text(in, "status") != "failed" && refused_ < 3) {
    if (auto errors = open_errors(schema); !errors.empty()) {
      ++refused_;
      const auto more = errors.size() > 10 ? fmt::format("\n... and {} more", errors.size() - 10) : std::string();
      if (errors.size() > 10) errors.resize(10);
      return err("the cards have errors; correct them with write_card, then report:\n" + base::join(errors, "\n") + more);
    }
  }
  if (sketch_ && base::json_text(in, "status") == "done") {
    if (auto why = sketch_not_kept(schema, in); !why.empty()) return err(why);
  }
  if (auto open = open_warnings(schema); base::json_text(in, "status") == "done" && !warned_ && !open.empty()) {
    warned_ = true;
    if (open.size() > 12) open.resize(12);
    return err("the cards leave something open; correct it with write_card, then report (it is said once):\n" + base::join(open, "\n"));
  }
  return done("reported " + base::json_text(in, "status"));
}

std::string ArchitectToolHost::sketch_not_kept(const project::Schema& schema, const nlohmann::json& in) {
  auto s = *sketch_;
  for (auto& [k, v] : parse_sketch_map(base::json_text(in, "map"))) s.map[k] = v;
  auto check = check_sketch(s, shape_of(schema));
  auto open = unexplained_gaps(s, check, base::json_text(in, "deviations"));
  if (!open.empty()) {
    return "the human's prototype is not kept: " + base::join(open, "; ") +
               ". Keep it (the same ids; a renamed block goes into map as 'prototype_id -> block_id'; a dependency is a link "
               "between the two blocks or blocks inside them), or say in deviations why, naming each.";
  }
  map_ = s.map;
  deviations_ = base::json_text(in, "deviations");
  return {};
}

ToolOutcome ArchitectToolHost::call(const ToolCall& c) {
  bool bad = false;
  auto in = parse_input(c, bad);
  if (bad) return err("invalid JSON input");
  if (c.name == "view" || c.name == "search") return *query_tool(idx_, c.name, in, scope_);
  auto schema = project::load_schema(root_);
  if (!schema) return err(schema.error().message);
  if (!before_) before_ = project::check_schema(*schema);
  if (c.name == "write_card") return write_card(*schema, in);
  if (c.name == "write_api") return write_api(*schema, in);
  if (c.name == "propose_change") return propose(in);
  if (c.name == "propose_alternative" && sketch_) return alternative(in);
  if (c.name == "report") return report(*schema, in);
  return err("unknown tool " + c.name);
}

}  // namespace kk::agents
