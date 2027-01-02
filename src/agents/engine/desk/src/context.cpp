#include "kk/agents/context.hpp"

#include <algorithm>
#include <cstddef>
#include <fmt/format.h>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/types.hpp"
#include "kk/agents/used_declarations.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/handed.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/now.hpp"
#include "kk/project/page.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

namespace {

void list_tests(std::string& out, const fs::path& dir, const std::string& label);

void add_files(std::string& out, const fs::path& dir, const std::string& label, std::size_t inline_max, std::size_t& budget,
               bool list_only = false) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return;
  std::vector<fs::path> files;
  for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    const auto& e = *it;
    if (e.is_regular_file(ec) && project::is_code_file(e.path())) files.push_back(e.path());
  }
  std::sort(files.begin(), files.end());
  for (const auto& f : files) {
    auto name = label + base::rel_str(dir, f);
    auto size = fs::file_size(f, ec);
    if (list_only || size > inline_max || size > budget) {
      out += fmt::format("=== {} ({} bytes, use read_file)\n", name, size);
      continue;
    }
    auto text = base::read_file(f).value_or("");
    budget -= std::min(budget, text.size());
    out += fmt::format("=== {}\n{}{}", name, text, text.ends_with("\n") ? "" : "\n");
  }
}

// The files of an imported block's card (ADR 0027): small headers and sources whole, big ones by
// size (read by offset/limit or grep), data files by size, files of the card not written yet.
void add_listed(std::string& out, const fs::path& root, const std::vector<std::string>& files, std::size_t& budget) {
  constexpr std::size_t kHeader = 16384;
  constexpr std::size_t kSource = 8192;
  for (const auto& rel : files) {
    fs::path p = root / rel;
    std::error_code ec;
    if (!fs::exists(p, ec)) {
      out += fmt::format("=== {} (listed in the card, does not exist yet: create it)\n", rel);
      continue;
    }
    auto text = base::read_file(p).value_or("");
    auto lines = std::count(text.begin(), text.end(), '\n');
    if (!project::is_code_file(p)) {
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

void add_links(std::string& out, const project::Schema& s) {
  out += "--- links of the schema (wire exactly these)\n";
  for (const auto& l : s.links()) {
    if (l.kind == project::LinkKind::Use) continue;
    out += fmt::format("{} -{}-> {}\n", l.src_port.empty() ? l.src_block : l.src_block + ":" + l.src_port, project::to_string(l.kind),
                       l.dst_port.empty() ? l.dst_block : l.dst_block + ":" + l.dst_port);
  }
}

// The files right in the folder of a block (docs/adr/0086), without its card, tests and mocks: the text of code and
// pages up to `inline_max`, the rest by size.
void add_flat_files(std::string& out, const project::Schema& s, const std::string& block, const std::string& label,
                    std::size_t inline_max, std::size_t& budget) {
  const auto* b = s.find(block);
  if (b == nullptr) return;
  const auto dir = s.block_dir(block);
  std::error_code ec;
  for (const auto& f : project::flat_block_files(s, *b)) {
    const auto name = label + base::rel_str(dir, f);
    const auto size = fs::file_size(f, ec);
    if ((!project::is_code_file(f) && !project::is_page_file(f)) || size > inline_max || size > budget) {
      out += fmt::format("=== {} ({} bytes, use read_file)\n", name, size);
      continue;
    }
    auto text = base::read_file(f).value_or("");
    budget -= std::min(budget, text.size());
    out += fmt::format("=== {}\n{}{}", name, text, text.ends_with("\n") ? "" : "\n");
  }
}

// Data that reaches the block through a third one (docs/adr/0091): no link leads to the block that makes it, so its names
// would be guessed. And the other way: who reads what this block makes.
void add_handed(std::string& out, const project::Schema& s, const project::Block& b) {
  if (!project::shapes_on_cards(s.project)) return;
  auto add = [&](const std::string& head, const project::Block& other, const project::Handed& h, std::set<std::string>& said) {
    out += head;
    for (const auto& n : project::shape_notes(other, h)) {
      if (said.insert(n).second) out += "  note of " + other.id + ": " + base::truncate_utf8(n, 1200) + "\n";
    }
  };
  std::set<std::string> said, files;
  bool first = true;
  for (const auto& h : project::handed_data(s, b)) {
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
    for (const auto& h : project::handed_data(s, x)) {
      if (h.source != b.id) continue;
      if (std::exchange(first, false)) out += "--- who reads the data this block makes: keep to the names of the notes\n";
      add(fmt::format("{}() goes to {} as {} of {}()\n", h.source_fn, x.id, h.param, h.fn), x, h, said);
    }
  }
}

// What an agent of a block outside C/C++ works with: its files, those of the blocks it uses, its tests.
void add_flat_context(std::string& out, const project::Schema& s, const project::Block& b, Role role, std::size_t budget) {
  out += "--- files of this block\n";
  add_flat_files(out, s, b.id, "", 16384, budget);
  Sandbox sb(s, b.id, role);
  const bool style = project::is_style_block(s.project, b, s.root);
  out += style ? "--- the pages and scripts this stylesheet is for: the class names and ids they use are the ones to style, no others\n"
               : "--- files of the blocks this one uses (read-only)\n";
  for (const auto& n : sb.neighbor_blocks()) {
    const auto* nb = s.find(n);
    if (nb != nullptr && !nb->external() && n != "shared.probe") add_flat_files(out, s, n, n + ":", style ? 16384 : 6144, budget);
  }
  if (b.kind == project::BlockKind::Entry) add_links(out, s);
  else if (role == Role::Worker && !style) add_handed(out, s, b);
  const auto& label = s.project.dirs.tests;
  const auto tests = s.block_dir(b.id) / label;
  out += "--- " + label + "/unit\n";
  list_tests(out, tests / "unit", label + "/unit/");
  if (std::error_code ec; role == Role::Tester || fs::is_directory(tests / "contract", ec)) {
    out += "--- " + label + "/contract (written by the tester)\n";
    add_files(out, tests / "contract", label + "/contract/", role == Role::Tester ? 4096 : 0, budget, role != Role::Tester);
  }
}

// Tests of the block as a list: names say what is covered; one read_file shows a file.
void list_tests(std::string& out, const fs::path& dir, const std::string& label) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return;
  std::vector<fs::path> files;
  for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    const auto& e = *it;
    if (e.is_regular_file(ec) && project::is_code_file(e.path())) files.push_back(e.path());
  }
  std::sort(files.begin(), files.end());
  static const std::regex test_case(R"re(TEST_CASE\s*\(\s*"([^"]*)")re");
  for (const auto& f : files) {
    auto text = base::read_file(f).value_or("");
    std::vector<std::string> cases;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), test_case); it != std::sregex_iterator(); ++it) {
      cases.push_back("\"" + (*it)[1].str() + "\"");
    }
    std::size_t more = cases.size() > 8 ? cases.size() - 8 : 0;
    if (more > 0) cases.resize(8);
    out += fmt::format("=== {}{} ({} bytes, use read_file){}{}\n", label, base::rel_str(dir, f), text.size(),
                       cases.empty() ? "" : ": " + base::join(cases, ", "), more > 0 ? fmt::format(" and {} more", more) : "");
  }
}

