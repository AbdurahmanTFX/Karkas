#include "kk/project/compare.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <deque>
#include <map>

#include "kk/base/text.hpp"
#include "kk/project/ksl.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::project {

namespace {

// The canonical lines of a card without comments, hist lines (the history changes with every ticket) and its formula
// (written after the code, compared by what it says and not by its lines, docs/adr/0095).
std::vector<std::string> card_lines(Block b) {
  b = without_formula(std::move(b));
  Trivia none;
  b.header = none;
  b.tail.clear();
  b.hist.clear();
  for (auto* s : {&b.purpose, &b.kind_text, &b.thread, &b.est, &b.lang, &b.origin, &b.box_text}) s->trivia = none;
  if (b.border) b.border->trivia = none;
  for (auto& p : b.ports) p.trivia = none;
  for (auto& c : b.calls) c.trivia = none;
  for (auto& u : b.uses) u.trivia = none;
  for (auto& s : b.states) s.trivia = none;
  for (auto& i : b.invs) i.trivia = none;
  for (auto& n : b.notes) n.trivia = none;
  for (auto& f : b.files) f.trivia = none;
  std::vector<std::string> out;
  for (const auto& l : base::split(write_block(b), '\n')) {
    auto t = base::trim(l);
    if (t.empty() || t.starts_with('#')) continue;
    out.emplace_back(l);
  }
  return out;
}

// a − b, each element counted, in a's order.
std::vector<std::string> minus(const std::vector<std::string>& a, const std::vector<std::string>& b) {
  std::map<std::string, int> n;
  for (const auto& x : b) ++n[x];
  std::vector<std::string> out;
  for (const auto& x : a) {
    if (auto it = n.find(x); it != n.end() && it->second > 0) {
      --it->second;
    } else {
      out.push_back(x);
    }
  }
  return out;
}

std::string link_text(const LinkInfo& l) {
  auto end = [](const std::string& b, const std::string& p) { return p.empty() ? b : b + ":" + p; };
  return fmt::format("{} {} -> {}", to_string(l.kind), end(l.src_block, l.src_port), end(l.dst_block, l.dst_port));
}

std::vector<std::string> link_texts(const Schema& s) {
  std::vector<std::string> out;
  for (const auto& l : s.links()) out.push_back(link_text(l));
  std::sort(out.begin(), out.end());
  return out;
}

BlockBrief brief(const Block& b) { return {b.id, std::string(b.kind_name()), b.purpose.value}; }

std::string issue_key(const Issue& i) {
  return fmt::format("{}\x1f{}\x1f{}\x1f{}\x1f{}", i.code, i.severity, i.block, i.message, i.loc.file);
}

std::size_t errors_in(const std::vector<Issue>& v) {
  return static_cast<std::size_t>(std::count_if(v.begin(), v.end(), [](const Issue& i) { return i.severity == 'E'; }));
}

std::string plural(std::size_t n, std::string_view word) { return fmt::format("{} {}{}", n, word, n == 1 ? "" : "s"); }

// Plain text inside Markdown: no tag, no emphasis, no link by accident (a message says "Result<T>").
std::string md_text(std::string_view s) {
  std::string out;
  for (char c : s) {
    switch (c) {
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '&': out += "&amp;"; break;
      case '*': case '_': case '`': case '[': case ']': case '\\': case '|':
        out += '\\';
        out += c;
        break;
      default: out += c;
    }
  }
  return out;
}

std::string md_code(std::string_view s) {
  if (s.find('`') != std::string_view::npos) return fmt::format("`` {} ``", s);
  return fmt::format("`{}`", s);
}

std::string where(const Issue& i) {
  if (i.loc.file.empty()) return {};
  return i.loc.line > 0 ? fmt::format("{}:{}", i.loc.file, i.loc.line) : i.loc.file;
}

std::string issue_md(const Issue& i) {
  auto at = where(i);
  return fmt::format("- **{} {}**{} {}{}\n", i.severity, i.code, i.block.empty() ? "" : " " + md_code(i.block), md_text(i.message),
                     at.empty() ? "" : " · " + md_code(at));
}

// Errors before warnings, each in the order of the check.
std::vector<Issue> errors_first(std::vector<Issue> v) {
  std::stable_partition(v.begin(), v.end(), [](const Issue& i) { return i.severity == 'E'; });
  return v;
}

void md_issues(std::string& out, const std::vector<Issue>& in, std::size_t max) {
  const auto v = errors_first(in);
  for (std::size_t k = 0; k < v.size() && k < max; ++k) out += issue_md(v[k]);
  if (v.size() > max) out += fmt::format("- … {} more (`karkas check`)\n", v.size() - max);
}

std::string new_counts(const IssueDelta& d) {
  auto e = errors_in(d.added);
  auto w = d.added.size() - e;
  std::vector<std::string> parts;
  if (e > 0) parts.push_back(plural(e, "new error"));
  if (w > 0) parts.push_back(plural(w, "new warning"));
  if (parts.empty()) parts.emplace_back("no new issues");
  if (!d.fixed.empty()) parts.push_back(fmt::format("{} fixed", d.fixed.size()));
  return base::join(parts, ", ");
}

std::string short_commit(const std::string& c) { return c.substr(0, 10); }

// "main (0123456789)", or only the short commit when the base was given as a commit.
std::string base_name(const CheckReport& r, bool markdown) {
  auto quoted = [&](const std::string& s) { return markdown ? md_code(s) : s; };
  if (!r.base_commit.empty() && r.base_commit.starts_with(r.base)) return quoted(short_commit(r.base_commit));
  return fmt::format("{} ({})", quoted(r.base), quoted(short_commit(r.base_commit)));
}

}  // namespace

