#include "kk/analysis/units.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

namespace fs = std::filesystem;

namespace {

// "Ring::Slot::take" → {"Ring::Slot", "take"}; the separator is "::", or "." where a language writes that.
std::pair<std::string_view, std::string_view> cut_last(std::string_view name) {
  constexpr std::string_view kOperator = "operator";  // operator. is no separator, operator_table is a name like any other
  for (auto op = name.find(kOperator); op != std::string_view::npos; op = name.find(kOperator, op + 1)) {
    const auto behind = name.substr(op + kOperator.size());
    if ((op != 0 && name[op - 1] != ':') || (!behind.empty() && (std::isalnum(static_cast<unsigned char>(behind[0])) != 0 || behind[0] == '_'))) continue;
    return op < 2 ? std::pair(std::string_view(), name) : std::pair(name.substr(0, op - 2), name.substr(op));
  }
  if (const auto at = name.rfind("::"); at != std::string_view::npos) return {name.substr(0, at), name.substr(at + 2)};
  if (const auto at = name.rfind('.'); at != std::string_view::npos && at > 0 && !name.ends_with('.')) return {name.substr(0, at), name.substr(at + 1)};
  return {std::string_view(), name};
}

// Methods every container, string and stream has: `x.find()` says nothing about whose it is.
bool common_method(std::string_view name) {
  static const std::set<std::string_view> kNames = {
      "size",   "empty",  "begin",  "end",    "find",   "push_back", "insert", "erase",  "clear",  "at",     "str",    "get",    "data",   "count",  "contains", "front",
      "back",   "substr", "append", "reset",  "value",  "c_str",     "load",   "store",  "lock",   "unlock", "open",   "close",  "read",   "write",  "name",     "path",
      "join",   "run",    "push",   "pop",    "add",    "remove",    "set",    "next",   "first",  "second", "string", "text",   "error",  "swap",   "resize",   "reserve",
      "emplace", "emplace_back", "rbegin", "rend", "length", "keys", "values", "items", "update", "map", "filter", "forEach", "split", "strip", "trim", "format", "start", "stop",
      "release", "wait", "notify", "exists", "copy", "move", "sort", "reverse", "index", "extend", "toString", "equals", "hash", "send", "recv", "flush"};
  return kNames.contains(name);
}

struct Def {
  const CodeFile* file = nullptr;
  const DefFact* fact = nullptr;
  bool header = false;
};

// Where a unit names what: one line per name a definition calls or uses.
struct Builder {
  const project::Schema& schema;
  const IndexFacts& facts;
  UnitGraph g;
  std::vector<std::vector<Def>> defs;                                 // by unit
  std::unordered_map<std::string, std::vector<std::size_t>> by_name;  // "block\x1fname" → units; the last part of a name too, and what means a unit
  std::unordered_map<std::string, std::vector<std::size_t>> by_full;  // "block\x1fRing::pop" → units (two with a file before the name)
  std::unordered_map<std::string, std::set<std::string>> owners;      // such a name, whole or its last part → the blocks that have it
  std::unordered_map<std::string, std::set<std::string>> in_file;     // "block\x1fstem of a file" → its paths
  std::map<std::string, std::set<std::string>> spaces;                // block → the namespaces of what it shows
  std::map<std::string, std::set<std::string>> within;                // block → the namespaces of all it has
  std::map<std::string, std::vector<std::string>> allowed;

  static std::string key(std::string_view block, std::string_view name) { return std::string(block) + '\x1f' + std::string(name); }

