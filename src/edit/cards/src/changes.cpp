#include "kk/edit/changes.hpp"

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/api_edit.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <map>
#include <set>

namespace kk::edit {

namespace fs = std::filesystem;

fs::path ChangeStore::file(std::string_view id) const { return root_ / ".karkas" / "changes" / (std::string(id) + ".ksl"); }

Result<project::Change> ChangeStore::create(std::string from, std::string reason, std::vector<project::DiffLine> diff, const ChangeExtras& with) const {
  auto dir = root_ / ".karkas" / "changes";
  std::error_code ec;
  fs::create_directories(dir, ec);
  int max = 0;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    auto stem = e.path().stem().string();
    if (stem.size() > 2 && stem[0] == 'C' && stem[1] == '-') {
      int n = 0;
      std::from_chars(stem.data() + 2, stem.data() + stem.size(), n);
      max = std::max(max, n);
    }
  }
  project::Change c;
  c.id = fmt::format("C-{:04d}", max + 1);
  c.from = {std::move(from), {}, 0, 0, true};
  c.reason = {std::move(reason), {}, 0, 0, true};
  if (!with.lang.empty()) c.lang = {with.lang, {}, 0, 0, true};
  for (const auto& f : with.folders) c.folders.push_back({f, {}, 0, 0, true});
  c.status = {"pending", {}, 0, 0, true};
  c.diff = std::move(diff);
  if (auto r = base::write_file(file(c.id), project::write_change(c)); !r) return std::unexpected(r.error());
  return c;
}

Result<project::Change> ChangeStore::load(std::string_view id) const {
  auto p = file(id);
  if (!fs::exists(p)) return kk::fail("changes", fmt::format("no change {}", id));
  auto text = base::read_file(p);
  if (!text) return std::unexpected(text.error());
  return project::parse_change_text(*text, base::rel_str(root_, p));
}

Result<std::vector<project::Change>> ChangeStore::list() const {
  std::vector<project::Change> out;
  std::error_code ec;
  std::vector<fs::path> files;
  for (const auto& e : fs::directory_iterator(root_ / ".karkas" / "changes", ec)) {
    if (e.path().extension() == ".ksl") files.push_back(e.path());
  }
  std::sort(files.begin(), files.end());
  for (const auto& f : files) {
    auto c = load(f.stem().string());
    if (!c) return std::unexpected(c.error());
    out.push_back(std::move(*c));
  }
  return out;
}

VoidResult ChangeStore::set_status(std::string_view id, std::string_view status) const {
  auto c = load(id);
  if (!c) return std::unexpected(c.error());
  // The cards of an approved change are written: another status would say they are not (T-0015).
  if (c->status.value == "approved") return kk::fail("changes", fmt::format("{} is approved, its cards are written: propose the change that takes it back", id));
  c->status.value = std::string(status);
  return base::write_file(file(id), project::write_change(*c));
}

std::string normalize_block_proposal(std::string_view prop, std::string_view own_block) {
  std::vector<std::string> kept;
  for (const auto& raw : base::split(prop, '\n', false)) {
    auto line = base::trim(raw);
    if (line.starts_with("```")) continue;
    kept.emplace_back(raw);
  }
  std::string cleaned = base::join(kept, "\n");
  if (base::trim(cleaned).empty()) return {};
  if (!own_block.empty()) {
    for (const auto& raw : kept) {
      auto line = base::trim(raw);
      if (line.empty()) continue;
      if ((line.starts_with("+ ") || line.starts_with("- ") || line.starts_with("+\t") || line.starts_with("-\t")) &&
          !base::trim(line.substr(1)).starts_with("@block ")) {
        return "~ @block " + std::string(own_block) + "\n" + cleaned;
      }
      break;
    }
  }
  return cleaned;
}

Result<std::vector<project::DiffLine>> parse_diff(std::string_view text) {
  std::vector<project::DiffLine> out;
  int n = 0;
  for (const auto& raw : base::split(text, '\n', false)) {
    ++n;
    auto line = base::trim(raw);
    if (line.empty() || line.starts_with("```")) continue;
    char op = line[0];
    if ((op != '+' && op != '-' && op != '~') || (line.size() > 1 && line[1] != ' ' && line[1] != '\t')) {
      return kk::fail("diff", fmt::format("diff line {} must start with '+ ', '- ' or '~ ': {}", n, line));
    }
    out.push_back(project::DiffLine{op, std::string(base::trim(line.substr(1))), n});
  }
  return out;
}

