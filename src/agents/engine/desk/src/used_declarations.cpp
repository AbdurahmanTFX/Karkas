#include "kk/agents/used_declarations.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <fmt/format.h>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

namespace {

// Lines [from, to) of a header: the declarations whose names the block uses, each with the comment
// lines before it. A used type whose body is big shows its head, its access labels and the members
// the block uses, without its private part (the classes of imported code, ADR 0027).
void pick_used(const std::vector<std::string>& lines, std::size_t from, std::size_t to, const std::set<std::string>& used,
               std::string& kept, std::vector<std::string>& names, bool in_class, bool private_default) {
  static const std::regex type_start(R"(^\s*(?:template\s*<[^>]*>\s*)?(?:struct|class|enum(?:\s+class)?|union)\s+([A-Za-z_]\w*))");
  static const std::regex class_start(R"(^\s*(?:template\s*<[^>]*>\s*)?(struct|class|union)\s+[A-Za-z_]\w*[^;]*$)");
  static const std::regex label(R"(^\s*(public|protected|private)\s*:(?!:))");
  static const std::regex constant(R"(([A-Za-z_]\w*)\s*(?:=|\{))");
  static const std::regex function(R"(([A-Za-z_]\w*)\s*\()");
  static const std::regex alias(R"(^\s*using\s+([A-Za-z_]\w*)\s*=)");
  constexpr std::size_t kWholeType = 1500;
  auto depth_of = [](const std::string& l) {
    int d = 0;
    for (char c : l) d += c == '{' ? 1 : c == '}' ? -1 : 0;
    return d;
  };
  bool hidden = in_class && private_default;
  bool block_comment = false;  // inside /* ... */ (license headers of imported code)
  std::string comment;
  for (std::size_t i = from; i < to; ++i) {
    const auto& l = lines[i];
    auto t = std::string(base::trim(l));
    if (block_comment) {
      block_comment = !base::contains(t, "*/");
      continue;
    }
    if (t.starts_with("/*")) {
      auto close = t.find("*/", 2);
      block_comment = close == std::string::npos;
      if (block_comment || base::trim(std::string_view(t).substr(close + 2)).empty()) {
        comment.clear();
        continue;
      }
    }
    std::smatch m;
    if (in_class && std::regex_search(l, m, label)) {
      hidden = m[1] == "private";
      if (!hidden) kept += l + "\n";
      comment.clear();
      continue;
    }
    if (t.empty() || t.starts_with("#")) {
      comment.clear();
      continue;
    }
    if (t.starts_with("//")) {
      comment += l + "\n";
      continue;
    }
    if (!in_class && (t.starts_with("namespace ") || t.starts_with("}  // namespace") || t == "}")) {
      kept += l + "\n";
      comment.clear();
      continue;
    }
    std::size_t end = i;
    std::string decl;
    bool type = std::regex_search(l, m, type_start);
    if (type) {
      decl = m[1];
      int depth = 0;
      bool opened = false;
      for (end = i; end < to; ++end) {
        for (char c : lines[end]) {
          if (c == '{') {
            ++depth;
            opened = true;
          } else if (c == '}') {
            --depth;
          }
        }
        if ((opened && depth <= 0) || (!opened && lines[end].find(';') != std::string::npos)) break;
      }
    } else {
      while (end < to && lines[end].find(';') == std::string::npos && lines[end].find('{') == std::string::npos) ++end;
      // An inline body (or a braced initializer) over several lines belongs to its declaration;
      // an extern "C" block does not (its declarations are read one by one).
      if (end < to && lines[end].find('{') != std::string::npos && !base::contains(lines[end], "extern \"C\"")) {
        const std::size_t open_line = end;
        int depth = 0;
        for (std::size_t k = i; k < to; ++k) {
          depth += depth_of(lines[k]);
          end = k;
          if (k >= open_line && depth <= 0) break;
        }
      }
      std::string joined;
      for (std::size_t k = i; k <= end && k < to; ++k) joined += lines[k] + " ";
      if (std::regex_search(joined, m, alias)) decl = m[1];
      else if (joined.find('(') != std::string::npos && std::regex_search(joined, m, function)) decl = m[1];
      else if (std::regex_search(joined, m, constant)) decl = m[1];
    }
    end = std::min(end, to - 1);
    if (hidden) {
      comment.clear();
      i = end;
      continue;
    }
    if (!decl.empty()) names.push_back(decl);
    if (!decl.empty() && used.contains(decl)) {
      std::size_t bytes = 0;
      for (std::size_t k = i; k <= end; ++k) bytes += lines[k].size() + 1;
      std::smatch cm;
      if (type && bytes > kWholeType && !in_class && end > i && std::regex_search(l, cm, class_start)) {
        // Head (up to its '{'), the used public members, the closing line.
        std::size_t body = i;
        while (body < end && lines[body].find('{') == std::string::npos) ++body;
        kept += comment;
        for (std::size_t k = i; k <= body; ++k) kept += lines[k] + "\n";
        std::vector<std::string> members;
        pick_used(lines, body + 1, end, used, kept, members, true, cm[1] == "class");
        kept += lines[end] + "\n";
      } else {
        kept += comment;
        for (std::size_t k = i; k <= end; ++k) kept += lines[k] + "\n";
      }
    }
    comment.clear();
    i = end;
  }
}

// One header of a neighbor: whole when small, else the declarations the block uses.
void add_neighbor_file(std::string& out, const fs::path& f, const std::string& name, const std::set<std::string>& used,
                       std::size_t& budget) {
  constexpr std::size_t kWhole = 2000;
  auto text = base::read_file(f).value_or("");
  if (text.size() <= kWhole && text.size() <= budget) {
    budget -= text.size();
    out += fmt::format("=== {}\n{}{}", name, text, text.ends_with("\n") ? "" : "\n");
    return;
  }
  // Chunks: a type with its body, or one declaration, each with the comment lines before it.
  std::vector<std::string> lines;  // raw: base::split trims, and a struct body keeps its indentation
  for (std::size_t start = 0; start < text.size();) {
    auto end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    lines.push_back(text.substr(start, end - start));
    start = end + 1;
  }
  if (lines.empty()) return;
  std::string kept;
  std::vector<std::string> names;
  pick_used(lines, 0, lines.size(), used, kept, names, false, false);
  bool any = std::any_of(names.begin(), names.end(), [&](const std::string& n) { return used.contains(n); });
  if (any && kept.size() <= budget) {
    budget -= kept.size();
    out += fmt::format("=== {} ({} bytes; the declarations this block uses, read_file for the rest)\n{}", name, text.size(), kept);
  } else {
    if (names.size() > 40) names.resize(40);
    out += fmt::format("=== {} ({} bytes, use read_file; declares {})\n", name, text.size(), base::join(names, ", "));
  }
}

}  // namespace