  void collect() {
    std::map<std::string, std::map<std::string, std::vector<Def>>> blocks;
    std::map<std::string, std::vector<const CodeFile*>> files;
    for (const auto& f : facts.files) {
      if (f.block.empty() || f.role == "test" || f.role == "mock") continue;
      const auto* b = schema.find(f.block);
      const auto it = facts.facts.find(f.path);
      if (b == nullptr || !b->has_code() || it == facts.facts.end()) continue;
      files[f.block].push_back(&f);
      in_file[key(f.block, fs::path(f.path).stem().string())].insert(f.path);
      const bool header = f.role == "api" || project::is_interface_file(f.path);
      for (const auto& d : it->second.defs) blocks[f.block][d.name].push_back({&f, &d, header});
      for (const auto& s : it->second.symbols) {
        for (const auto& part : base::split(s.scope, ':')) {
          within[f.block].insert(part);
          if (header) spaces[f.block].insert(part);
        }
      }
    }
    for (const auto& [id, of] : files) {
      std::map<std::string, int> same;  // files of one name in two folders
      for (const auto* f : of) ++same[fs::path(f->path).filename().string()];
      const auto dir = schema.find(id)->dir + "/";
      auto short_name = [&](const std::string& path) {
        auto name = fs::path(path).filename().string();
        return same[name] > 1 && path.starts_with(dir) ? path.substr(dir.size()) : name;
      };
      const auto first = g.units.size();
      add_named(id, blocks[id], short_name);
      for (const auto* f : of) add_rest(*f, short_name(f->path));
      sort_block(first);
    }
  }

  // One unit a name; a name with a body in two files and no declaration they share is a unit in each.
  void add_named(const std::string& block, const std::map<std::string, std::vector<Def>>& names, const auto& short_name) {
    std::vector<std::pair<std::string, std::vector<Def>>> loose;  // methods only declared
    for (const auto& [name, all] : names) {
      std::set<std::string> with_body;
      bool shared = false;
      for (const auto& d : all) {
        if (d.fact->kind != "declaration") with_body.insert(d.file->path);
        shared = shared || d.header;
      }
      if (with_body.empty()) {
        const auto owner = cut_last(name).first;
        const auto it = owner.empty() ? names.end() : names.find(std::string(owner));
        if (it != names.end()) {
          loose.emplace_back(owner, all);
          continue;
        }
      }
      if (with_body.size() < 2 || shared) {
        add(block, name, all);
        continue;
      }
      std::map<std::string, std::vector<Def>> parts;
      for (const auto& d : all) parts[d.file->path].push_back(d);
      for (const auto& [path, of] : parts) add(block, short_name(path) + ":" + name, of);
    }
    for (auto& [owner, of] : loose) {  // what a class only promises is a part of the class
      for (std::size_t i = g.units.size(); i-- > 0 && g.units[i].block == block;) {
        if (g.units[i].plain() != owner) continue;
        if (std::ranges::any_of(defs[i], [&](const Def& d) { return d.file == of.front().file; })) {
          defs[i].insert(defs[i].end(), of.begin(), of.end());
          break;
        }
      }
    }
  }

  void add(const std::string& block, const std::string& name, std::vector<Def> of) {
    Unit u;
    u.block = block;
    u.name = name;
    g.units.push_back(std::move(u));
    defs.push_back(std::move(of));
  }

  void add_rest(const CodeFile& f, const std::string& name) {
    const auto& fact = facts.facts.at(f.path);
    if (fact.rest.empty()) return;
    Unit u;
    u.block = f.block;
    u.name = name;
    u.kind = "file";
    u.hash = fact.rest;
    u.at.push_back({f.path, 1, f.lines, false});
    u.lines = fact.defs.empty() ? f.lines : 0;
    g.units.push_back(std::move(u));
    defs.emplace_back();
  }

  void sort_block(std::size_t first) {
    for (auto i = first; i < g.units.size(); ++i) finish(i);
    std::vector<std::size_t> order(g.units.size() - first);
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = first + i;
    std::ranges::sort(order, [&](std::size_t a, std::size_t b) { return std::tie(g.units[a].name, g.units[a].kind) < std::tie(g.units[b].name, g.units[b].kind); });
    std::vector<Unit> units;
    std::vector<std::vector<Def>> of;
    for (const auto i : order) {
      units.push_back(std::move(g.units[i]));
      of.push_back(std::move(defs[i]));
    }
    std::ranges::move(units, g.units.begin() + static_cast<std::ptrdiff_t>(first));
    std::ranges::move(of, defs.begin() + static_cast<std::ptrdiff_t>(first));
  }

