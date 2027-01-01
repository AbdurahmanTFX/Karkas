#include "kk/shop/rules.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <functional>
#include <map>

#include "kk/analysis/lexical.hpp"
#include "kk/base/text.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"

namespace kk::shop {

namespace {

constexpr std::size_t kMostFunctions = 7, kLeastGuarantees = 3, kMostGuarantees = 6;
constexpr std::size_t kLongestAbout = 8000;  // bytes, two pages: a model pays for each of them
constexpr std::size_t kLongestLine = 400;    // characters; more is packed code nobody reads
constexpr std::array<std::string_view, 5> kParts{"What it is for", "How it works", "Settings", "Example", "What it does not do"};
constexpr std::array<std::string_view, 3> kUnfinished{"your project here", "replace this", "todo"};

// How a word stands in the code. Name: anywhere, as a whole. Call: a function of nobody, followed by "(": `open(`, not `window.open(`.
enum class As { Name, Call };
struct Word {
  std::string_view language, right, word;
  As as = As::Name;
};
constexpr auto kWords = std::to_array<Word>({
    {"cpp", "net", "socket", As::Call},
    {"cpp", "files", "fstream"},
    {"cpp", "files", "ifstream"},
    {"cpp", "files", "ofstream"},
    {"cpp", "files", "filesystem"},
    {"cpp", "files", "fopen"},
    {"cpp", "process", "system", As::Call},
    {"cpp", "process", "popen"},
    {"cpp", "process", "fork", As::Call},
    {"cpp", "process", "execv"},
    {"cpp", "process", "execvp"},
    {"cpp", "process", "execl"},
    {"cpp", "process", "posix_spawn"},
    {"cpp", "process", "CreateProcess"},
    {"cpp", "process", "ShellExecute"},
    {"cpp", "env", "getenv"},
    {"cpp", "code", "dlopen"},
    {"cpp", "code", "LoadLibrary"},
    {"python", "net", "socket"},
    {"python", "net", "http.client"},
    {"python", "net", "http.server"},
    {"python", "net", "urllib.request"},
    {"python", "net", "urllib3"},
    {"python", "net", "requests"},
    {"python", "net", "aiohttp"},
    {"python", "net", "httpx"},
    {"python", "net", "smtplib"},
    {"python", "net", "ftplib"},
    {"python", "net", "open_connection"},
    {"python", "files", "open", As::Call},
    {"python", "files", "pathlib"},
    {"python", "files", "shutil"},
    {"python", "files", "tempfile"},
    {"python", "files", "sqlite3"},
    {"python", "files", "os.open"},
    {"python", "files", "os.remove"},
    {"python", "files", "os.replace"},
    {"python", "files", "os.rename"},
    {"python", "files", "os.makedirs"},
    {"python", "process", "subprocess"},
    {"python", "process", "multiprocessing"},
    {"python", "process", "os.system"},
    {"python", "process", "os.popen"},
    {"python", "process", "os.fork"},
    {"python", "env", "os.environ"},
    {"python", "env", "os.getenv"},
    {"python", "code", "eval", As::Call},
    {"python", "code", "exec", As::Call},
    {"python", "code", "compile", As::Call},
    {"python", "code", "__import__"},
    {"python", "code", "importlib"},
    {"python", "code", "ctypes"},
    {"python", "code", "pickle"},
    {"python", "code", "marshal"},
    {"javascript", "net", "fetch", As::Call},
    {"javascript", "net", "XMLHttpRequest"},
    {"javascript", "net", "WebSocket"},
    {"javascript", "net", "EventSource"},
    {"javascript", "files", "localStorage"},
    {"javascript", "files", "indexedDB"},
    {"javascript", "env", "process.env"},
    {"javascript", "code", "eval", As::Call},
    {"javascript", "code", "Function", As::Call},
});

// What stands between the quotes of an import: a header or a module, whole or up to a "/".
struct Module {
  std::string_view language, right, name;
};
constexpr auto kModules = std::to_array<Module>({
    {"cpp", "net", "curl"},           {"cpp", "net", "sys/socket.h"},       {"cpp", "net", "winsock2.h"},          {"cpp", "net", "boost/asio.hpp"},
    {"cpp", "net", "asio.hpp"},       {"cpp", "files", "sqlite3.h"},        {"javascript", "net", "http"},         {"javascript", "net", "https"},
    {"javascript", "net", "http2"},   {"javascript", "net", "net"},         {"javascript", "net", "tls"},          {"javascript", "net", "dgram"},
    {"javascript", "net", "dns"},     {"javascript", "net", "axios"},       {"javascript", "net", "undici"},       {"javascript", "net", "ws"},
    {"javascript", "files", "fs"},    {"javascript", "files", "sqlite"},    {"javascript", "files", "better-sqlite3"}, {"javascript", "process", "child_process"},
    {"javascript", "process", "cluster"}, {"javascript", "process", "worker_threads"}, {"javascript", "code", "vm"},
});

bool in_name(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$'; }

bool stands_in(std::string_view line, const Word& w) {
  for (auto at = line.find(w.word); at != std::string_view::npos; at = line.find(w.word, at + 1)) {
    const auto after = at + w.word.size();
    if ((at > 0 && in_name(line[at - 1])) || (after < line.size() && in_name(line[after]))) continue;
    if (w.as == As::Name) return true;
    const auto before = base::trim(line.substr(0, at));
    const auto next = base::trim(line.substr(after));
    const bool of_somebody = before.ends_with('.') || before.ends_with("->") || (before.ends_with("::") && !before.ends_with("std::"));
    const bool defined = before.ends_with("def") || before.ends_with("function");
    if (next.starts_with('(') && !of_somebody && !defined) return true;
  }
  return false;
}

// A name in the code that is imported, and where it stands in it.
struct Import {
  std::size_t at = 0;
  std::string name;
};

std::size_t behind_space(std::string_view code, std::size_t i) {
  while (i < code.size() && std::isspace(static_cast<unsigned char>(code[i])) != 0) ++i;
  return i;
}

// What `word` stands before as a name of its own, `of(position behind it)`.
void each_word(std::string_view code, std::string_view word, const std::function<void(std::size_t)>& of) {
  for (auto at = code.find(word); at != std::string_view::npos; at = code.find(word, at + 1)) {
    const auto after = at + word.size();
    if ((at == 0 || (!in_name(code[at - 1]) && code[at - 1] != '.')) && (after == code.size() || !in_name(code[after]))) of(after);
  }
}

// `code` is `text` without its comments and without what stands in its strings, letter for letter at the same place: an import is looked for in
// the one, its name read in the other.
void header_imports(std::string_view text, std::string_view code, std::vector<Import>& out) {  // #include "curl/curl.h"
  for (std::size_t from = 0; from < code.size();) {
    const auto end = std::min(code.find('\n', from), code.size());
    auto i = behind_space(code, from);
    if (i < end && code[i] == '#') i = behind_space(code, i + 1);
    else i = end;
    if (i < end && code.substr(i).starts_with("include")) {
      const auto a = code.find_first_of("<\"", i);
      const auto b = a < end ? code.find(code[a] == '<' ? '>' : '"', a + 1) : std::string_view::npos;
      if (b < end) out.push_back({a, std::string(text.substr(a + 1, b - a - 1))});
    }
    from = end + 1;
  }
}

void script_imports(std::string_view text, std::string_view code, std::vector<Import>& out) {  // from 'node:fs', import 'x', import('x'), require('x')
  for (const std::string_view word : {"from", "import", "require", "module.require", "globalThis.require"}) {
    each_word(code, word, [&](std::size_t after) {
      const bool asks = word.ends_with("require");
      auto i = behind_space(code, after);
      if (asks && code.substr(i).starts_with("?.")) i = behind_space(code, i + 2);
      const bool called = i < code.size() && code[i] == '(';
      if (called ? word == "from" : asks) return;
      if (called) i = behind_space(code, i + 1);
      if (i >= code.size() || (code[i] != '\'' && code[i] != '"' && (code[i] != '`' || !called))) return;
      const auto b = code.find(code[i], i + 1);
      if (b == std::string_view::npos) return;
      auto name = std::string(text.substr(i + 1, b - i - 1));
      if (name.starts_with("node:")) name.erase(0, 5);
      out.push_back({i, std::move(name)});
    });
  }
}

// `from os import path, system as s`: os.path and os.system, each where it stands; all of them: "os.*".
void python_imports(std::string_view code, std::vector<Import>& out) {
  each_word(code, "from", [&](std::size_t after) {
    const auto word = [&](std::size_t& i, std::string_view more) {
      const auto a = i;
      while (i < code.size() && (in_name(code[i]) || more.find(code[i]) != std::string_view::npos)) ++i;
      return std::string(code.substr(a, i - a));
    };
    auto i = behind_space(code, after);
    const auto module = word(i, ".");
    i = behind_space(code, i);
    if (module.empty() || module.starts_with('.') || word(i, "") != "import") return;
    i = behind_space(code, i);
    const bool several = i < code.size() && code[i] == '(';  // over the ends of lines
    if (several) ++i;
    bool named = false;  // the name stands there, what follows says how it is called here
    for (; i < code.size() && code[i] != ')' && code[i] != ';'; ++i) {
      if (code[i] == '\\') i = std::min(code.find('\n', i), code.size() - 1);
      else if (code[i] == '\n' && !several) return;
      else if (code[i] == ',') named = false;
      else if ((in_name(code[i]) || code[i] == '*') && !named) {
        const auto at = i;
        out.push_back({at, module + "." + word(i, "*")});
        named = true;
        --i;
      }
    }
  });
}

std::vector<Import> imports_of(std::string_view language, std::string_view text, std::string_view code) {
  std::vector<Import> out;
  if (language == "cpp") header_imports(text, code, out);
  else if (language == "javascript") script_imports(text, code, out);
  else if (language == "python") python_imports(code, out);
  return out;
}

// The code without comments and without what stands in its strings, but with the values in them: `${await fetch(url)}`.
std::string code_of(const project::Language& lang, std::string_view text) {
  auto parts = analysis::code_parts(lang, text);
  for (const auto& [from, to] : parts.values) parts.code.replace(from, to - from, code_of(lang, text.substr(from, to - from)));
  return std::move(parts.code);
}

bool is_module(std::string_view name, std::string_view module) { return name == module || (name.starts_with(module) && name[module.size()] == '/'); }

std::string needs(const Use& u) {
  const auto at = fmt::format("{}:{}: {}", u.file, u.line, u.word);
  return u.right == "code" ? at + " runs code from a text, no node may do that" : fmt::format("{} needs a line `right {} <why>` in the card", at, u.right);
}

// What stands between quotes in a line and is one long word of the letters keys are made of: only there a key is written down, a name in the
// code may look like one.
std::vector<std::string> long_words(std::string_view line) {
  constexpr std::size_t kShortestKey = 20;
  std::vector<std::string> out;
  std::string word;
  char quote = 0;
  for (const char c : line) {
    if (quote == 0) {
      if (c == '"' || c == '\'' || c == '`') quote = c;
      word.clear();
    } else if (c == quote) {
      const bool of_a_key = std::ranges::all_of(word, [](char x) { return (in_name(x) && x != '$') || x == '-' || x == '+' || x == '/' || x == '='; });
      if (word.size() >= kShortestKey && of_a_key) out.push_back(word);
      quote = 0;
    } else {
      word += c;
    }
  }
  return out;
}

// The files of the node a person has to be able to read: lines nobody can, keys, work left to whoever takes it.
void read_file(const std::string& path, const std::string& text, std::vector<std::string>& out) {
  if (base::contains(text, std::string_view("\0", 1))) return out.push_back(path + " is no text: a node has only files people can read");
  const auto lines = base::split(text, '\n', false);  // the empty ones count
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const auto at = fmt::format("{}:{}: ", path, i + 1);
    if (lines[i].size() > kLongestLine) out.push_back(fmt::format("{}a line of {} characters cannot be read, {} are the most", at, lines[i].size(), kLongestLine));
    if (std::ranges::any_of(long_words(lines[i]), [](const std::string& q) { return project::looks_like_secret(q); })) out.push_back(at + "this looks like a key or a password");
    const auto small = base::to_lower(lines[i]);
    if (std::ranges::any_of(kUnfinished, [&](std::string_view s) { return base::contains(small, s); })) {
      out.push_back(at + "asks to change its code: a node works as it is taken");
    }
  }
}

void read_about(const Node& n, std::vector<std::string>& out) {
  const auto text = n.about(false);
  if (text.empty()) return out.push_back("no description about.md");
  if (text.size() > kLongestAbout) out.push_back(fmt::format("about.md has {} bytes, {} are the most: a model pays for each of them", text.size(), kLongestAbout));
  const auto lines = base::split(text, '\n', true);
  const auto part = [&](std::string_view name) {
    const auto head = "## " + std::string(name);
    if (std::ranges::none_of(lines, [&](const std::string& l) { return base::trim(l) == head; })) out.push_back(fmt::format("about.md has no part \"{}\"", head));
  };
  for (const auto p : kParts) part(p);
  if (!n.modes.empty()) part("Modes");
  std::vector<std::string> names;
  if (n.block) std::ranges::for_each(n.block->ports, [&](const auto& p) { names.push_back(p.name); });
  for (const auto& m : n.modes) names.push_back(m.id);
  for (const auto& name : names) {
    if (!stands_in(text, {"", "", name})) out.push_back("about.md does not name " + name);
  }
}

// The blocks it takes that its example leaves out although they have code in that language.
std::vector<std::string> not_shown(const Catalogue& c, const Node& n, const std::string& language) {
  std::vector<std::string> out;
  const auto* lang = project::language_by_id(language);
  const auto files = n.example(language);
  if (lang == nullptr || files.empty()) return out;
  for (const auto& id : n.takes) {
    const auto* t = c.find(id);
    if (t == nullptr || !t->block || t->files_of(language).empty()) continue;
    const bool named = std::ranges::any_of(files, [&](const auto& file) {
      const auto raw = base::split(file.second, '\n', false), code = base::split(analysis::code_parts(*lang, file.second).code, '\n', false);
      for (std::size_t i = 0; i < std::min(raw.size(), code.size()); ++i) {  // the name of a file stands in a text: a comment does not count
        if (!base::trim(code[i]).empty() && stands_in(raw[i], {"", "", id})) return true;
      }
      return false;
    });
    if (!named) out.push_back(id);
  }
  return out;
}

std::string left_out(const std::string& variant, const std::vector<std::string>& nodes) {
  return fmt::format("{}: the example does not use {}: with a stand-in nobody sees whether they fit together", variant, base::join(nodes, ", "));
}

// A kit has no code of its own: that its blocks work together shows a program, in each language all of them have code in (docs/adr/0127).
void read_kit(const Catalogue& c, const Node& n, std::vector<std::string>& out) {
  const auto parts = with_taken(c, n);
  for (const auto& l : project::languages()) {
    if (parts.empty() || !std::ranges::all_of(parts, [&](const Node* x) { return std::ranges::contains(x->languages(), l.id); })) continue;
    if (n.example(l.id).empty()) out.push_back(fmt::format("{0}: no example, the folder {0}/example shows how its blocks work together", l.id));
    else if (const auto left = not_shown(c, n, l.id); !left.empty()) out.push_back(left_out(l.id, left));
  }
  for (const auto& [path, text] : n.files) read_file(path, text, out);
}

}  // namespace

std::vector<Use> rights_used(const Node& n, std::string_view variant) {
  std::vector<Use> out;
  const auto language = language_of(variant);
  const auto* lang = project::language_by_id(language);
  if (lang == nullptr) return out;
  for (const auto& [path, text] : n.files) {
    const auto own = std::string(variant) + "/";
    if (!path.starts_with(own) || path.starts_with(own + "tests/") || path.starts_with(own + "example/")) continue;
    const auto code = code_of(*lang, text);
    std::map<int, std::vector<Use>> uses;  // by line, each right once
    const auto add = [&](int line, std::string_view right, std::string word) {
      auto& here = uses[line];
      if (std::ranges::find(here, right, &Use::right) == here.end()) here.push_back({std::string(right), path, line, std::move(word)});
    };
    const auto lines = base::split(code, '\n', false);  // the empty ones count
    for (std::size_t i = 0; i < lines.size(); ++i) {
      for (const auto& w : kWords) {
        if (w.language == language && stands_in(lines[i], w)) add(static_cast<int>(i) + 1, w.right, std::string(w.word));
      }
    }
    for (const auto& [at, name] : imports_of(language, text, code)) {
      const auto line = static_cast<int>(std::count(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(at), '\n')) + 1;
      for (const auto& m : kModules) {
        if (m.language == language && is_module(name, m.name)) add(line, m.right, name);
      }
      for (const auto& w : kWords) {  // what python calls os.system is imported from os by its name
        if (w.language != language || language != "python" || !base::contains(w.word, ".")) continue;
        if (name == w.word || (name.ends_with(".*") && w.word.starts_with(name.substr(0, name.size() - 1)))) add(line, w.right, std::string(w.word));
      }
    }
    for (auto& [line, here] : uses) out.insert(out.end(), here.begin(), here.end());
  }
  return out;
}

std::vector<std::string> lacking(const Catalogue& c, const Node& n) {
  auto out = check_node(c, n);
  if (n.author.empty()) out.push_back("no author: a line `by <name>`");
  read_about(n, out);
  if (!n.block) {  // a kit brings others and nothing of its own
    read_kit(c, n, out);
    return out;
  }

  if (const auto functions = n.block->ports.size(); functions > kMostFunctions) out.push_back(fmt::format("{} functions, {} are the most: divide the node, or do more by its settings", functions, kMostFunctions));
  if (const auto gives = n.block->gives.size(); gives < kLeastGuarantees || gives > kMostGuarantees) {
    out.push_back(fmt::format("{} guarantees, asked are {} to {}", gives, kLeastGuarantees, kMostGuarantees));
  }
  if (n.limits.empty()) out.push_back("a line `not` says what it does not do");
  for (const auto& m : n.modes) {
    if (std::ranges::none_of(n.block->invs, [&](const auto& inv) { return stands_in(inv.text, {"", "", m.id}); })) out.push_back(fmt::format("no guarantee says what the mode {} does", m.id));
  }

  std::vector<std::string> used;
  for (const auto& v : n.variants()) {
    for (const auto& u : rights_used(n, v)) {
      used.push_back(u.right);
      if (std::ranges::find(n.rights, u.right, &Right::kind) == n.rights.end()) out.push_back(needs(u));
    }
    if (base_of(v).empty() && n.example(v).empty()) out.push_back(fmt::format("{0}: no example, the folder {0}/example shows how it is used", v));
    if (const auto left = not_shown(c, n, v); !left.empty()) out.push_back(left_out(v, left));
    if (n.noticed(v) < 0) out.push_back(fmt::format("{}: not measured as it is now: karkas shop verify {} --write", v, n.id));
    else if (n.noticed(v) < project::kAllEnough) out.push_back(fmt::format("{}: its tests notice {:.0f}% of small wrong changes, {:.0f}% are asked", v, 100 * n.noticed(v), 100 * project::kAllEnough));
  }
  for (const auto& r : n.rights) {
    if (std::ranges::find(used, r.kind) == used.end()) out.push_back(fmt::format("the card asks for {}, its code never uses it", r.kind));
  }
  for (const auto& [path, text] : n.files) read_file(path, text, out);
  return out;
}

}  // namespace kk::shop
