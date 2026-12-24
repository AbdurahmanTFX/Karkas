#include "kk/edit/notes.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <set>

#include "kk/base/error.hpp"
#include "kk/base/markdown.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

namespace {

// Text notes: .txt, and Markdown (.md, .markdown; docs/adr/0040).
bool is_note_file(const fs::path& p) {
  auto ext = base::to_lower(p.extension().string());
  return ext == ".txt" || ext == ".md" || ext == ".markdown";
}

// The files every repository has (README.md, LICENSE.txt ...): they alone do not make a folder notes.
bool repo_file(const fs::path& p) {
  auto stem = base::to_lower(p.stem().string());
  for (const char* n : {"readme", "license", "licence", "changelog", "changes", "contributing", "code_of_conduct", "security", "authors",
                        "notice", "copying", "todo"}) {
    if (stem == n) return true;
  }
  return false;
}

// Folders that hold no notes of the user: hidden ones (.git, .karkas), build trees, Karkas's cards.
bool skipped_dir(const std::string& name, const std::string& blocks) {
  return name.starts_with(".") || project::is_build_dir_name(name) || name == blocks || name == "third_party" || name == "_deps" ||
         name == "node_modules";
}

template <typename F>
void each_note_file(const fs::path& root, const std::string& blocks, F f) {
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
       !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    std::error_code fec;
    if (it->is_directory(fec)) {
      if (skipped_dir(it->path().filename().string(), blocks)) it.disable_recursion_pending();
      continue;
    }
    if (it->is_regular_file(fec) && is_note_file(it->path()) && !f(it->path())) return;
  }
}

}  // namespace

bool has_notes(const fs::path& dir) {
  bool found = false;
  each_note_file(dir, "blocks", [&](const fs::path& p) {
    found = !repo_file(p);
    return !found;
  });
  return found;
}

Result<NotesImport> import_notes(const fs::path& root_in) {
  const auto root = base::normalize(root_in);
  auto schema = project::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  std::set<std::string> claimed;
  std::map<std::string, const project::Block*> blocks;
  for (const auto& b : schema->blocks) {
    blocks[b.id] = &b;
    for (const auto& f : b.file_list()) claimed.insert(f);
  }
  std::vector<std::string> files;
  each_note_file(root, schema->project.dirs.blocks, [&](const fs::path& p) {
    auto rel = base::rel_str(root, p);
    if (!claimed.contains(rel)) files.push_back(rel);
    return true;
  });
  std::sort(files.begin(), files.end());
  NotesImport out;
  std::set<std::string> taken;
  for (const auto& [id, b] : blocks) taken.insert(id);
  auto unique_child = [&](const std::string& parent, const std::string& seg) {
    auto id = parent.empty() ? seg : parent + "." + seg;
    for (int n = 2; taken.contains(id); ++n) id = (parent.empty() ? seg : parent + "." + seg) + "_" + std::to_string(n);
    taken.insert(id);
    return id;
  };
  auto write_card = [&](const std::string& id, const std::string& title, bool group, const std::string& file) -> VoidResult {
    project::Block b;
    b.id = id;
    b.purpose.value = title;
    b.purpose.set = true;
    b.kind_text.value = group ? "group" : "leaf";
    b.kind_text.set = true;
    b.kind = group ? project::BlockKind::Group : project::BlockKind::Leaf;
    if (!file.empty()) b.files.push_back(project::FilesDecl{{file}, {}, 0, 0});
    return base::write_file(schema->blocks_root() / project::id_to_rel_path(id) / "block.ksl", project::write_block(b));
  };
  std::map<std::string, std::string> topic_of;  // folder (relative) → its topic
  std::function<Result<std::string>(const fs::path&)> topic = [&](const fs::path& dir) -> Result<std::string> {
    auto key = dir.generic_string();
    if (key.empty() || key == ".") return std::string();
    if (auto it = topic_of.find(key); it != topic_of.end()) return it->second;
    auto parent = topic(dir.parent_path());
    if (!parent) return parent;
    auto name = dir.filename().string();
    auto seg = project::ident_from_title(name);
    auto same = parent->empty() ? seg : *parent + "." + seg;
    std::string id;
    if (auto b = blocks.find(same); b != blocks.end() && b->second->kind == project::BlockKind::Group) {
      id = same;  // the topic is there already (an import run before)
    } else {
      id = unique_child(*parent, seg);
      if (auto r = write_card(id, name, true, ""); !r) return std::unexpected(r.error());
      out.topics.push_back(id);
    }
    topic_of[key] = id;
    return id;
  };
  for (const auto& rel : files) {
    fs::path p(rel);
    auto parent = topic(p.parent_path());
    if (!parent) return std::unexpected(parent.error());
    auto title = p.stem().string();
    auto id = unique_child(*parent, project::ident_from_title(title));
    if (auto r = write_card(id, title, false, rel); !r) return std::unexpected(r.error());
    out.notes.push_back(id);
  }
  return out;
}