  // The lines of a definition without those of the definitions written inside it.
  [[nodiscard]] int own_lines(const CodeFile& f, const DefFact& d) const {
    int lines = d.to - d.from + 1;
    int seen = d.from - 1;  // `defs` goes by the first line
    for (const auto& x : facts.facts.at(f.path).defs) {
      if (x.to <= seen || x.from <= d.from || x.to >= d.to) continue;
      lines -= x.to - std::max(x.from - 1, seen);
      seen = x.to;
    }
    return lines;
  }

  void finish(std::size_t i) {
    auto& u = g.units[i];
    if (u.kind == "file") return;
    std::vector<std::string> hashes;
    std::set<std::string> flows;
    const auto name = u.plain();
    const bool has_body = std::ranges::any_of(defs[i], [](const Def& d) { return d.fact->kind != "declaration"; });
    for (const auto& d : defs[i]) {
      const bool prototype = d.fact->kind == "declaration";
      // A forward declaration in a source file says nothing the body does not say; one in a header may (a default value).
      if (!prototype || !has_body || d.header) hashes.push_back(d.fact->kind + ":" + d.fact->hash);
      flows.insert(d.fact->flows.begin(), d.fact->flows.end());
      u.at.push_back({d.file->path, d.fact->from, d.fact->to, prototype});
      if (!prototype && d.fact->name == name) {
        if (u.kind.empty()) u.kind = d.fact->kind;
        u.lines += own_lines(*d.file, *d.fact);
      }
      u.exported = u.exported || d.header || shown(*d.file, *d.fact);
    }
    if (u.kind.empty()) u.kind = "function";
    if (u.lines == 0 && !u.at.empty()) u.lines = u.at.front().to - u.at.front().from + 1;
    std::ranges::sort(hashes);
    hashes.erase(std::ranges::unique(hashes).begin(), hashes.end());
    u.hash = base::xxh3_hex(base::join(hashes, "\n"));
    u.flows.assign(flows.begin(), flows.end());
    std::ranges::sort(u.at, [](const CodeSpan& a, const CodeSpan& b) { return std::tie(a.prototype, a.path, a.from) < std::tie(b.prototype, b.path, b.from); });
  }

  // A language without headers says itself what other files see.
  [[nodiscard]] bool shown(const CodeFile& f, const DefFact& d) const {
    const auto* lang = project::language_of(f.path);
    if (lang == nullptr || lang->split_interface) return false;
    return std::ranges::any_of(facts.facts.at(f.path).symbols, [&](const SymbolFact& s) { return s.exported && s.line >= d.from && s.line <= d.to && (d.name == s.name || d.name.ends_with("." + s.name) || d.name.ends_with("::" + s.name)); });
  }

  void index() {
    for (std::size_t i = 0; i < g.units.size(); ++i) {
      const auto& u = g.units[i];
      if (u.kind == "file") continue;
      const std::string plain(u.plain());
      by_full[key(u.block, plain)].push_back(i);
      owners[plain].insert(u.block);
      std::set<std::string> names{std::string(cut_last(plain).second)};
      for (const auto& d : defs[i]) {
        names.insert(d.fact->also.begin(), d.fact->also.end());
        if (d.fact->name != plain) names.insert(std::string(cut_last(d.fact->name).second));  // a method its class only declares
      }
      for (const auto& n : names) {
        by_name[key(u.block, n)].push_back(i);
        owners[n].insert(u.block);
      }
    }
  }

  using Found = std::vector<std::size_t>;

  // The units of a block with this full name: the one of the same file when each file has its own.
  Found full(const std::string& block, std::string_view name, const CodeFile* file) const {
    const auto it = by_full.find(key(block, name));
    if (it == by_full.end()) return {};
    return near(it->second, file, block);
  }
  Found near(const Found& all, const CodeFile* file, const std::string& block) const {
    Found here, open;
    for (const auto i : all) {
      if (g.units[i].name.size() == g.units[i].plain().size()) open.push_back(i);
      else if (file != nullptr && file->block == block && std::ranges::any_of(defs[i], [&](const Def& d) { return d.file == file; })) here.push_back(i);
    }
    return here.empty() ? open : here;
  }

