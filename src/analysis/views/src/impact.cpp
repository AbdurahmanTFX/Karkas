// What breaks when a block or a link is removed (ADR 0053): a dry run of the checks on the schema
// without it. Nothing is written: the cards, the code and the index stay as they are.
#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <set>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/validate.hpp"

namespace kk::analysis {

namespace {

struct Checked {
  std::vector<project::Issue> issues;
  std::vector<ResolvedRef> refs;
};

std::string link_str(const project::LinkInfo& l) {
  auto end = [](const std::string& b, const std::string& p) { return p.empty() ? b : b + ":" + p; };
  return fmt::format("{} {} -> {}", project::to_string(l.kind), end(l.src_block, l.src_port), end(l.dst_block, l.dst_port));
}

// The issues of `after` that `before` does not have (each issue counted, so one more of the same is new).
std::vector<project::Issue> new_issues(const std::vector<project::Issue>& before, const std::vector<project::Issue>& after) {
  std::map<std::string, int> had;
  for (const auto& i : before) ++had[i.str()];
  std::vector<project::Issue> out;
  for (const auto& i : after) {
    if (auto it = had.find(i.str()); it != had.end() && it->second > 0) {
      --it->second;
    } else {
      out.push_back(i);
    }
  }
  return out;
}

// Removes the card line that declares `l` from its block in `s` (a data/event link keeps its in port,
// without the source).
void drop_declaration(project::Schema& s, const project::LinkInfo& l) {
  auto* b = s.find_mut(l.declared_in);
  if (b == nullptr) return;
  switch (l.kind) {
    case project::LinkKind::Data:
    case project::LinkKind::Event:
      for (auto& p : b->ports) {
        if (p.dir == project::PortDir::In && p.line == l.line && p.from) p.from.reset();
      }
      break;
    case project::LinkKind::Call:
      std::erase_if(b->calls, [&](const project::CallDecl& c) { return c.line == l.line; });
      break;
    case project::LinkKind::Use:
      std::erase_if(b->uses, [&](const project::UseDecl& u) { return u.line == l.line; });
      break;
    case project::LinkKind::State:
      std::erase_if(b->states, [&](const project::StateDecl& x) { return x.line == l.line; });
      break;
    case project::LinkKind::Ref:
      std::erase_if(b->refs, [&](const project::NoteRef& r) { return r.target == l.dst_block; });
      break;
  }
}

// "~ @block x" with the lines its card loses and gains.
std::string card_diff(const project::Block& before, const project::Block& after) {
  auto lines = [](const project::Block& b) {
    auto v = base::split(card_text_without_comments(b, true), '\n');
    std::erase_if(v, [](const std::string& l) { return base::trim(l).empty(); });
    return v;
  };
  auto old_lines = lines(before);
  auto new_lines = lines(after);
  std::string out;
  for (const auto& l : old_lines) {
    if (std::find(new_lines.begin(), new_lines.end(), l) == new_lines.end()) out += "  - " + l + "\n";
  }
  for (const auto& l : new_lines) {
    if (std::find(old_lines.begin(), old_lines.end(), l) == old_lines.end()) out += "  + " + l + "\n";
  }
  return out.empty() ? out : fmt::format("  ~ @block {}\n", before.id) + out;
}

// "title N:" (or "title:" when the title counts itself) and the rows, at most `max` of them.
void list(std::string& out, const std::string& title, const std::vector<std::string>& rows, bool count = true,
          std::size_t max = 20) {
  if (rows.empty()) return;
  out += count ? fmt::format("{} {}:\n", title, rows.size()) : title + ":\n";
  for (std::size_t i = 0; i < rows.size() && i < max; ++i) out += "  " + rows[i] + "\n";
  if (rows.size() > max) out += fmt::format("  ... {} more\n", rows.size() - max);
}

std::string issue_counts(const std::vector<project::Issue>& v) {
  auto errors = std::count_if(v.begin(), v.end(), [](const project::Issue& i) { return i.severity == 'E'; });
  auto warnings = static_cast<std::ptrdiff_t>(v.size()) - errors;
  std::vector<std::string> parts;
  if (errors > 0) parts.push_back(fmt::format("{} new error{}", errors, errors == 1 ? "" : "s"));
  if (warnings > 0) parts.push_back(fmt::format("{} new warning{}", warnings, warnings == 1 ? "" : "s"));
  return base::join(parts, ", ");
}

}  // namespace

Result<std::string> Views::removal_impact(std::string_view target_in, std::string_view kind, ICodeAnalyzer* analyzer) {
  std::unique_ptr<project::Schema> loaded;
  if (idx_.schema() == nullptr) {
    auto s = project::load_schema(idx_.root());
    if (!s) return std::unexpected(s.error());
    loaded = std::make_unique<project::Schema>(std::move(*s));
  }
  const project::Schema& before = idx_.schema() != nullptr ? *idx_.schema() : *loaded;
  const std::string target(base::trim(target_in));
  if (target.empty() || target == "root") return kk::fail("impact", "name a block, or a link as <a> <b>, a..b, or \"a->b\"");
  if (!kind.empty() && !project::parse_link_kind(kind)) return kk::fail("impact", fmt::format("unknown link kind '{}'", kind));

  const auto files = collect_code_files(before);
  auto state = project::StateStore(idx_.root()).load();
  // Facts once for every file; the check after the change sees the files that are left.
  const IndexFacts all = idx_.cached_facts(files, analyzer);
  auto check = [&](const project::Schema& s, const std::vector<CodeFile>& fl) {
    Checked c{project::check_schema(s), {}};
    if (analyzer == nullptr) return c;
    IndexFacts f;
    f.files = fl;
    for (const auto& x : fl) {
      if (auto it = all.facts.find(x.path); it != all.facts.end()) f.facts[x.path] = it->second;
    }
    for (const auto& b : s.blocks) {
      if (b.has_code()) f.api_hash[b.id] = block_api_hash(fl, b.id);
    }
    f.state = state ? &*state : nullptr;
    auto out = analyzer->check(s, f);
    c.issues.insert(c.issues.end(), out.issues.begin(), out.issues.end());
    c.refs = std::move(out.refs);
    return c;
  };
  const Checked was = check(before, files);
  project::Schema after = before;
  const auto links = before.links();
  std::string out;
  std::string diff;
  std::vector<project::Issue> added;
  std::vector<std::string> breaks;  // the verdict's parts
  std::set<std::string> touched;    // other cards the change edits
  std::vector<std::string> gone_dirs;

  auto sep = target.find("->");
  if (sep == std::string::npos) sep = target.find("..");
  if (sep != std::string::npos) {
    // --- the links from a's subtree to b's subtree ----------------------------------------------
    const std::string a(base::trim(target.substr(0, sep)));
    const std::string b(base::trim(target.substr(sep + 2)));
    for (const auto& id : {a, b}) {
      if (id.empty() || before.find(id) == nullptr) return kk::fail("impact", fmt::format("unknown block '{}'", id));
    }
    std::vector<const project::LinkInfo*> cut;
    bool reverse = false;
    for (const auto& l : links) {
      if (!kind.empty() && project::to_string(l.kind) != kind) continue;
      if (project::Schema::is_under(a, l.src_block) && project::Schema::is_under(b, l.dst_block)) cut.push_back(&l);
      if (project::Schema::is_under(b, l.src_block) && project::Schema::is_under(a, l.dst_block)) reverse = true;
    }
    if (cut.empty()) {
      return kk::fail("impact", fmt::format("no {}link {} -> {}{}", kind.empty() ? "" : std::string(kind) + " ", a, b,
                                            reverse ? fmt::format(" (there is {} -> {})", b, a) : ""));
    }
    out = fmt::format("@impact remove links {} -> {}{} (dry run: nothing is changed)\n", a, b,
                      kind.empty() ? "" : " kind=" + std::string(kind));
    std::vector<std::string> rows;
    for (const auto* l : cut) {
      const auto* decl = before.find(l->declared_in);
      rows.push_back(fmt::format("{}  declared {}:{}", link_str(*l), decl != nullptr ? decl->file : l->declared_in, l->line));
      drop_declaration(after, *l);
      touched.insert(l->declared_in);
    }
    list(out, "links removed", rows);
    for (const auto& id : touched) diff += card_diff(*before.find(id), *after.find(id));
    added = new_issues(was.issues, check(after, files).issues);
    // The code of a's subtree that uses b's: it needs one of the links (the new issues say which).
    int uses = 0;
    for (const auto& r : was.refs) {
      if (project::Schema::is_under(a, r.from_block) && project::Schema::is_under(b, r.to_block)) ++uses;
    }
    if (uses > 0) out += fmt::format("code of {} that uses {}: {} reference{}\n", a, b, uses, uses == 1 ? "" : "s");
  } else {
    // --- a block and everything inside it ---------------------------------------------------------
    const auto* blk = before.find(target);
    if (blk == nullptr) return kk::fail("impact", fmt::format("unknown block '{}'", target));
    auto inside = [&](const std::string& id) { return project::Schema::is_under(target, id); };
    std::vector<std::string> gone;
    for (const auto& x : before.blocks) {
      if (!inside(x.id)) continue;
      gone.push_back(x.id);
      if (!x.dir.empty()) gone_dirs.push_back(x.dir + "/");
    }
    std::vector<CodeFile> left;
    int lines = 0;
    int own_files = 0;
    for (const auto& f : files) {
      if (!f.block.empty() && inside(f.block)) {
        ++own_files;
        lines += f.lines;
      } else {
        left.push_back(f);
      }
    }
    out = fmt::format("@impact remove {} (dry run: nothing is changed)\n", target);
    out += fmt::format("removes {} block{}{}, {} code file{} ({} lines)\n", gone.size(), gone.size() == 1 ? "" : "s",
                       gone.size() > 1 ? " (" + base::join(std::vector<std::string>(gone.begin() + 1, gone.end()), ", ") + " inside)" : "",
                       own_files, own_files == 1 ? "" : "s", lines);
    // Links with one end inside: those declared outside are card lines of other blocks that go too
    // (listed first), those declared inside go with the block.
    std::vector<std::string> rows;
    std::vector<std::string> with_it;
    for (const auto& l : links) {
      if (inside(l.src_block) == inside(l.dst_block)) continue;
      if (inside(l.declared_in)) {
        with_it.push_back(link_str(l) + "  goes with it");
        continue;
      }
      const auto* decl = before.find(l.declared_in);
      rows.push_back(fmt::format("{}  declared in {} {}:{}", link_str(l), l.declared_in, decl != nullptr ? decl->file : "", l.line));
      drop_declaration(after, l);
      touched.insert(l.declared_in);
    }
    rows.insert(rows.end(), with_it.begin(), with_it.end());
    list(out, "links cut", rows);
    // The code outside that includes, imports or calls the removed blocks: it no longer builds.
    std::map<std::string, std::vector<std::string>> by_file;
    int refs = 0;
    for (const auto& r : was.refs) {
      if (!inside(r.to_block) || inside(r.from_block)) continue;
      by_file[r.from_file].push_back(fmt::format("{} {}", r.line, r.kind));
      ++refs;
    }
    std::vector<std::string> code_rows;
    for (const auto& [file, at] : by_file) code_rows.push_back(file + ": " + base::join(at, ", "));
    list(out,
         fmt::format("code outside that uses it, it no longer builds ({} reference{} in {} file{})", refs, refs == 1 ? "" : "s",
                     code_rows.size(), code_rows.size() == 1 ? "" : "s"),
         code_rows, false);
    if (refs > 0) breaks.push_back(fmt::format("{} code reference{} outside", refs, refs == 1 ? "" : "s"));
    std::vector<std::string> open;
    for (const auto& t : idx_.snapshot().tickets) {
      if (t.status != "closed" && !t.current_block.empty() && inside(t.current_block)) open.push_back(t.id);
    }
    if (!open.empty()) out += "open tickets on it: " + base::join(open, ", ") + "\n";
    // The schema without it: its cards, the issues found when they were loaded and its place in its parent.
    std::erase_if(after.blocks, [&](const project::Block& x) { return inside(x.id); });
    std::erase_if(after.issues, [&](const project::Issue& i) { return !i.block.empty() && inside(i.block); });
    if (auto* parent = after.find_mut(blk->parent); parent != nullptr) std::erase(parent->children, target);
    for (const auto& id : gone) diff += "  - @block " + id + "\n";
    for (const auto& id : touched) diff += card_diff(*before.find(id), *after.find(id));
    added = new_issues(was.issues, check(after, left).issues);
  }

  // Not news of the change: the program writes CMakeLists.txt again after an approval, and the files in
  // the folders of removed blocks go with them.
  std::erase_if(added, [&](const project::Issue& i) {
    if (i.code == "D07" && i.severity == 'W') return true;
    return i.code == "D06" && std::any_of(gone_dirs.begin(), gone_dirs.end(), [&](const std::string& d) { return i.loc.file.starts_with(d); });
  });
  if (analyzer == nullptr) out += "code not checked (no analyzer): only the cards\n";
  std::vector<std::string> issue_rows;
  for (const auto& i : added) issue_rows.push_back(i.str());
  list(out, "new issues", issue_rows);
  if (!added.empty()) breaks.insert(breaks.begin(), issue_counts(added));
  if (!diff.empty()) out += "change that removes it (kk_propose_change checks it):\n" + diff;
  std::string edits;
  if (!touched.empty()) {
    edits = fmt::format("; the change edits the card{} of {}", touched.size() == 1 ? "" : "s",
                        base::join(std::vector<std::string>(touched.begin(), touched.end()), ", "));
  }
  out += breaks.empty() ? "verdict: safe, nothing else breaks" + edits + "\n" : "verdict: breaks: " + base::join(breaks, "; ") + edits + "\n";
  return out;
}

}  // namespace kk::analysis
