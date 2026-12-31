#include "border.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/signature.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/cut.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"

namespace kk::edit {

namespace fs = std::filesystem;
using analysis::DefFact;

namespace {

std::string language(const std::string& path) {
  const auto* l = project::language_of(path);
  if (l == nullptr) return {};
  return l->id == "typescript" ? "javascript" : l->id == "objc" ? "cpp" : l->id;
}

std::string scope_part(std::string_view name) {  // "Ring" of "Ring::push" and "a::Ring.push"
  const auto cut = name.find_last_of(".:");
  if (cut == std::string_view::npos) return {};
  name = name.substr(0, cut);
  if (name.ends_with(':')) name.remove_suffix(1);
  return last_part(name);
}

bool is_member(const DefFact& d) { return d.name.find_first_of(".:") != std::string::npos && !d.name.starts_with("operator"); }
// A class is called where making one is a call; what a macro stands for is read from its text.
bool can_be_called(const Names::Place& p) { return p.def->kind == "function" || (p.def->kind == "type" && language(p.file) != "cpp"); }

}  // namespace

std::string last_part(std::string_view name) {
  if (const auto op = name.find("operator"); op != std::string_view::npos && (op == 0 || name[op - 1] == ':')) return std::string(name.substr(op));
  const auto cut = name.find_last_of(".:");
  return std::string(cut == std::string_view::npos ? name : name.substr(cut + 1));
}

namespace {

// "cache = {}", "limit: int = 3", "export let count = 0" at the beginning of a line of a module: cache, limit, count. The facts of these
// languages have functions and classes alone.
std::string module_variable(std::string_view line, bool python) {
  const auto word = [&] {
    std::size_t end = 0;
    while (end < line.size() && (std::isalnum(static_cast<unsigned char>(line[end])) != 0 || line[end] == '_' || line[end] == '$')) ++end;
    const auto w = line.substr(0, end);
    line.remove_prefix(end);
    while (line.starts_with(' ')) line.remove_prefix(1);
    return w;
  };
  auto name = word();
  if (!python) {
    if (name == "export") name = word();
    return name == "let" || name == "const" || name == "var" ? std::string(word()) : std::string();
  }
  if (line.starts_with(':')) line.remove_prefix(std::min(line.find('='), line.size()));
  return line.starts_with('=') && !line.starts_with("==") ? std::string(name) : std::string();
}

// "exports.total = function (items) {", "module.exports.total = (a) => a": total. The facts have no definition of it.
std::string given_function(std::string_view line) {
  if (line.starts_with("module.")) line.remove_prefix(7);
  if (!line.starts_with("exports.")) return {};
  line.remove_prefix(8);
  const auto eq = line.find('=');
  if (eq == std::string_view::npos) return {};
  const auto name = std::string(base::trim(line.substr(0, eq)));
  auto value = base::trim(line.substr(eq + 1));
  if (value.starts_with("async")) value = base::trim(value.substr(5));
  const bool function = value.starts_with("function") || (value.find("=>") != std::string_view::npos && !value.starts_with("{") && !value.starts_with("["));
  return function && name.find_first_of(".[") == std::string::npos ? name : std::string();
}

// Of a function without a definition in the facts: "exports.total = (a, b) => a".
std::vector<std::string> given_params(std::string_view line) {
  if (given_function(line).empty()) return {};
  const auto open = line.find('(', line.find('='));
  const auto close = line.find(')', open == std::string_view::npos ? 0 : open);
  if (open == std::string_view::npos || close == std::string_view::npos) return {};
  return std::vector<std::string>(base::split(line.substr(open + 1, close - open - 1), ',').size(), "any");
}

bool of_word(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$'; }

// Where `word` stands as a word of its own, from `from` on.
std::size_t find_word(std::string_view code, std::string_view word, std::size_t from) {
  for (auto at = code.find(word, from); at != std::string_view::npos; at = code.find(word, at + 1)) {
    if ((at == 0 || !of_word(code[at - 1])) && (at + word.size() >= code.size() || !of_word(code[at + word.size()]))) return at;
  }
  return std::string_view::npos;
}

}  // namespace

Names::Names(const analysis::IndexFacts& facts, const std::vector<analysis::ResolvedRef>& refs, const std::map<std::string, std::string>& text) : facts_(facts), text_(text), brought_(brought(text)) {
  for (const auto& r : refs) {
    if (!r.to_file.empty() && r.to_file != r.from_file) includes_[r.from_file].insert(r.to_file);
  }
  for (const auto& [file, b] : brought_) {
    for (const auto* names : {&b.names, &b.exports}) {
      for (const auto& [_, n] : *names) {
        if (n.file != file) includes_[file].insert(n.file);
      }
    }
    includes_[file].insert(b.all.begin(), b.all.end());
  }
  for (const auto& [file, f] : facts.facts) {
    for (const auto& d : f.defs) {
      by_name_[last_part(d.name)].push_back({file, &d});
      for (const auto& a : d.also) by_name_[a].push_back({file, &d});
    }
    const auto lang = language(file);
    const auto t = text.find(file);
    if (t == text.end() || (lang != "python" && lang != "javascript")) continue;
    std::set<std::string> had;
    int n = 0;
    for (const auto& line : base::split(t->second, '\n', false)) {
      ++n;
      auto name = module_variable(line, lang == "python");
      const bool variable = !name.empty();
      if (!variable && lang == "javascript") name = given_function(line);
      if (name.empty() || std::ranges::any_of(f.defs, [&](const DefFact& d) { return n >= d.from && n <= d.to; }) || !had.insert(name).second) continue;
      variables_.push_back(DefFact{.name = name, .kind = variable ? "data" : "function", .from = n, .to = n, .hash = {}});
      by_name_[name].push_back({file, &variables_.back()});
    }
  }
}

const std::set<std::string>& Names::included(const std::string& file) const {
  static const std::set<std::string> kNone;
  const auto it = includes_.find(file);
  return it == includes_.end() ? kNone : it->second;
}

std::map<std::string, std::string> Names::modules(const std::string& file) const {
  std::map<std::string, std::string> out;
  if (const auto it = brought_.find(file); it != brought_.end()) {
    for (const auto& [name, n] : it->second.names) {
      if (n.name.empty()) out.emplace(name, n.file);
    }
  }
  return out;
}

Names::Place Names::exported(const std::string& module, const std::string& name, int deep) const {
  if (const auto it = by_name_.find(name); it != by_name_.end()) {
    for (const auto& p : it->second) {
      if (p.file == module && !is_member(*p.def)) return p;
    }
  }
  const auto b = brought_.find(module);
  if (b == brought_.end() || deep > 8) return {};  // two files may hand each other on
  for (const auto* names : {&b->second.exports, &b->second.names}) {
    const auto n = names->find(name);
    if (n == names->end() || n->second.name.empty() || (n->second.file == module && n->second.name == name)) continue;
    if (const auto p = exported(n->second.file, n->second.name, deep + 1)) return p;
  }
  for (const auto& from : b->second.all) {
    if (const auto p = exported(from, name, deep + 1)) return p;
  }
  return {};
}

Names::Place Names::imported(const std::string& file, const std::string& name) const {
  const auto b = brought_.find(file);
  if (b == brought_.end()) return {};
  const auto n = b->second.names.find(name);
  if (n == b->second.names.end()) return {};
  if (n->second.name.empty() && !n->second.called) return {};
  return exported(n->second.file, n->second.name.empty() ? "default" : n->second.name);
}

// "back_" and "p" of back_.push(1), this->back_.push(2), p[i]->push(3): the facts of C++ keep only the method.
const std::set<std::string>& Names::objects(const std::string& file, const std::string& method) const {
  auto [it, fresh] = objects_.try_emplace(file + "\n" + method);
  const auto t = text_.find(file);
  if (!fresh || t == text_.end()) return it->second;
  const std::string_view code = t->second;
  for (auto at = find_word(code, method, 0); at != std::string_view::npos; at = find_word(code, method, at + 1)) {
    if (at + method.size() >= code.size() || code[at + method.size()] != '(') continue;
    auto end = at;
    if (end > 0 && code[end - 1] == '.') end -= 1;
    else if (end > 1 && code.substr(end - 2, 2) == "->") end -= 2;
    else continue;
    if (end > 0 && code[end - 1] == ']') {
      const auto open = code.rfind('[', end - 1);
      if (open == std::string_view::npos) continue;
      end = open;
    }
    auto from = end;
    while (from > 0 && of_word(code[from - 1])) --from;
    if (from < end) it->second.emplace(code.substr(from, end - from));
  }
  return it->second;
}

// "Ring r", "std::unique_ptr<Ring> r", "auto r = std::make_unique<Ring>(3)" in the file or in one it includes.
bool Names::declared(const std::string& file, const std::string& object, const std::string& type) const {
  auto [it, fresh] = declared_.try_emplace(file + "\n" + object + "\n" + type, false);
  if (!fresh) return it->second;
  auto files = included(file);
  files.insert(file);
  for (const auto& f : files) {
    const auto t = text_.find(f);
    if (t == text_.end()) continue;
    const std::string_view code = t->second;
    for (auto at = find_word(code, type, 0); at != std::string_view::npos; at = find_word(code, type, at + 1)) {
      const auto end = std::min(code.find('\n', at), code.size());
      const auto begin = at == 0 ? 0 : code.rfind('\n', at) + 1;
      const auto behind = code.substr(at + type.size(), end - at - type.size());
      const auto name = find_word(behind, object, 0);
      if (name != std::string_view::npos && behind.substr(0, name).find_first_of(",;(){}=") == std::string_view::npos) return it->second = true;
      const auto before = code.substr(begin, at - begin);
      const auto made = find_word(before, object, 0);
      if (made != std::string_view::npos && base::trim(before.substr(made + object.size())).starts_with('=')) return it->second = true;
    }
  }
  return false;
}

const std::map<std::string, int>& Names::reached(const std::string& file) const {
  auto [it, fresh] = reached_.try_emplace(file);
  if (!fresh) return it->second;
  auto& out = it->second;
  std::deque<std::string> open{file};
  out[file] = 0;
  while (!open.empty()) {
    const auto at = open.front();
    open.pop_front();
    for (const auto& to : included(at)) {
      if (out.emplace(to, out[at] + 1).second) open.push_back(to);
    }
  }
  return out;
}

Names::Place Names::pick(const std::string& file, const std::string& name, const std::vector<Place>& of) const {
  const auto& near = reached(file);
  Place best;
  int steps = 0;
  for (const auto& p : of) {
    const auto at = near.find(p.file);
    if (at != near.end() && (!best || at->second < steps)) std::tie(best, steps) = std::pair(p, at->second);
  }
  if (best) return best;
  const auto lang = language(file);
  std::vector<Place> open;
  for (const auto& p : of) {
    if (!p.def->hidden && language(p.file) == lang) open.push_back(p);
  }
  if (lang == "cpp") {
    if (open.size() == 1) return open.front();
    // Several files define it: the one beside the header that declares it here.
    const auto declared = by_name_.find(name);
    for (const auto& d : declared == by_name_.end() ? std::vector<Place>{} : declared->second) {
      if (d.def->kind != "declaration" || !near.contains(d.file)) continue;
      const auto stem = fs::path(d.file).stem();
      const auto its = std::ranges::find_if(open, [&](const Place& p) { return fs::path(p.file).stem() == stem; });
      if (its != open.end()) return *its;
    }
    return {};
  }
  // Files of a folder see each other without an import.
  static const std::set<std::string> kPackages = {"go", "java", "kotlin", "scala", "csharp", "swift"};
  if (kPackages.contains(lang)) {
    std::erase_if(open, [&](const Place& p) { return fs::path(p.file).parent_path() != fs::path(file).parent_path(); });
  } else if (lang == "python" || lang == "rust") {
    return {};
  } else if (lang == "javascript") {  // scripts of a page share their names, modules import them
    const auto imports = [&](const std::string& f) {
      const auto it = facts_.facts.find(f);
      return it != facts_.facts.end() && std::ranges::any_of(it->second.refs, [](const analysis::RefFact& r) { return r.kind == "import"; });
    };
    if (imports(file)) return {};
    std::erase_if(open, [&](const Place& p) { return imports(p.file); });
  }
  return open.size() == 1 ? open.front() : Place{};
}

Names::Place Names::called(const std::string& file, const std::string& call) const {
  const auto name = last_part(call);
  const bool dotted = call.find('.') != std::string::npos;
  const bool scoped = call.find("::") != std::string::npos;
  const auto before = scope_part(call);
  if (dotted) {
    const auto of = modules(file);
    if (const auto module = of.find(before); module != of.end()) {
      const auto p = exported(module->second, name);
      return p && can_be_called(p) ? p : Place{};
    }
  } else if (const auto p = scoped ? Place{} : imported(file, name); p && can_be_called(p)) {
    return p;
  }
  const auto it = by_name_.find(name);
  if (it == by_name_.end()) return {};
  if (dotted && before.empty() && language(file) == "cpp") {
    std::vector<Place> its;
    std::ranges::copy_if(it->second, std::back_inserter(its), [&](const Place& p) {
      return p.def->kind == "function" && is_member(*p.def) && std::ranges::any_of(objects(file, name), [&](const std::string& o) { return declared(file, o, scope_part(p.def->name)); });
    });
    if (!its.empty()) return pick(file, name, its);
  }
  if (dotted && !call.starts_with("this.") && analysis::common_call_names().contains(name)) return {};
  std::vector<Place> of;
  for (const auto& p : it->second) {
    if (!can_be_called(p)) continue;
    const bool member = is_member(*p.def);
    if (dotted) {
      // x.f(): of a class, or f of the module x; in C a pointer in a struct, which is nobody's function.
      const bool module = !member && !before.empty() && language(file) != "cpp" && fs::path(p.file).stem() == before;
      if (!member && !module) continue;
    } else if (scoped) {
      if (member ? scope_part(p.def->name) != before : false) continue;
    }
    of.push_back(p);
  }
  if (!dotted && !scoped && std::ranges::any_of(of, [](const Place& p) { return !is_member(*p.def); })) {
    std::erase_if(of, [&](const Place& p) { return is_member(*p.def) && p.file != file; });
  }
  return pick(file, name, of);
}

Names::Place Names::function(const std::string& file, const std::string& name) const {
  if (const auto p = imported(file, name); p && p.def->kind == "function") return p;
  const auto it = by_name_.find(name);
  if (it == by_name_.end()) return {};
  std::vector<Place> of;
  for (const auto& p : it->second) {
    if (p.def->kind == "function" && !is_member(*p.def)) of.push_back(p);
  }
  return pick(file, name, of);
}

Names::Place Names::variable(const std::string& file, const std::string& name) const {
  if (const auto p = imported(file, name); p && p.def->kind == "data") return p;
  const auto it = by_name_.find(name);
  if (it == by_name_.end()) return {};
  std::vector<Place> of;
  for (const auto& p : it->second) {
    if (p.def->kind == "data" && !is_member(*p.def)) of.push_back(p);
  }
  return pick(file, name, of);
}

std::vector<Names::Place> Names::all(const std::string& name) const {
  std::vector<Place> out, declared;
  const auto it = by_name_.find(last_part(name));
  if (it == by_name_.end()) return out;
  const auto same = [&](const DefFact& d) {
    return last_part(name) == name || d.name == name || d.name.ends_with("::" + name) || d.name.ends_with("." + name);
  };
  for (const auto& p : it->second) {
    if (same(*p.def)) (p.def->kind == "declaration" ? declared : out).push_back(p);
  }
  const bool functions = std::ranges::any_of(out, [](const Place& p) { return p.def->kind == "function"; });
  if (functions) std::erase_if(out, [](const Place& p) { return p.def->kind != "function"; });
  return out.empty() ? declared : out;
}

std::vector<DefFact> Names::bodies(const std::string& file) const {
  const auto it = facts_.facts.find(file);
  if (it == facts_.facts.end()) return {};
  auto out = it->second.defs;
  DefFact rest;
  for (const auto& r : it->second.refs) {
    if (r.kind != "call" || std::ranges::any_of(it->second.defs, [&](const DefFact& d) { return r.line >= d.from && r.line <= d.to; })) continue;
    const auto on = r.on == "this" ? r.on : last_part(r.on);
    rest.calls.push_back(!r.scope.empty() ? r.scope + "::" + r.target : r.on.empty() ? r.target : (on == "?" ? "" : on) + "." + r.target);
  }
  if (!rest.calls.empty()) out.push_back(std::move(rest));
  return out;
}

project::Port port_of(const analysis::IndexFacts& facts, const Names::Place& at) {
  project::Port port;
  port.dir = project::PortDir::Fn;
  const auto name = last_part(at.def->name);
  port.name = base::to_ident(name);
  const analysis::SymbolFact* found = nullptr;
  const auto look = [&](const std::string& file) {
    const auto it = facts.facts.find(file);
    if (it == facts.facts.end()) return;
    for (const auto& s : it->second.symbols) {
      if (s.name != name || (s.kind != "function" && s.kind != "method" && s.kind != "command")) continue;
      const bool here = file == at.file && s.line >= at.def->from && s.line <= at.def->to;
      if (found == nullptr || (found->signature.empty() && !s.signature.empty()) || (here && !s.signature.empty())) found = &s;
    }
  };
  look(at.file);
  if (found == nullptr || found->signature.empty()) {
    for (const auto& f : facts.files) {
      if (f.role == "api" && f.path != at.file) look(f.path);
    }
  }
  if (found == nullptr) return port;
  const auto type_ok = [](const std::string& t) { return !t.empty() && (std::isalpha(static_cast<unsigned char>(t[0])) != 0 || t[0] == '_' || t[0] == ':'); };
  const auto sig = analysis::decode_signature(found->signature);
  for (const auto& [type, arg] : sig.params) {
    const auto t = analysis::card_type(type);
    if (base::contains(t, "(")) port.params.push_back("any");  // int (*)(int)
    else port.params.push_back(type_ok(t) ? t : arg.empty() ? "arg" : arg);
  }
  if (found->signature.empty()) port.params.assign(static_cast<std::size_t>(std::max(found->params, 0)), "any");
  if (const auto ret = analysis::card_type(sig.ret); type_ok(ret) && ret != "void") port.ret = ret;
  return port;
}

namespace {

// One border while it is read: what is found is kept by where it lies, so that a hundred calls are one line.
struct Reader {
  const Names& names;
  const std::set<std::string>& piece;
  const std::map<std::string, std::string>& text;
  std::map<std::string, std::string> block_of = {};