namespace {

struct Edit {
  bool is_new = false;
  bool remove_block = false;
  std::vector<std::string> add;
  std::vector<std::string> remove;
};

std::vector<std::string> card_lines(const project::Block& b) {
  auto text = project::write_block(b);
  auto lines = base::split(text, '\n', false);
  if (!lines.empty() && lines.back().empty()) lines.pop_back();
  return lines;
}

// Canonical form of one card line ("call  a:b" → "call    a:b").
Result<std::string> canonical_line(const std::string& id, const std::string& line) {
  auto b = project::parse_block_text("@block " + id + "\n" + line + "\n", "diff");
  if (!b) return std::unexpected(b.error());
  auto lines = card_lines(*b);
  if (lines.size() != 2) return kk::fail("diff", "expected one card line: " + line);
  return lines[1];
}

Result<std::map<std::string, std::string>> compute(const fs::path& root, const std::vector<project::DiffLine>& diff,
                                                       project::Schema& schema) {
  std::map<std::string, Edit> edits;
  std::vector<std::string> order;
  std::string current;
  for (const auto& d : diff) {
    std::string_view t = d.text;
    bool header = t.starts_with("@block ");
    std::string id = header ? std::string(base::trim(t.substr(7))) : "";
    if (d.op == '~') {
      if (!header) return kk::fail("diff", fmt::format("line {}: '~' selects a record: '~ @block <id>'", d.line));
      if (schema.find(id) == nullptr) return kk::fail("diff", fmt::format("line {}: no block {}", d.line, id));
      current = id;
      if (!edits.contains(id)) order.push_back(id);
      edits[id];
      continue;
    }
    if (header) {
      if (!base::is_block_path(id)) return kk::fail("diff", fmt::format("line {}: bad block id '{}'", d.line, id));
      if (d.op == '+') {
        if (schema.find(id) != nullptr) return kk::fail("diff", fmt::format("line {}: block {} already exists", d.line, id));
        edits[id].is_new = true;
      } else {
        if (schema.find(id) == nullptr) return kk::fail("diff", fmt::format("line {}: no block {}", d.line, id));
        edits[id].remove_block = true;
      }
      if (std::find(order.begin(), order.end(), id) == order.end()) order.push_back(id);
      current = id;
      continue;
    }
    if (current.empty()) return kk::fail("diff", fmt::format("line {}: select a block first ('~ @block <id>')", d.line));
    if (is_const_line(d.text)) continue;  // a constant goes into api/, not into the card (ADR 0026)
    (d.op == '+' ? edits[current].add : edits[current].remove).push_back(d.text);
  }
  std::map<std::string, std::string> out;  // id → new card text ("" = remove)
  for (const auto& id : order) {
    const auto& e = edits[id];
    if (e.remove_block) {
      out[id] = "";
      continue;
    }
    std::vector<std::string> lines;
    if (e.is_new) {
      lines.push_back("@block " + id);
    } else {
      lines = card_lines(*schema.find(id));
    }
    for (const auto& r : e.remove) {
      auto c = canonical_line(id, r);
      if (!c) return std::unexpected(c.error());
      auto it = std::find(lines.begin() + 1, lines.end(), *c);
      if (it == lines.end()) return kk::fail("diff", fmt::format("{}: no line '{}' to remove", id, r));
      lines.erase(it);
    }
    for (const auto& a : e.add) lines.push_back(a);
    auto text = base::join(lines, "\n") + "\n";
    auto parsed = project::parse_block_text(text, id + "/block.ksl");
    if (!parsed) return kk::fail("diff", fmt::format("{}: {}", id, parsed.error().message));
    out[id] = project::write_block(*parsed);
  }
  (void)root;
  return out;
}

}  // namespace

