// What is in a box of uncut code (docs/adr/0124): its folders, for the text views and the map in the window.
#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/folders.hpp"
#include "kk/analysis/index.hpp"

namespace kk::analysis {

namespace {

struct Node {
  std::map<std::string, Node> inside;
  std::size_t files = 0, own_files = 0;  // with everything inside; right in it
  int lines = 0, own_lines = 0;
};

struct Row {
  const Node* node = nullptr;
  FolderRow shown;
  bool closed = false;  // cannot be opened further
};

}  // namespace

std::vector<FolderRow> folders_of(Index& idx, std::string_view block, std::size_t most) {
  Node root;
  auto q = idx.db().q("SELECT path, lines FROM files WHERE block=?");
  q.bind(1, std::string(block));
  while (q.step()) {
    const std::string path = q.text(0);
    const auto lines = static_cast<int>(q.i64(1));
    auto* at = &root;
    std::size_t from = 0;
    while (true) {
      ++at->files;
      at->lines += lines;
      const auto cut = path.find('/', from);
      if (cut == std::string::npos) break;
      at = &at->inside[path.substr(from, cut - from)];
      from = cut + 1;
    }
    ++at->own_files;
    at->own_lines += lines;
  }
  if (root.files == 0) return {};
  // The folder with the most lines is opened first, as long as there is room for what is in it.
  std::vector<Row> rows{{&root, {"", root.files, root.lines, false}, root.inside.empty()}};
  while (true) {
    auto biggest = rows.end();
    for (auto it = rows.begin(); it != rows.end(); ++it) {
      if (!it->closed && (biggest == rows.end() || it->shown.lines > biggest->shown.lines)) biggest = it;
    }
    if (biggest == rows.end()) break;
    const auto open = *biggest;
    const auto count = open.node->inside.size() + (open.node->own_files > 0 ? 1 : 0);
    if (rows.size() - 1 + count > most) {
      biggest->closed = true;
      continue;
    }
    rows.erase(biggest);
    for (const auto& [name, n] : open.node->inside) rows.push_back({&n, {open.shown.path + name + "/", n.files, n.lines, false}, n.inside.empty()});
    if (open.node->own_files > 0) rows.push_back({nullptr, {open.shown.path, open.node->own_files, open.node->own_lines, true}, true});
  }
  std::vector<FolderRow> out;
  out.reserve(rows.size());
  for (auto& r : rows) out.push_back(std::move(r.shown));
  std::ranges::sort(out, {}, &FolderRow::path);
  return out;
}

std::string folders_text(const std::vector<FolderRow>& rows) {
  std::size_t wide = 0;
  const auto name = [](const FolderRow& r) { return (r.path.empty() ? "./" : r.path) + (r.itself ? " itself" : ""); };
  for (const auto& r : rows) wide = std::max(wide, name(r).size());
  std::string out;
  const bool counted = std::ranges::any_of(rows, [](const FolderRow& r) { return r.lines > 0; });  // nobody reads the code of others
  for (const auto& r : rows) {
    out += fmt::format("{:<{}}  {:>4} file{}", name(r), wide, r.files, r.files == 1 ? "" : "s");
    out += counted ? fmt::format("{}  {:>6} line{}\n", r.files == 1 ? " " : "", r.lines, r.lines == 1 ? "" : "s") : "\n";
  }
  return out;
}

}  // namespace kk::analysis