  struct Uses {
    std::set<std::string> inside, outside;
    bool writes_in = false, writes_out = false;
    std::string owner;
  };
  std::map<std::pair<std::string, int>, Crossing> in = {}, out = {};
  std::map<std::pair<std::string, std::string>, Uses> shared = {};  // (kind, name; a variable with its file)

  [[nodiscard]] std::string first_line(const Names::Place& p) const {
    const auto it = text.find(p.file);
    if (it == text.end()) return {};
    const auto lines = base::split(it->second, '\n', false);
    const auto n = static_cast<std::size_t>(std::max(p.def->from, 1)) - 1;
    return n < lines.size() ? std::string(base::trim(lines[n])) : std::string();
  }

  [[nodiscard]] bool is_const(const Names::Place& v) const {
    const auto it = text.find(v.file);
    if (it == text.end()) return false;
    const auto lines = base::split(it->second, '\n', false);
    std::string code;
    for (int n = v.def->from; n <= v.def->to && n <= static_cast<int>(lines.size()); ++n) code += lines[static_cast<std::size_t>(n - 1)] + "\n";
    code = code.substr(0, code.find('='));
    if (language(v.file) == "cpp") return base::contains(code, "const ") && !base::contains(code, "*");
    return std::ranges::none_of(v.def->name, [](char c) { return c >= 'a' && c <= 'z'; });  // LIMIT
  }