  // A plain name as a definition inside `owner` means it: in the class, in the block, in what linked blocks show. A namespace in front of
  // it (Engine::mark calls agents::mark) means no class around it, and no namesake of this block when only others have that namespace.
  Found plain(const std::string& name, const Unit& from, const CodeFile& file, std::string_view qualifier = {}) const {
    // Most names are nobody's here, of the language or of a library: they are not looked for in one linked block after the other.
    if (!owners.contains(std::string(cut_last(name).second))) return {};
    const auto had = owners.find(name);
    const bool named = !qualifier.empty() && qualifier != "Self" && qualifier != "self" && qualifier != "static";  // these are the class itself
    for (auto scope = std::string(named ? std::string_view() : from.plain()); !scope.empty();) {
      const auto outer = std::string(cut_last(scope).first);
      if (outer.empty()) break;
      const std::string_view between = base::contains(scope, "::") ? "::" : ".";
      if (auto f = full(file.block, outer + std::string(between) + name, &file); !f.empty()) return f;
      scope = outer;
    }
    auto here = full(file.block, name, &file);
    if (here.empty()) here = meaning(file.block, name, &file);
    const auto mine = within.find(file.block);
    if (!here.empty() && (!named || (mine != within.end() && mine->second.contains(std::string(qualifier))))) return here;
    Found out, best;
    if (const auto it = allowed.find(file.block); it != allowed.end() && had != owners.end()) {
      for (const auto& other : it->second) {
        if (!had->second.contains(other)) continue;
        auto f = full(other, name, nullptr);
        if (f.empty()) f = meaning(other, name, nullptr);
        std::erase_if(f, [&](std::size_t i) { return !g.units[i].exported; });
        out.insert(out.end(), f.begin(), f.end());
        const auto s = spaces.find(other);
        if (!qualifier.empty() && s != spaces.end() && s->second.contains(std::string(qualifier))) best.insert(best.end(), f.begin(), f.end());
      }
    }
    if (!best.empty()) return best;
    return here.empty() ? out : here;
  }

  // Units a name stands for without being theirs: a value of an enum, the tag of a typedef.
  Found meaning(const std::string& block, const std::string& name, const CodeFile* file) const {
    const auto it = by_name.find(key(block, name));
    if (it == by_name.end()) return {};
    Found out;
    for (const auto i : it->second) {
      if (std::ranges::any_of(defs[i], [&](const Def& d) { return std::ranges::find(d.fact->also, name) != d.fact->also.end(); })) out.push_back(i);
    }
    return near(out, file, block);
  }

  // Methods of this name in the block and in what linked blocks show, with the class of each.
  std::vector<std::pair<std::size_t, std::string>> methods(const std::string& name, const std::string& block) const {
    std::vector<std::pair<std::size_t, std::string>> out;
    const auto had = owners.find(name);
    if (had == owners.end()) return out;
    auto from = [&](const std::string& b, bool linked) {
      if (!had->second.contains(b)) return;
      const auto it = by_name.find(key(b, name));
      if (it == by_name.end()) return;
      for (const auto i : it->second) {
        if (linked && !g.units[i].exported) continue;
        if (const auto owner = g.units[i].owner(); !owner.empty() && cut_last(g.units[i].plain()).second == name) {
          out.emplace_back(i, std::string(cut_last(owner).second));
          continue;
        }
        for (const auto& d : defs[i]) {  // declared in its class only
          if (d.fact->name != g.units[i].plain() && cut_last(d.fact->name).second == name) {
            out.emplace_back(i, std::string(cut_last(g.units[i].plain()).second));
            break;
          }
        }
      }
    };
    from(block, false);
    if (const auto it = allowed.find(block); it != allowed.end()) {
      for (const auto& other : it->second) from(other, true);
    }
    return out;
  }

  void link(std::size_t from, const Found& to, bool call) {
    for (const auto t : to) {
      if (t != from) g.edges.push_back({from, t, call});
    }
  }