VoidResult add_note_link(const project::Schema& s, const std::string& src, const std::string& dst) {
  const auto* a = s.find(src);
  if (a == nullptr || s.find(dst) == nullptr) return kk::fail("notes", "no note " + (a == nullptr ? src : dst));
  auto file = project::note_file(*a);
  if (file.empty()) return kk::fail("notes", src + " is a topic: a link starts in a note");
  auto text = base::read_file(s.root / file).value_or("");
  if (!text.empty() && !text.ends_with('\n')) text += '\n';
  text += "[[" + project::note_link_name(s, dst) + "]]\n";
  return base::write_file(s.root / file, text);
}

Result<int> remove_note_link(const project::Schema& s, const std::string& src, const std::string& dst) {
  const auto* a = s.find(src);
  if (a == nullptr) return kk::fail("notes", "no note " + src);
  auto file = project::note_file(*a);
  if (file.empty()) return 0;
  auto text = base::read_file(s.root / file);
  if (!text) return 0;
  int n = 0;
  auto out = project::rewrite_note_refs(*text, [&](const std::string& name, const std::string& inner) -> std::optional<std::string> {
    auto fits = project::resolve_note(s, name);
    if (fits.size() != 1 || fits.front() != dst) return std::nullopt;
    ++n;
    auto bar = inner.find('|');
    return std::string(base::trim(bar == std::string::npos ? std::string_view(inner) : std::string_view(inner).substr(bar + 1)));
  });
  // A Markdown note's [text](file.md) links to it become their text (docs/adr/0040).
  if (const auto* d = s.find(dst); d != nullptr && base::md::is_markdown_file(file)) {
    auto target = project::note_file(*d);
    auto ls = base::md::links(out);
    for (auto it = ls.rbegin(); it != ls.rend(); ++it) {
      if (target.empty() || project::note_link_file(file, it->href) != target) continue;
      out = out.substr(0, it->begin) + it->label + out.substr(it->end);
      ++n;
    }
  }
  if (n > 0) {
    if (auto r = base::write_file(s.root / file, out); !r) return std::unexpected(r.error());
  }
  return n;
}

Result<std::vector<std::string>> retitle_note(const project::Schema& s, const std::string& id, const std::string& title) {
  const auto* b = s.find(id);
  if (b == nullptr) return kk::fail("notes", "no note " + id);
  auto t = std::string(base::trim(title));
  if (t.empty()) return kk::fail("notes", "a title cannot be empty");
  auto card_path = s.root / b->dir / "block.ksl";
  auto card_text = base::read_file(card_path);
  if (!card_text) return std::unexpected(card_text.error());
  auto card = project::parse_block_text(*card_text, b->dir + "/block.ksl");
  if (!card) return std::unexpected(card.error());
  const auto old_title = project::fold_title(b->purpose.value);
  card->purpose.value = t;
  card->purpose.set = true;
  if (auto r = base::write_file(card_path, project::write_block(*card)); !r) return std::unexpected(r.error());
  // Links that named it by its old title follow; links by id stay as they are.
  std::vector<std::string> changed;
  for (const auto& x : s.blocks) {
    auto file = project::note_file(x);
    if (file.empty()) continue;
    bool names_it = false;
    for (const auto& r : x.refs) names_it = names_it || (r.target == id && project::fold_title(r.name) == old_title);
    if (!names_it) continue;
    auto text = base::read_file(s.root / file);
    if (!text) continue;
    auto out = project::rewrite_note_refs(*text, [&](const std::string& name, const std::string& inner) -> std::optional<std::string> {
      if (project::fold_title(name) != old_title) return std::nullopt;
      auto fits = project::resolve_note(s, name);
      if (fits.size() != 1 || fits.front() != id) return std::nullopt;
      auto bar = inner.find('|');
      return "[[" + t + (bar == std::string::npos ? std::string() : inner.substr(bar)) + "]]";
    });
    if (out == *text) continue;
    if (auto r = base::write_file(s.root / file, out); !r) return std::unexpected(r.error());
    changed.push_back(x.id);
  }
  return changed;
}