namespace {

Result<ApplyResult> apply_or_check(const fs::path& root, const std::vector<project::DiffLine>& diff,
                                       const std::vector<std::string>& tolerate, bool write) {
  auto schema = project::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  auto cards = compute(root, diff, *schema);
  if (!cards) return std::unexpected(cards.error());
  // Check the resulting schema in memory before writing anything.
  project::Schema next = *schema;
  for (const auto& [id, text] : *cards) {
    std::erase_if(next.blocks, [&](const project::Block& b) { return b.id == id; });
    if (text.empty()) continue;
    auto b = project::parse_block_text(text, id + "/block.ksl");
    if (!b) return std::unexpected(b.error());
    b->dir = base::rel_str(root, next.block_dir(id));
    b->file = b->dir + "/block.ksl";
    b->parent = project::parent_id(id);
    b->depth = project::id_depth(id);
    next.blocks.push_back(std::move(*b));
  }
  std::sort(next.blocks.begin(), next.blocks.end(), [](const project::Block& a, const project::Block& b) { return a.id < b.id; });
  for (auto& b : next.blocks) b.children.clear();
  for (auto& b : next.blocks) {
    if (b.parent.empty()) continue;
    if (auto* p = next.find_mut(b.parent)) p->children.push_back(b.id);
  }
  ApplyResult out;
  for (const auto& i : project::validate(next)) {
    bool touched = cards->contains(i.block) || i.block.empty();
    bool tolerated = std::find(tolerate.begin(), tolerate.end(), i.code) != tolerate.end();
    if (i.severity == 'E' && touched && !tolerated) out.issues.push_back(i);
  }
  for (const auto& [id, text] : *cards) {
    if (!text.empty() && project::parent_id(id) != "" && next.find(project::parent_id(id)) == nullptr) {
      out.issues.push_back(project::Issue{"E01", 'E', id, "parent block " + project::parent_id(id) + " does not exist", {}});
    }
  }
  if (!out.issues.empty()) return out;
  for (const auto& [id, text] : *cards) {
    auto path = next.block_dir(id) / "block.ksl";
    if (!write) {
      out.files.push_back(base::rel_str(root, path));
      continue;
    }
    if (text.empty()) {
      std::error_code ec;
      fs::remove(path, ec);
    } else if (auto r = base::write_file(path, text); !r) {
      return std::unexpected(r.error());
    }
    out.files.push_back(base::rel_str(root, path));
  }
  return out;
}

}  // namespace

Result<ApplyResult> apply_diff(const fs::path& root, const std::vector<project::DiffLine>& diff,
                                   const std::vector<std::string>& tolerate) {
  return apply_or_check(root, diff, tolerate, true);
}

Result<ApplyResult> check_diff(const fs::path& root, const std::vector<project::DiffLine>& diff) {
  return apply_or_check(root, diff, {}, false);
}

Result<void> check_proposal(const fs::path& root, std::string_view diff_text) {
  auto lines = parse_diff(diff_text);
  if (!lines) return std::unexpected(lines.error());
  if (std::none_of(lines->begin(), lines->end(), [](const project::DiffLine& d) { return d.op != '~'; })) {
    return kk::fail("change", "the diff changes no card (only '~' selections)");
  }
  auto consts = change_constants(*lines);
  if (!consts) return std::unexpected(consts.error());
  if (!consts->empty()) {
    auto schema = project::load_schema(root);
    if (!schema) return std::unexpected(schema.error());
    if (auto why = check_constants(*schema, *consts); !why.empty()) return kk::fail("change", why);
  }
  auto r = check_diff(root, *lines);
  if (!r) return std::unexpected(r.error());
  if (!r->issues.empty()) {
    std::string text = "the change breaks the schema checks:";
    for (const auto& i : r->issues) text += "\n  " + i.str();
    return kk::fail("change", text);
  }
  // A change of constants only writes no card, which is fine.
  if (r->files.empty() && consts->empty()) return kk::fail("change", "the diff changes no card");
  return {};
}

namespace {

std::string most_common(const std::vector<std::string>& xs) {
  std::map<std::string, int> n;
  for (const auto& x : xs) ++n[x];
  std::string best;
  int top = 0;
  for (const auto& [x, c] : n) {
    if (c > top) best = x, top = c;
  }
  return best;
}

bool is_header_path(const fs::path& p) {
  auto e = p.extension().string();
  return e == ".h" || e == ".hh" || e == ".hpp" || e == ".hxx";
}

// "pilot_statistics" -> "PilotStatistics"
std::string camel(const std::string& s) {
  std::string out;
  bool up = true;
  for (char c : s) {
    if (c == '_' || c == '-') {
      up = true;
      continue;
    }
    out += up ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
    up = false;
  }
  return out;
}

}  // namespace