  // A type made by calling it: its constructor when it has one of its own.
  Found made(const Found& found) const {
    Found out;
    for (const auto i : found) {
      out.push_back(i);
      const auto& u = g.units[i];
      if (u.kind != "type") continue;
      const std::string plain(u.plain());
      const auto own = std::string(cut_last(plain).second);
      for (const auto c : full(u.block, plain + "::" + own, defs[i].empty() ? nullptr : defs[i].front().file)) out.push_back(c);
    }
    return out;
  }

  // Calls that name whom they mean. Returns the names of members that wait for the types around them.
  void named_calls(std::size_t u, std::vector<std::pair<const CodeFile*, std::string>>& members) {
    const auto& unit = g.units[u];
    for (const auto& d : defs[u]) {
      const auto* lang = project::language_of(d.file->path);
      const bool cpp = lang == nullptr || lang->split_interface;
      for (const auto& call : d.fact->calls) {
        if (call.starts_with("this.")) {
          const auto name = call.substr(5);
          bool found = false;
          for (auto owner = std::string(unit.owner()); !owner.empty() && !found; owner = std::string(cut_last(owner).first)) {
            const auto f = full(unit.block, owner + (base::contains(unit.plain(), "::") ? "::" : ".") + name, d.file);
            found = !f.empty();
            link(u, f, true);
          }
          if (!found) members.emplace_back(d.file, name);
          continue;
        }
        if (call.starts_with(".")) {
          members.emplace_back(d.file, call.substr(1));
          continue;
        }
        if (const auto at = call.rfind("::"); at != std::string::npos) {
          const auto name = call.substr(at + 2);
          const auto scope = std::string(cut_last(call.substr(0, at)).second);
          if (scope.empty()) {
            link(u, made(plain(name, unit, *d.file)), true);
            continue;
          }
          auto types = plain(scope, unit, *d.file);
          std::erase_if(types, [&](std::size_t i) { return g.units[i].kind != "type"; });
          Found f;
          for (const auto t : types) {
            for (const auto m : full(g.units[t].block, std::string(g.units[t].plain()) + "::" + name, d.file)) f.push_back(m);
            if (f.empty()) f.push_back(t);  // Ring::make is not cut out: the class then
          }
          if (types.empty()) f = full(unit.block, scope + "::" + name, d.file);  // of a class that was not cut out
          if (f.empty() && !cpp) f = in_module(scope, name, *d.file);
          if (f.empty()) f = made(plain(name, unit, *d.file, scope));
          link(u, f, true);
          continue;
        }
        if (const auto at = call.rfind('.'); !cpp && at != std::string::npos) {
          const auto name = call.substr(at + 1);
          const auto object = std::string(cut_last(call.substr(0, at)).second);
          Found f;
          for (const auto t : plain(object, unit, *d.file)) {
            if (g.units[t].kind != "type") continue;
            const auto m = full(g.units[t].block, std::string(g.units[t].plain()) + "." + name, d.file);
            f.insert(f.end(), m.begin(), m.end());
          }
          if (f.empty()) f = in_module(object, name, *d.file);
          if (f.empty()) members.emplace_back(d.file, name);
          else link(u, f, true);
          continue;
        }
        const auto f = made(plain(call, unit, *d.file));
        if (f.empty() && !unit.owner().empty()) members.emplace_back(d.file, call);  // perhaps inherited
        link(u, f, true);
      }
      for (const auto& use : d.fact->uses) {
        auto f = plain(use, unit, *d.file);
        link(u, f, false);
      }
    }
  }

  // ring.pop() where ring is a file of this block or of a linked one.
  Found in_module(const std::string& module, const std::string& name, const CodeFile& file) const {
    Found out;
    auto look = [&](const std::string& block, bool linked) {
      const auto it = in_file.find(key(block, module));
      if (it == in_file.end()) return;
      const auto units = by_full.find(key(block, name));
      if (units == by_full.end()) return;
      for (const auto i : units->second) {
        if (linked && !g.units[i].exported) continue;
        if (std::ranges::any_of(defs[i], [&](const Def& d) { return it->second.contains(d.file->path); })) out.push_back(i);
      }
    };
    look(file.block, false);
    if (const auto it = allowed.find(file.block); out.empty() && it != allowed.end()) {
      for (const auto& other : it->second) look(other, true);
    }
    return out;
  }