namespace {

// The line (1-based) at byte `at` of a text, and that line trimmed.
std::pair<int, std::string> line_at(std::string_view text, std::size_t at) {
  int line = 1 + static_cast<int>(std::count(text.begin(), text.begin() + static_cast<long>(at), '\n'));
  auto b = text.rfind('\n', at == 0 ? 0 : at - 1);
  b = (b == std::string_view::npos || at == 0) ? 0 : b + 1;
  auto e = text.find('\n', at);
  return {line, std::string(base::trim(text.substr(b, e == std::string_view::npos ? std::string_view::npos : e - b)))};
}

bool links_to(const project::Block& b, const std::string& id) {
  return std::any_of(b.refs.begin(), b.refs.end(), [&](const project::NoteRef& r) { return r.target == id; });
}

}  // namespace

std::vector<Mention> unlinked_mentions(const project::Schema& s, const std::string& src) {
  std::vector<Mention> out;
  const auto* a = s.find(src);
  if (a == nullptr) return out;
  auto file = project::note_file(*a);
  if (file.empty()) return out;
  auto text = base::read_file(s.root / file);
  if (!text) return out;
  for (const auto& b : s.blocks) {
    if (b.id == src || links_to(*a, b.id) || project::Schema::is_under(b.id, src)) continue;
    auto at = project::find_mentions(*text, b.purpose.value);
    if (at.empty()) continue;
    auto [line, words] = line_at(*text, at.front());
    out.push_back({src, b.id, line, words});
  }
  return out;
}

std::vector<Mention> mentions_of(const project::Schema& s, const std::string& id) {
  std::vector<Mention> out;
  const auto* d = s.find(id);
  if (d == nullptr) return out;
  for (const auto& a : s.blocks) {
    if (a.id == id || links_to(a, id)) continue;
    auto file = project::note_file(a);
    if (file.empty()) continue;
    auto text = base::read_file(s.root / file);
    if (!text) continue;
    auto at = project::find_mentions(*text, d->purpose.value);
    if (at.empty()) continue;
    auto [line, words] = line_at(*text, at.front());
    out.push_back({a.id, id, line, words});
  }
  return out;
}

Result<bool> link_mention(const project::Schema& s, const std::string& src, const std::string& dst) {
  const auto* a = s.find(src);
  const auto* d = s.find(dst);
  if (a == nullptr || d == nullptr) return kk::fail("notes", "no note " + (a == nullptr ? src : dst));
  auto file = project::note_file(*a);
  if (file.empty()) return false;
  auto text = base::read_file(s.root / file);
  if (!text) return false;
  auto at = project::find_mentions(*text, d->purpose.value);
  if (at.empty()) return false;
  auto len = project::lower_text(base::trim(d->purpose.value)).size();
  auto words = text->substr(at.front(), len);
  // The words keep their case; when they would not name it alone (a second note of that title), the id
  // goes before them.
  auto fits = project::resolve_note(s, words);
  std::string link = fits.size() == 1 && fits.front() == dst ? "[[" + words + "]]" : "[[" + dst + "|" + words + "]]";
  auto out = text->substr(0, at.front()) + link + text->substr(at.front() + len);
  if (auto r = base::write_file(s.root / file, out); !r) return std::unexpected(r.error());
  return true;
}

}  // namespace kk::edit