  void crosses(const std::string& file, const Names::Place& to) {
    const bool from_piece = piece.contains(file);
    if (from_piece == piece.contains(to.file)) return;
    auto& c = (from_piece ? out : in)[{to.file, to.def->from}];
    if (c.name.empty()) {
      c.name = to.def->name;
      c.signature = last_part(to.def->name);
      if (to.def->kind == "function") {
        auto port = port_of(names.facts(), to);
        if (port.params.empty()) port.params = given_params(first_line(to));
        c.port = port;
        port.name = c.signature;  // as the code has it, a card writes it small
        c.signature = port.signature();
      }
      c.file = to.file;
      c.line = to.def->from;
      c.block = block_of[to.file];
    }
    if (!std::ranges::contains(c.from, file)) c.from.push_back(file);
  }

  // Whether the code of `d` gives `name` away in a call of `to`: each(items, name).
  [[nodiscard]] bool handed(const std::vector<std::string>& lines, const DefFact& d, const std::string& to, const std::string& name) const {
    std::string code;
    for (int n = std::max(d.from, 1); n <= d.to && n <= static_cast<int>(lines.size()); ++n) code += lines[static_cast<std::size_t>(n - 1)] + "\n";
    const auto word_char = [&](std::size_t i) { return i < code.size() && (std::isalnum(static_cast<unsigned char>(code[i])) != 0 || code[i] == '_'); };
    const auto find_word = [&](const std::string& w, std::size_t from, std::size_t until) {
      for (auto at = code.find(w, from); at < until; at = code.find(w, at + 1)) {
        if ((at == 0 || !word_char(at - 1)) && !word_char(at + w.size())) return at;
      }
      return std::string::npos;
    };
    for (auto at = find_word(to, 0, code.size()); at != std::string::npos; at = find_word(to, at + 1, code.size())) {
      const auto open = code.find_first_not_of(" \t\n", at + to.size());
      if (open == std::string::npos || code[open] != '(') continue;
      auto end = open;
      for (int depth = 0; end < code.size(); ++end) {
        if (code[end] == '(') ++depth;
        if (code[end] == ')' && --depth == 0) break;
      }
      for (auto arg = find_word(name, open, end); arg != std::string::npos; arg = find_word(name, arg + 1, end)) {
        const auto next = code.find_first_not_of(" \t\n", arg + name.size());
        if (next == std::string::npos || code[next] != '(') return true;
      }
    }
    return false;
  }