std::set<std::string> used_identifiers(const project::Schema& s, const std::string& block, Role role, const std::string& card) {
  static const std::set<std::string> skip = {
      "const", "constexpr", "inline", "static", "struct", "class", "enum", "namespace", "using", "return", "void", "bool",
      "char", "int", "unsigned", "long", "short", "float", "double", "auto", "true", "false", "nullptr", "include", "pragma",
      "once", "std", "virtual", "override", "public", "private", "protected", "template", "typename", "default", "this",
      "for", "while", "if", "else", "switch", "case", "break", "continue", "new", "delete", "size_t", "the", "and", "of"};
  static const std::regex ident(R"([A-Za-z_][A-Za-z0-9_]{2,})");
  std::set<std::string> out;
  auto take = [&](const std::string& text) {
    for (auto it = std::sregex_iterator(text.begin(), text.end(), ident); it != std::sregex_iterator(); ++it) {
      if (!skip.contains(it->str())) out.insert(it->str());
    }
  };
  take(card);
  // An imported block: the code of its card (headers only for the tester).
  if (const auto* b = s.find(block); b != nullptr && b->external()) {
    for (const auto& f : b->file_list()) {
      fs::path p = s.root / f;
      if (!project::is_code_file(p)) continue;
      if (role != Role::Worker && p.extension().string().starts_with(".c")) continue;  // a source
      take(base::read_file(p).value_or(""));
    }
    return out;
  }
  const auto& dirs = s.project.dirs;
  std::vector<fs::path> dirs_to_read = {s.block_dir(block) / dirs.api, s.block_dir(block) / dirs.tests, s.block_dir(block) / dirs.mocks};
  if (role == Role::Worker) dirs_to_read.push_back(s.block_dir(block) / dirs.impl);
  std::error_code ec;
  for (const auto& d : dirs_to_read) {
    if (!fs::is_directory(d, ec)) continue;
    for (fs::recursive_directory_iterator it(d, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
      const auto& e = *it;
      if (e.is_regular_file(ec) && project::is_code_file(e.path())) take(base::read_file(e.path()).value_or(""));
    }
  }
  return out;
}

std::set<std::string> focus_identifiers(const project::Schema& s, const std::string& block, const std::string& task,
                                        std::vector<std::string>* names) {
  const auto* b = s.find(block);
  if (b == nullptr || !b->external() || task.empty()) return {};
  auto norm = [](std::string_view w) {
    std::string o;
    for (char c : w) {
      if (c != '_') o += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return o;
  };
  auto camel = [](const std::string& snake) {
    std::string o;
    bool up = true;
    for (char c : snake) {
      if (c == '_') {
        up = true;
        continue;
      }
      o += up ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
      up = false;
    }
    return o;
  };
  static const std::regex word(R"([A-Za-z_][A-Za-z0-9_]{2,})");
  std::set<std::string> words;
  for (auto it = std::sregex_iterator(task.begin(), task.end(), word); it != std::sregex_iterator(); ++it) words.insert(norm(it->str()));
  std::vector<std::string> wanted;  // C++ names of the named functions, card order
  for (const auto& p : b->ports) {
    if (p.dir != project::PortDir::Fn || !words.contains(norm(p.name))) continue;
    auto cpp = camel(p.name);
    if (std::find(wanted.begin(), wanted.end(), cpp) == wanted.end()) wanted.push_back(cpp);
    if (wanted.size() >= 8) break;
  }
  if (wanted.empty()) return {};
  static const std::regex ident(R"([A-Za-z_][A-Za-z0-9_]{2,})");
  std::set<std::string> out;
  for (const auto& f : b->file_list()) {
    fs::path p = s.root / f;
    if (project::language_of(p) == nullptr || project::is_contract_file(p)) continue;  // the sources: C/C++ files that are no header
    auto text = base::read_file(p);
    if (!text) continue;
    for (const auto& fn : wanted) {
      // A definition: "::Name(" with its body, the braces counted from the first "{" after it.
      for (std::size_t at = text->find("::" + fn + "("); at != std::string::npos; at = text->find("::" + fn + "(", at + 1)) {
        auto open = text->find_first_of("{;", at);
        if (open == std::string::npos || (*text)[open] == ';') continue;
        int depth = 0;
        std::size_t end = open;
        for (; end < text->size(); ++end) {
          if ((*text)[end] == '{') ++depth;
          if ((*text)[end] == '}' && --depth == 0) break;
        }
        std::string body = text->substr(at, std::min<std::size_t>(end - at + 1, 24 * 1024));
        for (auto it = std::sregex_iterator(body.begin(), body.end(), ident); it != std::sregex_iterator(); ++it) out.insert(it->str());
        if (names != nullptr && std::find(names->begin(), names->end(), fn) == names->end()) names->push_back(fn);
        break;
      }
    }
  }
  if (out.empty()) return {};
  for (auto it = std::sregex_iterator(task.begin(), task.end(), ident); it != std::sregex_iterator(); ++it) out.insert(it->str());
  return out;
}

void add_neighbor_api(std::string& out, const fs::path& dir, const std::string& label, const std::set<std::string>& used,
                      std::size_t& budget) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return;
  std::vector<fs::path> files;
  for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    const auto& e = *it;
    if (e.is_regular_file(ec) && project::is_code_file(e.path())) files.push_back(e.path());
  }
  std::sort(files.begin(), files.end());
  for (const auto& f : files) add_neighbor_file(out, f, label + base::rel_str(dir, f), used, budget);
}

bool add_used_declarations(std::string& out, const fs::path& f, const std::string& name, const std::set<std::string>& used,
                           std::size_t& budget) {
  auto text = base::read_file(f).value_or("");
  std::vector<std::string> lines;
  for (std::size_t start = 0; start < text.size();) {
    auto end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    lines.push_back(text.substr(start, end - start));
    start = end + 1;
  }
  if (lines.empty()) return false;
  std::string kept;
  std::vector<std::string> names;
  pick_used(lines, 0, lines.size(), used, kept, names, false, false);
  bool any = std::any_of(names.begin(), names.end(), [&](const std::string& n) { return used.contains(n); });
  if (!any || kept.size() > budget) return false;
  budget -= kept.size();
  out += fmt::format("=== {} ({} bytes; the declarations this block uses)\n{}", name, text.size(), kept);
  return true;
}

}  // namespace kk::agents
