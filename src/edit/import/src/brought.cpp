#include "brought.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/lexical.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"

namespace kk::edit {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr std::size_t kMostLines = 200;  // of one import

bool of_word(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$'; }

std::string first_word(std::string_view s) {
  s = base::trim(s);
  std::size_t end = 0;
  while (end < s.size() && of_word(s[end])) ++end;
  return std::string(s.substr(0, end));
}

// "a as b", "a: b", "a" -> (a, b), (a, b), (a, a)
std::pair<std::string, std::string> renamed(std::string_view item, std::string_view by) {
  item = base::trim(item);
  if (item.starts_with("type ")) item = base::trim(item.substr(5));
  const auto at = item.find(by);
  const auto name = std::string(base::trim(item.substr(0, at)));
  const auto as = at == std::string_view::npos ? name : first_word(item.substr(at + by.size()));
  return {name, as};
}

std::vector<std::string> items(std::string_view list) { return base::split(list, ','); }

// What stands in the first pair of quotes.
std::string quoted(std::string_view s) {
  const auto from = s.find_first_of("'\"`");
  if (from == std::string_view::npos) return {};
  const auto to = s.find(s[from], from + 1);
  return to == std::string_view::npos ? std::string() : std::string(s.substr(from + 1, to - from - 1));
}

struct Reader {
  const std::map<std::string, std::string>& text;
  analysis::PathIndex files;
  std::map<std::string, std::string> packages = {};  // "@acme/core" -> its first file

  explicit Reader(const std::map<std::string, std::string>& t) : text(t), files(paths(t)) {
    for (const auto& [path, content] : t) {
      if (fs::path(path).filename() != "package.json") continue;
      const auto j = json::parse(content, nullptr, false);
      if (!j.is_object() || !j.contains("name") || !j["name"].is_string()) continue;
      std::vector<std::string> first;
      for (const char* key : {"module", "main"}) {
        if (j.contains(key) && j[key].is_string()) first.push_back(j[key].get<std::string>());
      }
      if (j.contains("exports")) said(j["exports"], first);
      first.insert(first.end(), {"index", "src/index"});
      for (const auto& f : first) {
        const auto at = resolved(path, f.starts_with(".") ? f : "./" + f);
        if (at.empty()) continue;
        packages.emplace(j["name"].get<std::string>(), at);
        break;
      }
    }
  }

  static std::vector<std::string> paths(const std::map<std::string, std::string>& t) {
    std::vector<std::string> out;
    for (const auto& [path, _] : t) out.push_back(path);
    return out;
  }

  // "exports": "./x.js", {".": "./x.js"}, {".": {"import": "./x.js"}}
  static void said(const json& j, std::vector<std::string>& out) {
    if (j.is_string()) out.push_back(j.get<std::string>());
    if (!j.is_object()) return;
    for (const char* key : {".", "import", "default", "require"}) {
      if (j.contains(key)) said(j[key], out);
    }
  }

  [[nodiscard]] std::string resolved(const std::string& from, const std::string& target) const {
    static const auto* js = project::language_by_id("javascript");
    const auto* lang = project::language_of(from);
    const auto hits = analysis::resolve_import(lang == nullptr || fs::path(from).extension() == ".json" ? *js : *lang, from, target, files);
    return hits.size() == 1 ? hits.front() : std::string();
  }

  [[nodiscard]] std::string module_js(const std::string& from, const std::string& target) const {
    if (target.starts_with(".")) return resolved(from, target);
    if (const auto it = packages.find(target); it != packages.end()) return it->second;
    if (!target.starts_with("@/") && !target.starts_with("~/")) return {};
    // The usual short word for the folder of the sources.
    for (const char* ext : {"", ".ts", ".tsx", ".js", ".jsx", "/index.ts", "/index.tsx", "/index.js"}) {
      const auto hits = files.with_suffix(target.substr(2) + ext);
      if (hits.size() == 1) return hits.front();
    }
    return {};
  }

  void python(const std::string& path, const std::vector<std::string>& lines, Brought& b) const {
    for (std::size_t i = 0; i < lines.size(); ++i) {
      const auto plain = [&](std::size_t n) { return std::string(base::trim(std::string_view(lines[n]).substr(0, lines[n].find('#')))); };
      auto l = plain(i);
      if (!l.starts_with("from ") && !l.starts_with("import ")) continue;
      for (std::size_t more = 0; more < kMostLines && i + 1 < lines.size() && (l.ends_with('\\') || (base::contains(l, "(") && !base::contains(l, ")"))); ++more) {
        if (l.ends_with('\\')) l.pop_back();
        l += " " + plain(++i);
      }
      for (const auto& part : base::split(l, ';')) {
        if (part.starts_with("import ")) {
          for (const auto& item : items(std::string_view(part).substr(7))) {
            const auto [module, as] = renamed(item, " as ");
            const auto file = resolved(path, module);
            if (!file.empty() && as != module) b.names[as] = {file, ""};
            else if (!file.empty() && !base::contains(module, ".")) b.names[module] = {file, ""};
          }
          continue;
        }
        const auto at = part.find(" import");
        if (!part.starts_with("from ") || at == std::string::npos) continue;
        const auto module = std::string(base::trim(std::string_view(part).substr(5, at - 5)));
        const auto file = resolved(path, module);
        auto list = part.substr(at + 7);
        std::erase_if(list, [](char c) { return c == '(' || c == ')'; });
        for (const auto& item : items(list)) {
          const auto [name, as] = renamed(item, " as ");
          if (name == "*") {
            if (!file.empty()) b.all.push_back(file);
            continue;
          }
          // A module of the package, else what its first file has.
          const auto inner = resolved(path, module + (module.ends_with('.') ? "" : ".") + name);
          if (!inner.empty()) b.names[as] = {inner, ""};
          else if (!file.empty()) b.names[as] = {file, name};
        }
      }
    }
  }

  static void braces(std::string_view list, std::string_view by, const std::string& file, std::map<std::string, Brought::Name>& to) {
    const auto open = list.find('{');
    const auto close = list.find('}');
    if (open == std::string_view::npos || close == std::string_view::npos || close < open) return;
    for (const auto& item : items(list.substr(open + 1, close - open - 1))) {
      if (auto [name, as] = renamed(item, by); !name.empty() && !as.empty()) to[as] = {file, name};
    }
  }

  void javascript(const std::string& path, const std::vector<std::string>& lines, Brought& b) const {
    static constexpr std::array<std::string_view, 6> kBegins = {"import", "export", "const ", "let ", "var ", "module.exports"};
    for (std::size_t i = 0; i < lines.size(); ++i) {
      auto l = std::string(base::trim(lines[i]));
      if (std::ranges::none_of(kBegins, [&](std::string_view w) { return l.starts_with(w); }) && !l.starts_with("exports.")) continue;
      for (std::size_t more = 0; more < kMostLines && i + 1 < lines.size() && std::ranges::count(l, '{') > std::ranges::count(l, '}') && lists(l); ++more) l += " " + std::string(base::trim(lines[++i]));
      if (l.starts_with("import") || l.starts_with("export")) from(path, l, b);
      else if (l.starts_with("module.exports") || l.starts_with("exports.")) given(path, l, b);
      else required(path, l, b);
    }
  }

  // An opened list of names, and no body of a function.
  static bool lists(std::string_view l) {
    const auto before = std::string(base::trim(l.substr(0, l.find('{'))));
    return before == "import" || before == "import type" || before == "export" || before == "export type" || before == "const" || before == "let" || before == "var" ||
           before == "module.exports =" || before == "module.exports=" || (before.starts_with("import ") && before.ends_with(','));
  }

  void from(const std::string& path, const std::string& l, Brought& b) const {
    const bool out = l.starts_with("export");
    auto what = std::string_view(l).substr(6);
    const auto at = what.rfind(" from ");
    const auto at_brace = what.rfind("}from ");
    const auto cut = at != std::string_view::npos ? at : at_brace != std::string_view::npos ? at_brace + 1 : at;
    if (cut == std::string_view::npos) {
      if (!out) return;
      if (base::trim(what).starts_with("{")) braces(what, " as ", path, b.exports);
      if (const auto rest = std::string(base::trim(what)); rest.starts_with("default ")) unnamed(path, std::string_view(rest).substr(8), b);
      return;
    }
    const auto file = module_js(path, quoted(what.substr(cut)));
    if (file.empty()) return;
    what = base::trim(what.substr(0, cut));
    if (what.starts_with("type ")) what = base::trim(what.substr(5));
    auto& to = out ? b.exports : b.names;
    braces(what, " as ", file, to);
    if (const auto star = what.find('*'); star != std::string_view::npos) {
      const auto as = what.find(" as ", star);
      if (as != std::string_view::npos) to[first_word(what.substr(as + 4))] = {file, ""};
      else if (out) b.all.push_back(file);
    }
    if (const auto name = first_word(what); !out && !name.empty()) b.names[name] = {file, "default"};
  }

  // const P = require("./price"), const { tax: vat } = await import("./tax.js")
  void required(const std::string& path, const std::string& l, Brought& b) const {
    const auto eq = l.find('=');
    if (eq == std::string::npos) return;
    auto value = base::trim(std::string_view(l).substr(eq + 1));
    if (value.starts_with("await ")) value = base::trim(value.substr(6));
    if (!value.starts_with("require(") && !value.starts_with("import(")) return;
    const auto file = module_js(path, quoted(value));
    if (file.empty()) return;
    const auto left = std::string_view(l).substr(0, eq);
    if (base::contains(std::string(left), "{")) braces(left, ":", file, b.names);
    else b.names[first_word(left.substr(left.find(' ')))] = {file, "", true};
  }

  // module.exports = { a, b: c }, module.exports = total, exports.vat = tax
  static void given(const std::string& path, const std::string& l, Brought& b) {
    const auto eq = l.find('=');
    if (eq == std::string::npos) return;
    const auto left = std::string(base::trim(std::string_view(l).substr(0, eq)));
    const auto value = base::trim(std::string_view(l).substr(eq + 1));
    if (left != "module.exports") {
      const auto name = left.substr(left.rfind('.') + 1);
      const auto word = first_word(value);
      if (!word.empty() && word != name && base::trim(value.substr(word.size())).find_first_not_of(';') == std::string_view::npos) b.exports[name] = {path, word};
      return;
    }
    if (!value.starts_with("{")) return unnamed(path, value, b);
    const auto inside = value.substr(1, std::min(value.find('}'), value.size()) - 1);
    for (const auto& item : items(inside)) {
      const auto [name, as] = renamed(item, ":");
      if (!name.empty() && !as.empty() && name != as) b.exports[name] = {path, as};
    }
  }

  static void unnamed(const std::string& path, std::string_view value, Brought& b) {
    auto word = first_word(value);
    for (const char* before : {"async", "function", "class"}) {
      if (word != before) continue;
      value = base::trim(base::trim(value).substr(word.size()));
      if (value.starts_with("*")) value = base::trim(value.substr(1));
      word = first_word(value);
    }
    if (!word.empty()) b.exports["default"] = {path, word};
  }
};

}  // namespace

std::map<std::string, Brought> brought(const std::map<std::string, std::string>& text) {
  const Reader r(text);
  std::map<std::string, Brought> out;
  for (const auto& [path, content] : text) {
    const auto* lang = project::language_of(path);
    if (lang == nullptr) continue;
    const bool script = lang->id == "javascript" || lang->id == "typescript";
    if (!script && lang->id != "python") continue;
    Brought b;
    const auto lines = base::split(content, '\n', false);
    script ? r.javascript(path, lines, b) : r.python(path, lines, b);
    out.emplace(path, std::move(b));
  }
  return out;
}

}  // namespace kk::edit
