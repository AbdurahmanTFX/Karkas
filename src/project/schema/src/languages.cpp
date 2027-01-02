#include "languages.hpp"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/page.hpp"
#include "kk/project/schema.hpp"

namespace kk::project {

namespace fs = std::filesystem;

namespace {

// The files of its code, its tests left out.
std::vector<fs::path> code_of(const Schema& s, const Block& b) {
  if (!b.external()) return flat_block_files(s, b);
  if (b.box != Box::None) return {};  // code of several languages, and nobody writes a starter file for it
  std::vector<fs::path> out;
  for (const auto& f : b.file_list()) out.push_back(s.root / f);
  return out;
}

// What the card says, or that of the nearest group around it.
std::string written(const Schema& s, const Block& b) {
  for (const auto* x = &b; x != nullptr; x = x->parent.empty() ? nullptr : s.find(x->parent)) {
    if (x->lang.set) return x->lang.value;
  }
  const auto from = b.from_shop();
  return from ? from->lang : std::string();
}

bool is_module(const std::string& text) {
  return std::ranges::any_of(base::split(text, '\n'), [](const std::string& raw) {
    const auto l = base::trim(raw);
    return std::ranges::any_of(std::vector<std::string_view>{"import ", "import{", "import\"", "import'", "export ", "export{"}, [&](auto w) { return l.starts_with(w); });
  });
}

}  // namespace

std::map<std::string, std::string> languages_of(const Schema& s) {
  std::map<std::string, std::string> out;
  if (!flat_blocks(s.project)) {  // beside C and C++ another language is what a card says
    for (const auto& b : s.blocks) {
      const auto* lang = project_has_cpp(s.project) && b.has_code() ? language_by_id(written(s, b)) : nullptr;
      if (lang != nullptr && lang->id != "cpp") out.emplace(b.id, lang->id);
    }
    return out;
  }
  const auto langs = project_languages(s.project);
  const std::string first = langs.empty() ? "javascript" : langs.front()->id;
  std::deque<const Block*> known;
  const auto is = [&](const Block& b, const std::string& lang) {
    if (!lang.empty() && out.emplace(b.id, lang).second) known.push_back(&b);
  };
  for (const auto& b : s.blocks) {
    if (b.has_code()) is(b, written(s, b));
  }
  if (langs.size() < 2) {
    for (const auto& b : s.blocks) {
      if (b.has_code()) is(b, first);
    }
    return out;
  }
  for (const auto& b : s.blocks) {
    if (!b.has_code() || out.contains(b.id) || s.root.empty()) continue;
    for (const auto& f : code_of(s, b)) {
      const auto* l = language_of(f);
      if (l == nullptr || std::ranges::find(langs, l) == langs.end()) continue;
      is(b, l->id);
      break;
    }
  }
  for (const auto& b : s.blocks) {
    if (b.kind == BlockKind::Entry) is(b, first);
  }
  const auto links = s.links();
  while (!known.empty()) {
    const auto* b = known.front();
    known.pop_front();
    if (is_style_block(s.project, *b, s.root)) continue;  // CSS, whoever uses it
    for (const auto& l : links) {
      if (l.kind != LinkKind::Call && l.kind != LinkKind::Use) continue;
      const auto* other = l.src_block == b->id ? s.find(l.dst_block) : l.dst_block == b->id ? s.find(l.src_block) : nullptr;
      if (other != nullptr && other->has_code()) is(*other, out.at(b->id));
    }
  }
  // JavaScript and TypeScript are written side by side: either will do.
  if (std::ranges::all_of(langs, [](const Language* l) { return l->id == "javascript" || l->id == "typescript"; })) {
    for (const auto& b : s.blocks) {
      if (b.has_code()) out.emplace(b.id, first);
    }
  }
  return out;
}

bool is_mixed_page(const Schema& s) {
  const auto words = base::split_ws(base::to_lower(s.project.lang.value));
  const auto langs = project_languages(s.project);
  if (std::ranges::find(words, "html") == words.end() || langs.size() < 2 || langs.front()->id != "javascript") return false;
  if (std::ranges::any_of(langs, [](const Language* l) { return l->id == "typescript" || l->id == "cpp"; })) return false;  // something builds it
  const auto scripts = [&](const Block& b, bool* html) {
    std::vector<fs::path> found;
    for (auto& f : code_of(s, b)) {
      if (is_html_file(f) && html != nullptr) *html = true;
      if (const auto* l = language_of(f); l != nullptr && l->id == "javascript") found.push_back(std::move(f));
    }
    return found;
  };
  const auto modules = [](const std::vector<fs::path>& files) {
    return std::ranges::any_of(files, [](const fs::path& f) { return is_module(base::read_file(f).value_or("")); });
  };
  bool started = false;
  for (const auto& b : s.blocks) {
    if (b.kind != BlockKind::Entry) continue;
    bool html = false;
    const auto own = scripts(b, &html);
    if (!own.empty() && (!html || modules(own))) return false;
    started = started || !own.empty();
  }
  return started || std::ranges::none_of(s.blocks, [&](const Block& b) { return b.has_code() && modules(scripts(b, nullptr)); });
}

}  // namespace kk::project