bool SchemaDelta::empty() const {
  return added.empty() && removed.empty() && changed.empty() && links_added.empty() && links_removed.empty();
}

SchemaDelta compare_schemas(const Schema& base, const Schema& head) {
  SchemaDelta d;
  for (const auto& b : head.blocks) {
    const auto* old = base.find(b.id);
    if (old == nullptr) {
      d.added.push_back(brief(b));
      continue;
    }
    auto was = card_lines(*old);
    auto now = card_lines(b);
    CardDelta c{b.id, minus(was, now), minus(now, was)};
    if (!c.removed.empty() || !c.added.empty()) d.changed.push_back(std::move(c));
  }
  for (const auto& b : base.blocks) {
    if (head.find(b.id) == nullptr) d.removed.push_back(brief(b));
  }
  auto was = link_texts(base);
  auto now = link_texts(head);
  d.links_added = minus(now, was);
  d.links_removed = minus(was, now);
  return d;
}

IssueDelta compare_issues(const std::vector<Issue>& base, const std::vector<Issue>& head) {
  std::map<std::string, std::deque<std::size_t>> pool;
  for (std::size_t k = 0; k < base.size(); ++k) pool[issue_key(base[k])].push_back(k);
  std::vector<bool> matched(base.size(), false);
  IssueDelta d;
  for (const auto& i : head) {
    auto it = pool.find(issue_key(i));
    if (it != pool.end() && !it->second.empty()) {
      matched[it->second.front()] = true;
      it->second.pop_front();
      d.kept.push_back(i);
    } else {
      d.added.push_back(i);
    }
  }
  for (std::size_t k = 0; k < base.size(); ++k) {
    if (!matched[k]) d.fixed.push_back(base[k]);
  }
  return d;
}