// A new block with code in an imported project gets the files it will be written in, named as the project names
// its files (docs/adr/0030): Endless Sky's round 3 orchestrator proposed two new leaves without `files`, their
// workers found only a block.ksl ("no api/, no impl/") and the ticket escalated. The folder and the extensions
// are those of the code files of the block's siblings (or of the blocks it calls or uses), the name its first
// `note types:` type or its last id segment, lower case where the siblings' files are.
std::string name_new_block_files(const fs::path& root, std::string_view diff_text) {
  auto lines = parse_diff(diff_text);
  auto schema = project::load_schema(root);
  if (!lines || !schema) return std::string(diff_text);
  if (std::none_of(schema->blocks.begin(), schema->blocks.end(), [](const project::Block& b) { return b.external(); })) {
    return std::string(diff_text);  // a project of Karkas's own: code under blocks/
  }
  struct New {
    std::string id;
    int header_line = 0;
    std::string kind = "leaf";
    bool has_files = false;
    std::string type;
    std::vector<std::string> links;  // the blocks of its call and use lines
  };
  std::vector<New> fresh;
  New* cur = nullptr;
  for (const auto& d : *lines) {
    std::string_view t = d.text;
    if (t.starts_with("@block ")) {
      cur = nullptr;
      if (d.op == '+') {
        fresh.push_back({std::string(base::trim(t.substr(7))), d.line});
        cur = &fresh.back();
      }
      continue;
    }
    if (cur == nullptr || d.op != '+') continue;
    auto words = base::split_ws(t);
    if (words.empty()) continue;
    if (words[0] == "kind" && words.size() > 1) cur->kind = words[1];
    if (words[0] == "files") cur->has_files = true;
    if (words[0] == "note" && words.size() > 2 && words[1] == "types:" && cur->type.empty()) {
      cur->type = words[2];
      while (!cur->type.empty() && (cur->type.back() == ',' || cur->type.back() == ';' || cur->type.back() == '.')) cur->type.pop_back();
    }
    if ((words[0] == "call" || words[0] == "use") && words.size() > 1) {
      cur->links.push_back(words[1].substr(0, words[1].find(':')));
    }
  }
  std::map<int, std::string> insert_after;  // diff line -> "files ..." line
  std::set<std::string> taken;
  for (const auto& b : schema->blocks) {
    for (const auto& f : b.file_list()) taken.insert(f);
  }
  for (const auto& n : fresh) {
    if (n.has_files || (n.kind != "leaf" && n.kind != "entry" && n.kind != "shared")) continue;
    auto parent = n.id.substr(0, n.id.rfind('.') == std::string::npos ? 0 : n.id.rfind('.'));
    auto files_of = [&](auto pick) {
      std::vector<fs::path> out;
      for (const auto& b : schema->blocks) {
        if (!pick(b)) continue;
        for (const auto& f : b.file_list()) {
          if (project::is_code_file(fs::path(f))) out.emplace_back(f);
        }
      }
      return out;
    };
    auto near = files_of([&](const project::Block& b) { return b.parent == parent && !parent.empty(); });
    if (near.empty()) {
      near = files_of([&](const project::Block& b) { return std::find(n.links.begin(), n.links.end(), b.id) != n.links.end(); });
    }
    if (near.empty()) near = files_of([](const project::Block& b) { return b.external(); });
    std::vector<std::string> src_dirs, hdr_dirs, src_ext, hdr_ext;
    bool lower = true;
    for (const auto& p : near) {
      (is_header_path(p) ? hdr_dirs : src_dirs).push_back(p.parent_path().generic_string());
      (is_header_path(p) ? hdr_ext : src_ext).push_back(p.extension().string());
      auto stem = p.stem().string();
      if (std::any_of(stem.begin(), stem.end(), [](unsigned char c) { return std::isupper(c); })) lower = false;
    }
    auto last = n.id.substr(n.id.rfind('.') == std::string::npos ? 0 : n.id.rfind('.') + 1);
    std::string name = lower ? last : (n.type.empty() ? camel(last) : n.type);
    std::vector<std::string> files;
    if (n.kind != "shared" && !src_dirs.empty()) {
      auto dir = fs::path(most_common(src_dirs));
      files.push_back((dir / (name + most_common(src_ext))).generic_string());
    }
    if (!hdr_dirs.empty()) {
      auto dir = fs::path(most_common(hdr_dirs));
      files.push_back((dir / (name + most_common(hdr_ext))).generic_string());
    }
    if (files.empty() || std::any_of(files.begin(), files.end(), [&](const std::string& f) { return taken.contains(f); })) {
      continue;  // nothing to go by, or the name is another block's file: the proposal stays as it is
    }
    for (const auto& f : files) taken.insert(f);
    insert_after[n.header_line] = "+ files   " + base::join(files, " ");
  }
  if (insert_after.empty()) return std::string(diff_text);
  std::string out;
  int line = 0;
  for (const auto& raw : base::split(diff_text, '\n', false)) {
    ++line;
    out += raw + "\n";
    if (auto it = insert_after.find(line); it != insert_after.end()) out += it->second + "\n";
  }
  return out;
}

