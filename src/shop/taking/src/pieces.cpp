#include "pieces.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <ranges>
#include <regex>
#include <system_error>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/analysis/signature.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/gen.hpp"
#include "kk/project/lang.hpp"
#include "kk/shop/taking.hpp"

namespace kk::shop {

namespace {

// "a, b = f(1, 2), { c = 3 } = {}" in its three pieces; `text` begins after the bracket, the end is the one that closes it.
std::vector<std::string> split_params(std::string_view text) {
  std::vector<std::string> out(1);
  int depth = 0;
  char quote = 0;
  for (const char c : text) {
    if (quote != 0) {
      if (c == quote) quote = 0;
    } else if (c == '\'' || c == '"') {
      quote = c;
    } else if (c == '(' || c == '[' || c == '{') {
      ++depth;
    } else if (c == ')' || c == ']' || c == '}') {
      if (depth-- == 0) break;
    } else if (c == ',' && depth == 0) {
      out.emplace_back();
      continue;
    }
    out.back() += c;
  }
  std::vector<std::string> pieces;
  for (const auto& piece : out) {
    if (const auto p = base::trim(piece); !p.empty()) pieces.emplace_back(p);
  }
  return pieces;
}

// "ttl = 0" -> "ttl?", "**fields" -> "fields?", "{ level = 'info', now } = {}" -> "{level?, now}?".
std::string short_param(const std::string& piece) {
  if (piece.starts_with('{')) {
    std::vector<std::string> names;
    for (const auto& p : split_params(std::string_view(piece).substr(1))) names.push_back(short_param(p));
    return "{" + base::join(names, ", ") + "}" + (piece.ends_with('}') && !piece.ends_with("= {}") ? "" : "?");
  }
  const auto name = std::string(base::trim(std::string_view(piece).substr(0, piece.find('='))));
  const auto stars = name.find_first_not_of("*.");
  return name.substr(stars == std::string::npos ? name.size() : stars) + (stars != 0 || name.size() < piece.size() ? "?" : "");
}

struct Definition {
  std::string name;                 // "close_all", "constructor"
  std::string owner;                // the class it stands in
  std::vector<std::string> params;  // short ones
};

// The functions and methods a file of Python or JavaScript defines.
std::vector<Definition> definitions_of(const std::string& text, const std::string& language) {
  static const std::regex kPython("(^|\n)( *)(?:async )?(class|def) ([A-Za-z_][A-Za-z0-9_]*)(\\(?)");
  static const std::regex kScript("(^|\n)( *)(?:export )?(?:async )?(class |function )?([A-Za-z_$][A-Za-z0-9_$]*)(\\(?)");
  std::vector<Definition> out;
  std::string owner;
  for (std::sregex_iterator it(text.begin(), text.end(), language == "python" ? kPython : kScript), end; it != end; ++it) {
    const auto& m = *it;
    const auto word = std::string(base::trim(m[3].str()));
    if (word == "class") {
      owner = m[4];
      continue;
    }
    if (m[5].length() == 0 || (word.empty() && m[2].length() != 2)) continue;
    if (m[2].length() == 0) owner.clear();
    Definition d{base::to_ident(m[4].str()), owner, {}};
    for (const auto& piece : split_params(std::string_view(text).substr(static_cast<std::size_t>(m.position(0) + m.length(0))))) {
      if (piece != "self" && piece != "*") d.params.push_back(short_param(piece));
    }
    out.push_back(std::move(d));
  }
  return out;
}

std::vector<Definition> code_of(const Node& n, const std::string& variant) {
  std::vector<Definition> out;
  for (const auto& [path, text] : n.files_of(variant)) {
    if (path.starts_with("tests/")) continue;
    for (auto& d : definitions_of(text, language_of(variant))) out.push_back(std::move(d));
  }
  return out;
}

std::string card_type(const std::string& type) { return base::replace_all(analysis::card_type(type), "std::", ""); }

std::vector<project::Port> with_header_types(const Node& n, const std::string& variant) {
  analysis::CodeAnalyzer analyzer;
  std::vector<analysis::SymbolFact> symbols;
  for (const auto& [path, text] : n.files_of(variant)) {
    if (!path.starts_with("api/")) continue;
    for (auto& x : analyzer.analyze({path, n.id, "api", "", 0, false}, text).symbols) {
      if ((x.kind == "method" || x.kind == "function") && !x.signature.empty()) symbols.push_back(std::move(x));
    }
  }
  auto ports = n.block->ports;
  for (auto& p : ports) {
    const analysis::SymbolFact* found = nullptr;
    for (const auto& x : symbols) {
      if (base::to_ident(x.name) == p.name && (found == nullptr || x.params == static_cast<int>(p.params.size()))) found = &x;
    }
    if (found == nullptr) continue;
    const auto signature = analysis::decode_signature(found->signature);
    p.ret = card_type(signature.ret);
    if (signature.params.size() == p.params.size()) continue;
    p.params.clear();
    for (const auto& [type, name] : signature.params) p.params.push_back(name.empty() ? card_type(type) : name);
  }
  return ports;
}

// "api/cache.hpp" in the folders of this project.
std::string place(const project::Dirs& dirs, const std::string& path) {
  for (const auto& [usual, own] : {std::pair("api/", &dirs.api), std::pair("impl/", &dirs.impl), std::pair("tests/", &dirs.tests)}) {
    if (path.starts_with(usual)) return *own + "/" + path.substr(std::string_view(usual).size());
  }
  return path;
}

project::TextItem note(std::string text) {
  project::TextItem item;
  item.text = std::move(text);
  return item;
}

// "on SQLite: kept in one file; needs Node 22.13": what whoever works with the block has to know of its variant.
std::string on_base(const Node& n, const std::string& variant) {
  const auto* on = n.stands_on(base_of(variant));
  const auto needs = needs_of(n, variant);
  std::string out = on != nullptr ? fmt::format("on {}: {}", on->name, on->text) : "";
  if (!needs.empty()) out += (out.empty() ? "" : ". ") + fmt::format("Needs {}", needs);
  return out;
}

}  // namespace

project::Scalar written(std::string value) {
  project::Scalar s;
  s.value = std::move(value);
  s.set = true;
  return s;
}

project::Block card_of(const project::Schema& s, const Node& n, const std::string& id, const std::string& variant, const std::string& asked) {
  project::Block b = project::without_formula(*n.block);
  b.id = id;
  const bool several = project::is_auto_lang(s.project) || project::project_languages(s.project).size() > 1;
  const auto language = variant.empty() ? asked : language_of(variant);
  b.origin = written(fmt::format("shop:{}@{}{}{}", n.id, n.version, several && !language.empty() ? " lang=" + language : "",
                                 base_of(variant).empty() ? "" : " base=" + base_of(variant)));
  if (!variant.empty()) {
    b.ports = functions_of(n, variant);
    if (const auto how = made_with(n, variant); !how.empty()) b.notes.push_back(note("made with " + how));
    if (const auto on = on_base(n, variant); !on.empty()) b.notes.push_back(note(on));
    return b;
  }
  for (std::size_t i = 0; i < b.invs.size(); ++i) {  // whoever writes it writes these tests first
    std::vector<std::string> cases;
    for (const auto& p : n.block->proofs) {
      if (p.ref() == n.block->gives[i].ref()) cases.push_back(p.test);
    }
    b.invs[i].text += fmt::format(" (cases: {})", base::join(cases, "; "));
  }
  return b;
}

void say_taken(project::Block& card, const Node& n, const std::function<std::string(const std::string&)>& id_of) {
  std::vector<std::string> ids;
  for (const auto& t : n.takes) {
    if (auto id = id_of(t); !id.empty()) ids.push_back(std::move(id));
  }
  auto& line = card.origin.value;
  line = line.substr(0, line.find(" takes=")) + (ids.empty() ? "" : " takes=" + base::join(ids, ","));
}

std::string plain_card(const project::Block& b) { return std::string(base::trim(project::write_block(project::without_formula(b)))); }

std::map<std::string, std::string> files_in(const project::Schema& s, const std::string& block, const Node& n, const std::string& variant, bool flat) {
  const bool page = project::is_page_project(s.project) && (!s.project.mixed_page || language_of(variant) == "javascript");
  const auto dir = base::rel_str(s.root, s.block_dir(block));
  std::map<std::string, std::string> out;
  for (const auto& [path, given] : n.files_of(variant)) {
    const bool test = path.starts_with("tests/");
    out[dir + "/" + place(s.project.dirs, path)] = !page ? given : test ? as_required_test(given, flat) : as_classic_script(given, edit::script_global(block), flat);
  }
  return out;
}

bool same_as_given(const project::Schema& s, const std::string& path, const std::string& text) {
  const auto there = base::read_file(s.root / path);
  return there && (*there == text || base::replace_all(*there, "\r\n", "\n") == text);
}

std::string untouched_variant(const project::Schema& s, const std::string& block, const Node& n) {
  for (const auto& v : n.variants()) {
    for (const bool flat : {false, true}) {
      const auto files = files_in(s, block, n, v, flat);
      if (!files.empty() && std::ranges::all_of(files, [&](const auto& f) { return same_as_given(s, f.first, f.second); })) return v;
    }
  }
  return "";
}

std::string in_the_way(const project::Schema& s, const std::string& block, const Node& n, const std::set<std::string>& had, const std::string& variant) {
  for (const auto& [path, text] : files_in(s, block, n, variant)) {
    std::error_code ec;
    if (had.contains(path) || !std::filesystem::exists(s.root / path, ec) || same_as_given(s, path, text)) continue;
    return fmt::format("{}: {} is there already and is not of the library: move it away first", block, path);
  }
  return "";
}

std::vector<project::Port> functions_of(const Node& n, const std::string& variant) {
  if (language_of(variant) == "cpp") return with_header_types(n, variant);
  auto ports = n.block->ports;
  const auto code = code_of(n, variant);
  for (auto& p : ports) {
    const auto it = std::ranges::find(code, p.name, &Definition::name);
    if (it == code.end()) continue;
    auto params = it->params;
    for (std::size_t i = 0; i < params.size(); ++i) {
      if (!params[i].starts_with('{')) continue;  // options by name: a word on the card
      const std::string name = i < p.params.size() ? p.params[i] : "options";
      params[i] = name + (params[i].ends_with('?') ? "?" : "");
    }
    p.params = std::move(params);
  }
  return ports;
}

std::string made_with(const Node& n, const std::string& variant) {
  if (language_of(variant) == "cpp") return "";
  const auto code = code_of(n, variant);
  const auto maker = std::ranges::find_if(code, [](const Definition& d) { return d.name == "constructor" || d.name == "__init__" || d.name == "init"; });
  return maker == code.end() || maker->owner.empty() ? "" : fmt::format("{}({})", maker->owner, base::join(maker->params, ", "));
}

std::string variant_for(const project::Project& p, const Node& n, std::string_view language, const std::vector<std::string>& bases) {
  std::vector<std::string> languages;
  if (!language.empty()) languages.emplace_back(language);
  else for (const auto* l : project::project_languages(p)) languages.push_back(l->id);
  const auto has = n.variants();
  for (const auto& b : bases) {
    for (const auto& l : languages) {
      if (const auto on = fmt::format("{}.{}", l, b); std::ranges::contains(has, on)) return on;
    }
  }
  for (const auto& l : languages) {
    if (const auto first = std::ranges::find(has, l, language_of); first != has.end()) return *first;
  }
  return "";
}

namespace {

// The line of a module without `export`; what it shows is added to the names.
std::string not_exported(const std::string& line, std::vector<std::string>& names) {
  static const std::regex kExport(R"(^(\s*)export (async function|function|class|const|let) ([A-Za-z_$][A-Za-z0-9_$]*))");
  std::smatch m;
  if (!std::regex_search(line, m, kExport)) return line;
  names.push_back(m[3]);
  return m[1].str() + line.substr(static_cast<std::size_t>(m.length(1)) + std::string_view("export ").size());
}

// The lines of a text as they stand, with their indentation; `flat`: without it.
std::vector<std::string> lines_of(std::string_view text, bool flat) {
  if (flat) return base::split(text, '\n', false);
  std::vector<std::string> out;
  for (const auto& part : std::views::split(text, '\n')) {
    std::string line(part.begin(), part.end());
    if (line.ends_with('\r')) line.pop_back();
    out.push_back(std::move(line));
  }
  return out;
}

// Which lines begin within a text of several lines (`...`, or '...\ and on): what is put before them would be a part of it.
std::vector<bool> within_text(std::string_view module) {
  const auto code = analysis::code_parts(*project::language_by_id("javascript"), module).code;  // what stands in a text is blank there, its quotes stay
  std::vector<bool> out{false};
  char open = 0;
  for (std::size_t i = 0; i < code.size(); ++i) {
    const char c = code[i];
    if (c == '\n') {
      const auto end = i > 0 && module[i - 1] == '\r' ? i - 1 : i;
      if (open != '`' && (end == 0 || module[end - 1] != '\\')) open = 0;
      out.push_back(open != 0);
    } else if (open == 0 && (c == '`' || c == '"' || (c == '\'' && (i == 0 || (std::isalnum(static_cast<unsigned char>(code[i - 1])) == 0 && code[i - 1] != '_'))))) {
      open = c;
    } else if (c == open) {
      open = 0;
    }
  }
  if (open != 0) out.assign(out.size(), false);  // a text nobody closes: the code was read wrongly, and a script that shows nothing is worse
  return out;
}

std::string fields_of(const std::vector<std::string>& names) {
  std::string out;
  for (const auto& n : names) out += (out.empty() ? "" : ", ") + n + ": " + n;
  return "{ " + out + " }";
}

}  // namespace

std::string as_classic_script(std::string_view module, std::string_view global, bool flat) {
  std::string head, body;
  std::vector<std::string> names;
  bool above = true;  // the comment a file begins with
  const auto lines = lines_of(module, flat);
  const auto within = flat ? std::vector<bool>(lines.size(), false) : within_text(module);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    above = above && lines[i].starts_with("//");
    const auto text = within[i] ? lines[i] : not_exported(lines[i], names);
    if (above) head += text + "\n";
    else body += (text.empty() || within[i] ? "" : "  ") + text + "\n";
  }
  while (body.ends_with("\n\n")) body.pop_back();
  return fmt::format("{}var {} = (function () {{\n{}\n  return {};\n}})();\n\nif (typeof module !== \"undefined\") module.exports = {};\n", head, global,
                     body.starts_with("\n") ? body.substr(1) : body, fields_of(names), global);
}

std::string as_required_test(std::string_view module, bool flat) {
  static const std::regex kImport(R"(^(\s*)import (.+) from ('[^']+');\s*$)");
  std::string out;
  std::vector<std::string> names;
  const auto lines = lines_of(module, flat);
  const auto within = flat ? std::vector<bool>(lines.size(), false) : within_text(module);
  for (std::size_t i = 0; i < lines.size(); ++i) {
    out += (within[i] ? lines[i] : std::regex_replace(not_exported(lines[i], names), kImport, "$1const $2 = require($3);")) + "\n";
  }
  out.pop_back();  // the text ends with one, the split gave an empty line for it
  return names.empty() ? out : out + "\nmodule.exports = " + fields_of(names) + ";\n";
}

std::optional<std::string> needs_node(const Node& n, std::string_view variant) {
  static const std::regex kNode("from '(node:[a-z_/]+)'");
  for (const auto& [path, text] : n.files_of(variant)) {
    std::smatch m;
    if (!path.starts_with("tests/") && std::regex_search(text, m, kNode)) return m[1];
  }
  for (const auto& l : n.libs) {  // a script of a page is handed nothing by a package either
    if (l.variant == variant) return l.name;
  }
  return std::nullopt;
}

}  // namespace kk::shop