  void read(const std::string& file, bool test) {
    const bool mine = piece.contains(file);
    const auto content = text.find(file);
    const auto lines = content == text.end() ? std::vector<std::string>{} : base::split(content->second, '\n', false);
    for (const auto& d : names.bodies(file)) {
      const auto who = d.name.empty() ? fs::path(file).filename().string() : last_part(d.name);
      std::set<std::string> across;  // what it calls on the other side
      for (const auto& call : d.calls) {
        const auto to = names.called(file, call);
        if (!to) continue;
        crosses(file, to);
        if (to.def->kind == "function" && mine != piece.contains(to.file)) across.insert(last_part(to.def->name));
      }
      if (test) continue;  // what a test sets is its own business
      auto touched = d.uses;
      for (const auto& w : d.writes) {
        if (!std::ranges::contains(touched, w)) touched.push_back(w);
      }
      for (const auto& u : touched) {
        if (const auto f = names.function(file, u); f && !std::ranges::contains(d.calls, u) && !std::ranges::contains(d.writes, u)) {
          const bool its = piece.contains(f.file);
          if (d.kind == "macro") {  // another word for a call of it
            crosses(file, f);
            continue;
          }
          // Named on the other side, or handed to what is called there.
          std::set<std::string> by{who};
          if (its == mine) {
            by = across;
            std::erase_if(by, [&](const std::string& to) { return !handed(lines, d, to, u); });
          }
          if (by.empty()) continue;
          auto& s = shared[{"callback", last_part(f.def->name)}];
          (its ? s.inside : s.outside).insert(last_part(f.def->name));
          (its ? s.outside : s.inside).insert(by.begin(), by.end());
        } else if (const auto v = names.variable(file, u); v) {
          const bool writes = std::ranges::contains(d.writes, u);
          // `extern int g;` and `int g = 1;` are one variable; two static ones, and those of two modules, are two.
          auto& s = shared[{"variable", v.def->hidden || language(v.file) != "cpp" ? u + "\n" + v.file : u}];
          (mine ? s.inside : s.outside).insert(who + (writes ? " writes" : ""));
          (mine ? s.writes_in : s.writes_out) |= writes;
          if (s.owner.empty()) s.owner = v.file;
        }
      }
      for (const auto& flow : d.flows) {
        const auto cut = flow.find(':');
        auto& s = shared[{flow.substr(0, cut), flow.substr(cut + 1)}];
        (mine ? s.inside : s.outside).insert(who);
      }
    }
    if (!test) of_modules(file, lines);
  }