Result<project::Change> propose_change(const fs::path& root, std::string from, std::string reason,
                                        std::string_view diff_text_in, const ChangeExtras& with) {
  reason = std::string(base::trim(reason));
  if (reason.empty() || reason.find('\n') != std::string::npos) return kk::fail("change", "reason: one line saying why");
  const std::string named = name_new_block_files(root, diff_text_in);
  std::string_view diff_text = named;
  if (auto ok = check_proposal(root, diff_text); !ok) return std::unexpected(ok.error());
  auto lines = parse_diff(diff_text);
  if (!lines) return std::unexpected(lines.error());
  const ChangeStore store(root);
  if (const auto all = store.list()) {
    const auto same = [&](const project::DiffLine& a, const project::DiffLine& b) { return a.op == b.op && base::split_ws(a.text) == base::split_ws(b.text); };
    const auto it = std::ranges::find_if(*all, [&](const project::Change& c) { return c.status.value == "pending" && std::ranges::equal(c.diff, *lines, same); });
    if (it != all->end()) return kk::fail("change", fmt::format("{0} proposes this already, it waits for its approval: karkas approve {0}", it->id));
  }
  return store.create(std::move(from), std::move(reason), std::move(*lines), with);
}

Result<std::map<std::string, std::string>> cards_after(const fs::path& root, const std::vector<project::DiffLine>& diff) {
  auto schema = project::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  return compute(root, diff, *schema);
}

std::string preview_diff(const fs::path& root, const std::vector<project::DiffLine>& diff) {
  auto schema = project::load_schema(root);
  if (!schema) return schema.error().str() + "\n";
  auto cards = compute(root, diff, *schema);
  if (!cards) return cards.error().message + "\n";
  std::string out;
  for (const auto& [id, text] : *cards) {
    std::vector<std::string> before;
    if (const auto* b = schema->find(id)) before = card_lines(*b);
    auto after = base::split(text, '\n', false);
    if (!after.empty() && after.back().empty()) after.pop_back();
    auto rel = base::rel_str(root, schema->block_dir(id) / "block.ksl");
    out += fmt::format("--- {}\n+++ {}\n", before.empty() ? "/dev/null" : "a/" + rel, text.empty() ? "/dev/null" : "b/" + rel);
    // LCS line diff (cards are small).
    std::size_t n = before.size();
    std::size_t m = after.size();
    std::vector<std::vector<int>> lcs(n + 1, std::vector<int>(m + 1, 0));
    for (std::size_t i = n; i-- > 0;) {
      for (std::size_t j = m; j-- > 0;) {
        lcs[i][j] = before[i] == after[j] ? lcs[i + 1][j + 1] + 1 : std::max(lcs[i + 1][j], lcs[i][j + 1]);
      }
    }
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < n || j < m) {
      if (i < n && j < m && before[i] == after[j]) {
        out += " " + before[i] + "\n";
        ++i;
        ++j;
      } else if (i < n && (j == m || lcs[i + 1][j] >= lcs[i][j + 1])) {
        out += "-" + before[i++] + "\n";
      } else {
        out += "+" + after[j++] + "\n";
      }
    }
  }
  return out;
}

std::string breaks_callers(const project::Schema& schema, const std::vector<project::DiffLine>& diff) {
  auto changing = schema;
  const auto cards = compute(schema.root, diff, changing);
  if (!cards) return {};
  // The functions of a card as they are written, by name.
  const auto functions = [](const std::vector<std::string>& lines) {
    std::map<std::string, std::string> out;
    for (const auto& l : lines) {
      const auto words = base::split_ws(l);
      if (words.size() > 1 && words[0] == "fn") out[words[1].substr(0, words[1].find('('))] = l;
    }
    return out;
  };
  const auto links = schema.links();
  std::vector<std::string> broken;
  for (const auto& [id, text] : *cards) {
    const auto* b = schema.find(id);
    if (b == nullptr) continue;
    const auto after = functions(base::split(text, '\n'));
    for (const auto& [name, line] : functions(card_lines(*b))) {
      if (const auto it = after.find(name); it != after.end() && it->second == line) continue;
      std::set<std::string> callers;
      for (const auto& l : links) {
        if (l.kind != project::LinkKind::Call || l.dst_block != id || l.dst_port != name) continue;
        const auto card = cards->find(l.declared_in);
        const bool goes_along = card != cards->end() && std::ranges::none_of(base::split(card->second, '\n'), [&](const std::string& c) {
          const auto words = base::split_ws(c);
          return words.size() > 1 && words[0] == "call" && words[1] == id + ":" + name;
        });
        if (!goes_along) callers.insert(l.src_block);
      }
      if (!callers.empty()) broken.push_back(fmt::format("{}:{} is called by {}", id, name, base::join({callers.begin(), callers.end()}, ", ")));
    }
  }
  return base::join(broken, "; ");
}

}  // namespace kk::edit
