#include "kk/project/lang.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "kk/base/text.hpp"
#include "kk/project/model.hpp"

namespace kk::project {

namespace {

using Pairs = std::vector<std::pair<std::string, std::string>>;

std::vector<Language> make_languages() {
  const Pairs c_block = {{"/*", "*/"}};
  std::vector<Language> v;
  auto add = [&](Language l) { v.push_back(std::move(l)); };
  // C and C++ (tree-sitter, kk_code CodeAnalyzer). Objective-C has its own entry: tree-sitter-cpp
  // does not parse it.
  add({"cpp", "C/C++", {".cpp", ".cc", ".cxx", ".c", ".hpp", ".hh", ".h", ".hxx", ".ipp", ".inl"},
       {".hpp", ".hh", ".h", ".hxx", ".ipp", ".inl"}, true, {"//"}, c_block, "\"'", false, false, false,
       {"c", "c++", "cxx"}});
  add({"objc", "Objective-C", {".m", ".mm"}, {}, false, {"//"}, c_block, "\"'", false, false, false, {"objective-c"}});
  add({"python", "Python", {".py", ".pyi", ".pyw"}, {".pyi"}, false, {"#"}, {}, "\"'", true, false, false, {"py"}});
  add({"typescript", "TypeScript", {".ts", ".tsx", ".mts", ".cts", ".d.ts"}, {".d.ts"}, false, {"//"}, c_block, "\"'`",
       false, false, false, {"ts"}});
  add({"javascript", "JavaScript", {".js", ".jsx", ".mjs", ".cjs"}, {}, false, {"//"}, c_block, "\"'`", false, false,
       false, {"js", "node"}});
  add({"go", "Go", {".go"}, {}, false, {"//"}, c_block, "\"`", false, false, true, {"golang"}});
  add({"rust", "Rust", {".rs"}, {}, false, {"//"}, c_block, "\"", false, false, false, {"rs"}});
  add({"java", "Java", {".java"}, {}, false, {"//"}, c_block, "\"'", true, false, false, {}});
  add({"kotlin", "Kotlin", {".kt", ".kts"}, {}, false, {"//"}, c_block, "\"'", true, false, false, {"kt"}});
  add({"scala", "Scala", {".scala", ".sc"}, {}, false, {"//"}, c_block, "\"'", true, false, false, {}});
  add({"csharp", "C#", {".cs"}, {}, false, {"//"}, c_block, "\"'", true, false, false, {"cs", "c#"}});
  add({"fsharp", "F#", {".fs", ".fsx", ".fsi"}, {".fsi"}, false, {"//"}, {{"(*", "*)"}}, "\"", true, false, false,
       {"fs", "f#"}});
  add({"swift", "Swift", {".swift"}, {}, false, {"//"}, c_block, "\"", true, false, false, {}});
  add({"dart", "Dart", {".dart"}, {}, false, {"//"}, c_block, "\"'", true, false, false, {}});
  add({"php", "PHP", {".php"}, {}, false, {"//", "#"}, c_block, "\"'", false, false, false, {}});
  add({"ruby", "Ruby", {".rb", ".rake"}, {}, false, {"#"}, {{"\n=begin", "\n=end"}}, "\"'", false, false, false, {"rb"}});
  add({"lua", "Lua", {".lua"}, {}, false, {"--"}, {{"--[[", "]]"}}, "\"'", false, false, false, {}});
  add({"bash", "Shell", {".sh", ".bash", ".zsh", ".ksh"}, {}, false, {"#"}, {}, "\"'", false, true, false,
       {"sh", "shell", "zsh"}});
  add({"perl", "Perl", {".pl", ".pm"}, {}, false, {"#"}, {{"\n=pod", "\n=cut"}}, "\"'", false, true, false, {}});
  add({"r", "R", {".r"}, {}, false, {"#"}, {}, "\"'", false, false, false, {}});
  add({"julia", "Julia", {".jl"}, {}, false, {"#"}, {{"#=", "=#"}}, "\"", true, false, false, {}});
  add({"elixir", "Elixir", {".ex", ".exs"}, {}, false, {"#"}, {}, "\"'", true, false, false, {}});
  add({"erlang", "Erlang", {".erl", ".hrl"}, {".hrl"}, false, {"%"}, {}, "\"", false, false, false, {}});
  add({"haskell", "Haskell", {".hs"}, {}, false, {"--"}, {{"{-", "-}"}}, "\"", false, false, false, {"hs"}});
  add({"ocaml", "OCaml", {".ml", ".mli"}, {".mli"}, false, {}, {{"(*", "*)"}}, "\"", false, false, false, {"ml"}});
  add({"clojure", "Clojure", {".clj", ".cljs", ".cljc"}, {}, false, {";"}, {}, "\"", false, false, false, {}});
  add({"zig", "Zig", {".zig"}, {}, false, {"//"}, {}, "\"", false, false, false, {}});
  add({"nim", "Nim", {".nim"}, {}, false, {"#"}, {{"#[", "]#"}}, "\"", true, false, false, {}});
  return v;
}

std::string lower_name(const std::filesystem::path& p) { return base::to_lower(p.filename().string()); }

bool ends_with_ext(const std::string& name, const std::string& ext) {
  return name.size() > ext.size() && name.ends_with(ext);
}

}  // namespace

const std::vector<Language>& languages() {
  static const std::vector<Language> v = make_languages();
  return v;
}

const Language* language_by_id(std::string_view id_in) {
  const auto id = base::to_lower(id_in);
  for (const auto& l : languages()) {
    if (l.id == id || std::find(l.aliases.begin(), l.aliases.end(), id) != l.aliases.end()) return &l;
  }
  return nullptr;
}

const Language* language_of(const std::filesystem::path& p) {
  auto name = lower_name(p);
  const Language* best = nullptr;
  std::size_t best_len = 0;
  // The longest matching extension wins: "x.d.ts" is TypeScript's interface, not a ".ts" file.
  for (const auto& l : languages()) {
    for (const auto& e : l.exts) {
      if (e.size() > best_len && ends_with_ext(name, e)) {
        best = &l;
        best_len = e.size();
      }
    }
  }
  return best;
}

bool is_interface_file(const std::filesystem::path& p) {
  const auto* l = language_of(p);
  if (l == nullptr) return false;
  auto name = lower_name(p);
  return std::any_of(l->interface_exts.begin(), l->interface_exts.end(), [&](const std::string& e) { return ends_with_ext(name, e); });
}

bool is_contract_file(const std::filesystem::path& p) {
  const auto* l = language_of(p);
  if (l == nullptr) return false;
  return !l->split_interface || is_interface_file(p);
}

bool is_auto_lang(const Project& p) { return base::to_lower(base::trim(p.lang.value)) == "auto"; }

std::vector<const Language*> project_languages(const Project& p) {
  if (is_auto_lang(p)) return {};
  std::vector<const Language*> out;
  bool any_token = false;
  for (const auto& w : base::split(p.lang.value, ' ')) {
    auto word = std::string(base::trim(w));
    if (word.empty()) continue;
    any_token = true;
    const auto* l = language_by_id(word);
    if (l != nullptr && std::find(out.begin(), out.end(), l) == out.end()) out.push_back(l);
  }
  if (out.empty() && !any_token) out.push_back(language_by_id("cpp"));
  return out;
}

bool project_has_cpp(const Project& p) {
  if (is_auto_lang(p) || base::to_lower(base::trim(p.lang.value)) == "notes") return false;
  auto langs = project_languages(p);
  return std::any_of(langs.begin(), langs.end(), [](const Language* l) { return l->id == "cpp"; });
}

bool is_page_project(const Project& p) {
  if (p.mixed_page) return true;
  const auto words = base::split_ws(base::to_lower(p.lang.value));
  if (std::find(words.begin(), words.end(), "html") == words.end()) return false;
  const auto langs = project_languages(p);
  return std::all_of(langs.begin(), langs.end(), [](const Language* l) { return l->id == "javascript"; });
}

bool flat_blocks(const Project& p) {
  if (project_has_cpp(p) || is_auto_lang(p) || base::to_lower(base::trim(p.lang.value)) == "notes") return false;
  return !project_languages(p).empty() || is_page_project(p);
}

bool flat_block(const Project& p, const Block& b) { return flat_blocks(p) || (project_has_cpp(p) && !b.language.empty() && b.language != "cpp"); }

bool is_project_code(const Project& p, const std::filesystem::path& file) {
  const auto* l = language_of(file);
  if (l == nullptr) return false;
  auto langs = project_languages(p);
  return std::find(langs.begin(), langs.end(), l) != langs.end();
}

std::size_t regex_end(const Language& lang, std::string_view text, std::size_t i, std::string_view before) {
  if ((lang.id != "javascript" && lang.id != "typescript") || i >= text.size() || text[i] != '/') return i;
  const auto name_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$' || static_cast<unsigned char>(c) >= 0x80; };
  while (!before.empty() && std::isspace(static_cast<unsigned char>(before.back())) != 0) before.remove_suffix(1);
  while (lang.id == "typescript" && before.size() > 1 && before.back() == '!') {  // a[0]! / 2: it is there; `!/x/` stands behind no value
    const char c = before[before.size() - 2];
    if (!name_char(c) && c != ')' && c != ']' && c != '!') break;
    before.remove_suffix(1);
  }
  if (!before.empty()) {  // behind a value it divides
    const char c = before.back();
    if (name_char(c)) {
      static const std::set<std::string_view> kNoValue = {"return", "typeof", "case", "in", "of", "delete", "void", "throw", "new", "instanceof", "do", "else", "yield", "await"};
      auto b = before.size();
      while (b > 0 && name_char(before[b - 1])) --b;
      if (!kNoValue.contains(before.substr(b)) || (b > 0 && before[b - 1] == '.')) return i;
    } else if (std::string_view(")]}'\"`<").find(c) != std::string_view::npos || before.ends_with("++") || before.ends_with("--") || (c == '>' && !before.ends_with("=>"))) {
      return i;
    }
  }
  bool in_class = false;  // in [...] a "/" closes nothing
  for (auto j = i + 1; j < text.size() && text[j] != '\n'; ++j) {
    if (text[j] == '\\') ++j;
    else if (text[j] == '[') in_class = true;
    else if (text[j] == ']') in_class = false;
    else if (text[j] == '/' && !in_class) return j + 1;
  }
  return i;
}

std::pair<std::size_t, std::size_t> raw_string(const Language& lang, std::string_view text, std::size_t quote) {
  const std::pair none(quote, quote);
  if (quote >= text.size()) return none;
  if (lang.id == "go" && text[quote] == '`') return {quote, std::min(text.find('`', quote + 1), text.size() - 1) + 1};
  if (text[quote] != '"') return none;
  auto from = quote;
  const auto back = [&](std::string_view what) {
    const bool there = text.substr(0, from).ends_with(what);
    if (there) from -= what.size();
    return there;
  };
  auto open = quote;  // what it says stands behind here
  std::string close = "\"";
  if (lang.id == "cpp") {  // u8R"x(...)x"
    if (!back("R")) return none;
    if (!back("u8") && !back("u") && !back("U")) back("L");
    open = text.find('(', quote);
    if (open == std::string_view::npos || open - quote > 17) return none;
    const auto word = text.substr(quote + 1, open - quote - 1);
    if (word.find_first_of(" \\)\"\t\r\n") != std::string_view::npos) return none;
    close = ")" + std::string(word) + "\"";
  } else if (lang.id == "rust" || lang.id == "swift") {  // br#"..."#, #"..."#
    while (back("#")) close += '#';
    if (lang.id == "swift" ? from == quote : !back("r")) return none;
    if (lang.id == "swift" && text.substr(quote).starts_with("\"\"\"")) {
      close.insert(0, "\"\"");
      open += 2;
    }
    if (lang.id == "rust" && !back("b")) back("c");
  } else if (lang.id == "csharp") {  // $@"...", where "" is a quote
    const bool first = back("@");
    back("$");
    if (!first && !back("@")) return none;
    auto i = quote + 1;
    while (i < text.size() && (text[i] != '"' || text.substr(i + 1).starts_with('"'))) i += text[i] == '"' ? 2 : 1;
    return {from, std::min(i + 1, text.size())};
  } else {
    return none;
  }
  if (from > 0 && (std::isalnum(static_cast<unsigned char>(text[from - 1])) != 0 || text[from - 1] == '_')) return none;  // the end of a name
  const auto end = text.find(close, open + 1);
  return {from, end == std::string_view::npos ? text.size() : end + close.size()};
}

}  // namespace kk::project