  // The types the code of a unit has at hand: named in it, in its class, in the prototypes of what it calls.
  std::set<std::string> types_near(std::size_t u, const std::vector<std::vector<std::size_t>>& called) const {
    std::set<std::string> out;
    auto add_uses = [&](std::size_t i, bool prototypes) {
      for (const auto& d : defs[i]) {
        if (!prototypes || d.fact->kind == "declaration") out.insert(d.fact->uses.begin(), d.fact->uses.end());
      }
    };
    add_uses(u, false);
    const auto& unit = g.units[u];
    for (auto owner = std::string(unit.owner()); !owner.empty(); owner = std::string(cut_last(owner).first)) {
      out.insert(std::string(cut_last(owner).second));
      for (const auto t : full(unit.block, owner, defs[u].empty() ? nullptr : defs[u].front().file)) add_uses(t, false);
    }
    for (const auto c : called[u]) {
      add_uses(c, true);
      if (g.units[c].kind == "type") out.insert(std::string(cut_last(g.units[c].plain()).second));
    }
    return out;
  }

  void resolve() {
    for (const auto& b : schema.blocks) {
      if (b.has_code()) allowed[b.id] = {};
    }
    const auto links = schema.links();
    for (auto& [id, list] : allowed) {
      list = project::allowed_api_blocks(schema, id, links);
      std::erase(list, id);
    }
    std::vector<std::vector<std::pair<const CodeFile*, std::string>>> members(g.units.size());
    for (std::size_t u = 0; u < g.units.size(); ++u) named_calls(u, members[u]);
    for (const auto& f : facts.files) loose_calls(f, members);
    std::vector<std::vector<std::size_t>> called(g.units.size());
    std::map<std::string, std::set<std::string>> inside;  // a type → what its code names
    for (const auto& e : g.edges) {
      if (e.call) called[e.from].push_back(e.to);
    }
    for (std::size_t i = 0; i < g.units.size(); ++i) {
      if (g.units[i].kind != "type") continue;
      auto& of = inside[std::string(cut_last(g.units[i].plain()).second)];
      for (const auto& d : defs[i]) of.insert(d.fact->uses.begin(), d.fact->uses.end());
    }
    for (std::size_t u = 0; u < g.units.size(); ++u) {
      if (members[u].empty()) continue;
      const auto close = types_near(u, called);
      auto wide = close;
      for (const auto& t : close) {
        if (const auto it = inside.find(t); it != inside.end()) wide.insert(it->second.begin(), it->second.end());
      }
      for (const auto& [file, name] : members[u]) {
        const auto all = methods(name, file->block);
        Found f;
        for (const auto& [i, type] : all) {
          if (close.contains(type) || (!common_method(name) && wide.contains(type))) f.push_back(i);
        }
        if (f.empty() && !common_method(name)) {
          std::set<std::string> types;
          for (const auto& [i, type] : all) types.insert(g.units[i].block + ":" + type);
          if (types.size() == 1) {
            for (const auto& [i, type] : all) f.push_back(i);
          }
        }
        if (f.empty()) {  // the card names the block whose port it calls
          for (const auto& c : schema.find(file->block)->calls) {
            if (c.target.port != name) continue;
            for (const auto& [i, type] : all) {
              if (g.units[i].block == c.target.block) f.push_back(i);
            }
          }
        }
        link(u, f, true);
      }
    }
    std::ranges::sort(g.edges, [](const UnitEdge& a, const UnitEdge& b) { return std::tie(a.from, a.to, b.call) < std::tie(b.from, b.to, a.call); });
    g.edges.erase(std::unique(g.edges.begin(), g.edges.end(), [](const UnitEdge& a, const UnitEdge& b) { return a.from == b.from && a.to == b.to; }), g.edges.end());
  }