  // `state.level = 2`, `state.seen.add(x)`: the variables of a module, by the name of the module.
  void of_modules(const std::string& file, const std::vector<std::string>& lines) {
    static const std::set<std::string, std::less<>> kChange = {"append", "add", "clear", "delete", "extend", "insert", "pop", "push", "remove", "set", "shift", "splice", "unshift", "update"};
    const bool mine = piece.contains(file);
    const auto it = names.facts().facts.find(file);
    for (const auto& [name, module] : names.modules(file)) {
      for (std::size_t n = 0; n < lines.size(); ++n) {
        const std::string_view line = lines[n];
        for (auto at = find_word(line, name, 0); at != std::string_view::npos; at = find_word(line, name, at + 1)) {
          auto rest = line.substr(at + name.size());
          if (!rest.starts_with('.') || (at > 0 && line[at - 1] == '.')) continue;
          std::size_t end = 1;
          while (end < rest.size() && of_word(rest[end])) ++end;
          const auto what = std::string(rest.substr(1, end - 1));
          const auto v = names.exported(module, what);
          if (!v || v.def->kind != "data") continue;
          rest = base::trim(rest.substr(end));
          while (rest.starts_with('[') && rest.find(']') != std::string_view::npos) rest = base::trim(rest.substr(rest.find(']') + 1));
          const auto method = rest.starts_with('.') ? std::string(rest.substr(1, rest.find_first_of("( ") - 1)) : std::string();
          const auto sign = rest.find_first_not_of("+-*/%|&^?<>");
          const bool writes = kChange.contains(method) || rest.starts_with("++") || rest.starts_with("--") ||
                              (sign < 4 && rest[sign] == '=' && !rest.substr(sign).starts_with("==") && !rest.substr(sign).starts_with("=>") && !(sign == 1 && (rest[0] == '<' || rest[0] == '>')));
          auto who = fs::path(file).filename().string();
          if (it != names.facts().facts.end()) {
            for (const auto& d : it->second.defs) {
              if (static_cast<int>(n) + 1 >= d.from && static_cast<int>(n) + 1 <= d.to) who = last_part(d.name);
            }
          }
          auto& s = shared[{"variable", what + "\n" + v.file}];
          (mine ? s.inside : s.outside).insert(who + (writes ? " writes" : ""));
          (mine ? s.writes_in : s.writes_out) |= writes;
          s.owner = v.file;
        }
      }
    }
  }