std::string check_markdown(const CheckReport& r) {
  constexpr std::size_t kMaxIssues = 50;
  constexpr std::size_t kMaxCards = 20;
  constexpr std::size_t kMaxCardLines = 20;
  const auto errors = errors_in(r.issues);
  const auto warnings = r.issues.size() - errors;
  std::string out = "<!-- karkas-check -->\n";
  if (r.has_base) {
    out += fmt::format("### Karkas check: {}\n\n", new_counts(r.delta));
    out += fmt::format("Compared with {}: {}; now {} and {}, before {} and {}.\n", base_name(r, true), plural(r.blocks, "block"),
                       plural(errors, "error"), plural(warnings, "warning"), plural(r.base_errors, "error"),
                       plural(r.base_warnings, "warning"));
    if (!r.delta.added.empty()) {
      out += "\n#### New in this change\n";
      md_issues(out, r.delta.added, kMaxIssues);
    }
    if (!r.delta.fixed.empty()) {
      out += "\n#### Fixed\n";
      md_issues(out, r.delta.fixed, kMaxIssues);
    }
    if (!r.schema.empty()) {
      const auto& s = r.schema;
      out += "\n#### Schema\n";
      for (const auto& b : s.added) {
        out += fmt::format("- added {} ({}){}\n", md_code(b.id), b.kind, b.purpose.empty() ? "" : ": " + md_text(b.purpose));
      }
      for (const auto& b : s.removed) out += fmt::format("- removed {} ({})\n", md_code(b.id), b.kind);
      for (std::size_t k = 0; k < s.changed.size() && k < kMaxCards; ++k) {
        const auto& c = s.changed[k];
        out += fmt::format("- changed {}\n  ```diff\n", md_code(c.block));
        std::vector<std::string> lines;
        for (const auto& l : c.removed) lines.push_back("- " + l);
        for (const auto& l : c.added) lines.push_back("+ " + l);
        for (std::size_t n = 0; n < lines.size() && n < kMaxCardLines; ++n) out += "  " + lines[n] + "\n";
        if (lines.size() > kMaxCardLines) out += fmt::format("  … {} more lines\n", lines.size() - kMaxCardLines);
        out += "  ```\n";
      }
      if (s.changed.size() > kMaxCards) out += fmt::format("- … {} more cards changed\n", s.changed.size() - kMaxCards);
      auto links = [&](const char* what, const std::vector<std::string>& v) {
        if (v.empty()) return;
        std::vector<std::string> codes;
        for (std::size_t k = 0; k < v.size() && k < kMaxIssues; ++k) codes.push_back(md_code(v[k]));
        if (v.size() > kMaxIssues) codes.push_back(fmt::format("… {} more", v.size() - kMaxIssues));
        out += fmt::format("- links {}: {}\n", what, base::join(codes, ", "));
      };
      links("added", s.links_added);
      links("removed", s.links_removed);
    }
    if (!r.delta.kept.empty()) {
      auto e = errors_in(r.delta.kept);
      out += fmt::format("\n<details><summary>Still there: {}, {}</summary>\n\n", plural(e, "error"), plural(r.delta.kept.size() - e, "warning"));
      md_issues(out, r.delta.kept, kMaxIssues);
      out += "\n</details>\n";
    }
  } else {
    out += r.issues.empty() ? std::string("### Karkas check: no issues\n\n")
                            : fmt::format("### Karkas check: {}, {}\n\n", plural(errors, "error"), plural(warnings, "warning"));
    out += plural(r.blocks, "block") + ".\n";
    std::vector<Issue> errs, warns;
    for (const auto& i : r.issues) (i.severity == 'E' ? errs : warns).push_back(i);
    if (!errs.empty()) {
      out += "\n#### Errors\n";
      md_issues(out, errs, kMaxIssues);
    }
    if (!warns.empty()) {
      out += fmt::format("\n<details><summary>{}</summary>\n\n", plural(warns.size(), "warning"));
      md_issues(out, warns, kMaxIssues);
      out += "\n</details>\n";
    }
  }
  out += "\n<sub>karkas check: the KSL checks and drift D01–D13 of the schema against the code, no model involved.</sub>\n";
  return out;
}

std::string check_delta_text(const CheckReport& r) {
  std::string out = fmt::format("check against {}: {}\n", base_name(r, false), new_counts(r.delta));
  auto issues = [&](const char* title, const std::vector<Issue>& v) {
    if (v.empty()) return;
    out += std::string(title) + ":\n";
    for (const auto& i : errors_first(v)) out += "  " + i.str() + "\n";
  };
  issues("new", r.delta.added);
  issues("fixed", r.delta.fixed);
  const auto& s = r.schema;
  if (!s.empty()) {
    std::vector<std::string> parts;
    if (!s.added.empty()) parts.push_back("+" + plural(s.added.size(), "block"));
    if (!s.removed.empty()) parts.push_back("-" + plural(s.removed.size(), "block"));
    if (!s.changed.empty()) parts.push_back(fmt::format("{} changed", plural(s.changed.size(), "card")));
    if (!s.links_added.empty()) parts.push_back("+" + plural(s.links_added.size(), "link"));
    if (!s.links_removed.empty()) parts.push_back("-" + plural(s.links_removed.size(), "link"));
    out += "schema: " + base::join(parts, ", ") + "\n";
    for (const auto& b : s.added) out += fmt::format("  + block {} ({}){}\n", b.id, b.kind, b.purpose.empty() ? "" : ": " + b.purpose);
    for (const auto& b : s.removed) out += fmt::format("  - block {} ({})\n", b.id, b.kind);
    for (const auto& c : s.changed) {
      out += "  ~ " + c.block + "\n";
      for (const auto& l : c.removed) out += "      - " + l + "\n";
      for (const auto& l : c.added) out += "      + " + l + "\n";
    }
    for (const auto& l : s.links_added) out += "  + link " + l + "\n";
    for (const auto& l : s.links_removed) out += "  - link " + l + "\n";
  }
  if (!r.delta.kept.empty()) {
    auto e = errors_in(r.delta.kept);
    out += fmt::format("still there: {}, {} (karkas check lists them)\n", plural(e, "error"), plural(r.delta.kept.size() - e, "warning"));
  }
  return out;
}

}  // namespace kk::project