  // What a file calls outside its definitions: the program of a script, a language whose bodies cannot be cut.
  void loose_calls(const CodeFile& f, std::vector<std::vector<std::pair<const CodeFile*, std::string>>>& members) {
    const auto [first, last] = g.of(f.block);
    for (auto u = first; u < last; ++u) {
      if (g.units[u].kind != "file" || g.units[u].at.front().path != f.path) continue;
      const auto& fact = facts.facts.at(f.path);
      for (const auto& r : fact.refs) {
        if (r.kind != "call" || std::ranges::any_of(fact.defs, [&](const DefFact& d) { return r.line >= d.from && r.line <= d.to; })) continue;
        const auto found = made(plain(r.target, g.units[u], f, r.scope));
        if (found.empty()) members[u].emplace_back(&f, r.target);
        else link(u, found, true);
      }
    }
  }
};

}  // namespace

std::string_view Unit::plain() const {
  if (kind == "file") return name;
  for (std::size_t i = 0; i < name.size(); ++i) {
    if (name[i] != ':') continue;
    if (i + 1 < name.size() && name[i + 1] == ':') {
      ++i;
      continue;
    }
    return std::string_view(name).substr(i + 1);
  }
  return name;
}

std::string_view Unit::owner() const { return kind == "file" ? std::string_view() : cut_last(plain()).first; }

std::pair<std::size_t, std::size_t> UnitGraph::of(std::string_view block) const {
  const auto [a, b] = std::ranges::equal_range(units, block, {}, [](const Unit& u) { return std::string_view(u.block); });
  return {static_cast<std::size_t>(a - units.begin()), static_cast<std::size_t>(b - units.begin())};
}

std::optional<std::size_t> UnitGraph::find(std::string_view block, std::string_view name) const {
  const auto [first, last] = of(block);
  const auto from = units.begin() + static_cast<std::ptrdiff_t>(first), to = units.begin() + static_cast<std::ptrdiff_t>(last);
  const auto it = std::lower_bound(from, to, name, [](const Unit& u, std::string_view n) { return u.name < n; });
  if (it == to || it->name != name) return std::nullopt;
  return static_cast<std::size_t>(it - units.begin());
}

std::span<const UnitEdge> UnitGraph::out(std::size_t unit) const {
  const auto r = std::ranges::equal_range(edges, unit, {}, &UnitEdge::from);
  return {r.begin(), r.end()};
}

std::vector<std::vector<std::size_t>> UnitGraph::callers() const {
  std::vector<std::vector<std::size_t>> in(units.size());
  for (const auto& e : edges) in[e.to].push_back(e.from);
  return in;
}

std::vector<std::size_t> UnitGraph::made_with(std::size_t unit) const {
  std::set<std::size_t> found;
  std::vector<std::size_t> open{unit};
  auto take = [&](std::size_t u) {
    if (u != unit && found.insert(u).second) open.push_back(u);
  };
  while (!open.empty()) {
    const auto at = open.back();
    open.pop_back();
    const auto& u = units[at];
    // A function comes in here only by the value of a constant: the compiler runs it, with what it calls.
    const bool value = u.kind == "data" || (u.kind == "function" && at != unit);
    for (const auto& e : out(at)) {
      if (value || units[e.to].kind != "function") take(e.to);
    }
    for (const auto& span : u.at) {
      const auto* lang = project::language_of(span.path);
      if (u.kind == "file" || lang == nullptr || lang->split_interface) continue;
      const auto [first, last] = of(u.block);
      for (auto i = first; i < last; ++i) {
        if (units[i].kind == "file" && units[i].at.front().path == span.path) take(i);
      }
    }
  }
  return {found.begin(), found.end()};
}

std::map<std::string, std::vector<std::size_t>> UnitGraph::shared() const {
  std::map<std::string, std::vector<std::size_t>> out;
  for (std::size_t i = 0; i < units.size(); ++i) {
    for (const auto& f : units[i].flows) out[f].push_back(i);
  }
  std::erase_if(out, [](const auto& x) { return x.second.size() < 2; });
  return out;
}

UnitGraph build_units(const project::Schema& schema, const IndexFacts& facts) {
  Builder b{schema, facts, {}, {}, {}, {}, {}, {}, {}, {}, {}};
  b.collect();
  b.index();
  b.resolve();
  return std::move(b.g);
}

}  // namespace kk::analysis