// task: what the agent is asked (a worker of an imported block gets the headers its functions use).
std::string context_body(Desk& desk, Role role, const std::string& block, const std::string& task) {
  std::lock_guard lk(desk.mu);
  auto s = desk.schema();
  if (!s) return s.error().str();
  const auto& dirs = s->project.dirs;
  std::string out;
  switch (role) {
    case Role::Orchestrator: {
      out += "idea " + s->project.idea.value + "\n";
      out += analysis::Views(*desk.idx).overview();
      auto all = desk.tickets.list();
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
      if (auto n = project::load_now(desk.root); n && (!n->decided.empty() || !n->tried.empty())) {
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
      auto v = analysis::Views(*desk.idx).view(block, 1);
      out += v ? *v : v.error().message + "\n";
      return out;
    }
    case Role::Architect: {
      out += "idea " + s->project.idea.value + "\n";
      for (const auto& r : s->project.rules) out += "rule " + r.text + "\n";
      if (!s->blocks.empty()) {
        std::string parent = block.empty() ? "" : project::parent_id(block);
        if (parent.empty()) {
          out += analysis::Views(*desk.idx).overview({true});
        } else {
          auto v = analysis::Views(*desk.idx).view(parent, 1, {true});
          if (v) out += *v;
        }
        if (!block.empty()) {
          if (const auto* b = s->find(block)) {
            out += "--- card\n" + analysis::card_text_without_comments(*b);
            // The architect never rewrites a header blind (ADR 0020): an existing api/ is
            // shown to be updated in place; for a new leaf, a header of the project shows
            // the style to follow (free functions or interfaces, namespaces).
            std::size_t budget = 32 * 1024;
            auto own = s->block_dir(block) / dirs.api;
            std::error_code ec;
            if (b->has_code() && fs::is_directory(own, ec) && !fs::is_empty(own, ec)) {
              out += "--- current " + dirs.api + "/ of " + block + " (update it in place: keep its style, namespace and every "
                     "declaration the card still lists)\n";
              add_files(out, own, dirs.api + "/", 16384, budget);
            } else if (b->kind != project::BlockKind::Group) {
              std::string own_parent = project::parent_id(block);
              const project::Block* sample = nullptr;
              for (const auto& x : s->blocks) {
                if (x.id == block || !x.has_code() || x.kind == project::BlockKind::Shared) continue;
                auto d = s->block_dir(x.id) / dirs.api;
                if (!fs::is_directory(d, ec) || fs::is_empty(d, ec)) continue;
                if (sample == nullptr || project::parent_id(x.id) == own_parent) sample = &x;
                if (project::parent_id(x.id) == own_parent) break;
              }
              if (sample != nullptr) {
                out += "--- " + dirs.api + "/ of " + sample->id + " (the style of this project's headers: follow it)\n";
                add_files(out, s->block_dir(sample->id) / dirs.api, sample->id + ":" + dirs.api + "/", 4096, budget);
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
      if (b->kind == project::BlockKind::Group) {
        auto v = analysis::Views(*desk.idx).view(block, 1);
        out += v ? *v : "";
        std::size_t budget = 64 * 1024;
        for (const auto* l : s->leaves_under(block)) {
          if (project::flat_block(s->project, *l)) {
            add_flat_files(out, *s, l->id, l->id + ":", 16384, budget);
          } else {
            add_files(out, s->block_dir(l->id) / dirs.api, l->id + ":" + dirs.api + "/", 16384, budget);
          }
        }
        return out;
      }
      if (b->external()) {
        // An imported block (ADR 0027): the files of its card where they are, the declarations of
        // the linked blocks it uses (the most called first), the project's own build as its check.
        auto v = analysis::Views(*desk.idx).view(block, 2);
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
                                           base::join(focus, ", "));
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
            add_neighbor_api(out, s->block_dir(n) / dirs.api, n + ":" + dirs.api + "/", used, neighbor_budget);
            continue;
          }
          for (const auto& f : nb->file_list()) {
            fs::path p = s->root / f;
            if (!project::is_contract_file(p)) continue;  // headers, or the files of a language without them (ADR 0051)
            if (!add_used_declarations(out, p, f, used, neighbor_budget)) more.push_back(f);
          }
        }
        if (!more.empty()) {
          std::vector<std::string> first(more.begin(), more.begin() + static_cast<long>(std::min<std::size_t>(more.size(), 10)));
          out += fmt::format("(+{} more headers of linked blocks: {}{}; grep them or read_file)\n", more.size(), base::join(first, " "),
                             more.size() > first.size() ? " ..." : "");
        }
        out += "--- checks\nthe project's own build and tests (build(), test()); Karkas keeps no test files for an imported block\n";
        return out;
      }
      auto v = analysis::Views(*desk.idx).view(block, 2);
      out += v ? *v : v.error().message + "\n";
      std::size_t budget = 48 * 1024;
      if (project::flat_block(s->project, *b)) {
        add_flat_context(out, *s, *b, role, budget);
        return out;
      }
      out += "--- api (frozen contract)\n";
      add_files(out, s->block_dir(block) / dirs.api, dirs.api + "/", 16384, budget);
      Sandbox sb(*s, block, role);
      out += "--- neighbor api\n";
      auto used = used_identifiers(*s, block, role, v ? *v : std::string());
      for (const auto& n : sb.neighbor_blocks()) {
        if (n == "shared.probe") continue;
        add_neighbor_api(out, s->block_dir(n) / dirs.api, n + ":" + dirs.api + "/", used, budget);
      }
      if (b->kind == project::BlockKind::Entry) add_links(out, *s);
      if (role == Role::Worker) {
        out += "--- " + dirs.impl + "\n";
        add_files(out, s->block_dir(block) / dirs.impl, dirs.impl + "/", 8192, budget);
        out += "--- " + dirs.tests + "/unit\n";
        list_tests(out, s->block_dir(block) / dirs.tests / "unit", dirs.tests + "/unit/");
        out += "--- " + dirs.tests + "/contract (written by the tester)\n";
        add_files(out, s->block_dir(block) / dirs.tests / "contract", dirs.tests + "/contract/", 0, budget, true);
      } else {
        out += "--- " + dirs.mocks + "\n";
        add_files(out, s->block_dir(block) / dirs.mocks, dirs.mocks + "/", 12000, budget);
        out += "--- " + dirs.tests + "/contract (existing)\n";
        add_files(out, s->block_dir(block) / dirs.tests / "contract", dirs.tests + "/contract/", 4096, budget);
      }
      return out;
    }
    case Role::Designer:  // their context is made by their own steps (docs/adr/0093, 0095)
    case Role::Answerer:
    case Role::Assistant:
      break;
  }
  return out;
}

}  // namespace

std::string context_for(Desk& desk, Role role, const std::string& block, const std::string& task) {
  std::string out = context_body(desk, role, block, task);
  std::lock_guard lk(desk.mu);
  auto s = desk.schema();
  if (!s) return out;
  if (const auto* b = s->find(block); role == Role::Worker && b != nullptr && !b->gives.empty()) {
    if (!out.empty() && !out.ends_with('\n')) out += '\n';
    out += "--- what the parts of the block guarantee: others rely on it (docs/adr/0095)\n";
    for (const auto& g : b->gives) {
      if (!g.inner) out += fmt::format("{} {}{}\n", g.ref(), g.claim.str(), g.evidence.empty() ? "" : "  (" + base::join(g.evidence, ", ") + ")");
    }
  }
  const std::string at = role == Role::Orchestrator ? std::string() : block;
  auto section = project::pinned_section(at, project::pins_for(*s, at));
  if (section.empty()) return out;
  if (!out.empty() && !out.ends_with('\n')) out += '\n';
  return out + section;
}

}  // namespace kk::agents