  // Files that bring the piece in and of which nothing was found, with the types of the piece they name.
  [[nodiscard]] std::vector<std::string> unclear() const {
    std::set<std::string> told;
    for (const auto& [_, c] : this->in) told.insert(c.from.begin(), c.from.end());
    std::set<std::string> types;
    for (const auto& f : piece) {
      const auto it = names.facts().facts.find(f);
      if (it == names.facts().facts.end()) continue;
      for (const auto& d : it->second.defs) {
        if (d.kind == "type" && !d.name.empty()) types.insert(last_part(d.name));
      }
    }
    std::vector<std::string> found;
    for (const auto& f : names.facts().files) {
      const auto& path = f.path;
      if (f.role == "test" || f.role == "mock" || piece.contains(path) || told.contains(path)) continue;
      if (std::ranges::none_of(names.included(path), [&](const std::string& to) { return piece.contains(to); })) continue;
      std::set<std::string> named;
      const auto it = names.facts().facts.find(path);
      if (it != names.facts().facts.end()) {
        for (const auto& d : it->second.defs) {
          std::ranges::copy_if(d.uses, std::inserter(named, named.end()), [&](const std::string& u) { return types.contains(u); });
        }
      }
      found.push_back(path + (named.empty() ? "" : " (" + base::join({named.begin(), named.end()}, ", ") + ")"));
    }
    return found;
  }
};

}  // namespace

Border border_of(const Names& names, const std::set<std::string>& piece, const std::map<std::string, std::string>& text) {
  Reader r{names, piece, text};
  for (const auto& f : names.facts().files) r.block_of[f.path] = f.block;
  for (const auto& f : names.facts().files) {
    r.read(f.path, f.role == "test" || f.role == "mock");
  }
  Border b;
  b.unclear = r.unclear();
  for (auto [from, to] : {std::pair(&r.in, &b.in), std::pair(&r.out, &b.out)}) {
    for (auto& [_, c] : *from) {
      std::ranges::sort(c.from);
      to->push_back(std::move(c));
    }
    std::ranges::stable_sort(*to, {}, [](const Crossing& c) { return std::tie(c.block, c.signature); });
  }
  for (auto& [key, u] : r.shared) {
    if (u.inside.empty() || u.outside.empty()) continue;
    Shared s{key.first, key.second.substr(0, key.second.find('\n')), {u.inside.begin(), u.inside.end()}, {u.outside.begin(), u.outside.end()}, u.writes_in && u.writes_out, {}};
    if (s.kind == "variable") {
      Names::Place owner;
      for (const auto& p : names.all(s.name)) {
        if (p.def->kind != "data" || (key.second != s.name ? p.file != u.owner : p.def->hidden)) continue;
        if (!owner || !r.first_line(p).starts_with("extern")) owner = p;  // the file that defines it, not a header that only names it
      }
      if (!owner || (!u.writes_in && !u.writes_out && r.is_const(owner))) continue;
      s.owner = owner.file;
    }
    b.shared.push_back(std::move(s));
  }
  return b;
}

}  // namespace kk::edit
