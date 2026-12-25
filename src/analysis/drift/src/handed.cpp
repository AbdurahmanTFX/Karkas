// D12: the keys a block reads of data another block makes (docs/adr/0091). JavaScript, Python and the like declare no types: when
// `hud` reads strings.mute_label and `pig_data.strings()` returns mute_on, the page shows "undefined" and every test of a single
// block passes, since each made its own data. The connection comes from the cards (project::handed_data) and from calls in the code.
#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/handed.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

namespace {

struct Token {
  enum class Kind { Name, Text, Sign } kind = Kind::Sign;
  std::string text;
  int line = 1;
  [[nodiscard]] bool is(std::string_view sign) const { return kind == Kind::Sign && text == sign; }
  [[nodiscard]] bool named(std::string_view name) const { return kind == Kind::Name && text == name; }
};

bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$'; }

std::vector<Token> tokens_of(const project::Language& lang, std::string_view source) {
  const std::string text = mask_code(lang, source, false);  // without the comments
  std::vector<Token> out;
  int line = 1;
  for (std::size_t i = 0; i < text.size();) {
    const char c = text[i];
    if (c == '\n') ++line;
    if (std::isspace(static_cast<unsigned char>(c)) != 0) {
      ++i;
      continue;
    }
    std::size_t end = i + 1;
    if (name_char(c)) {
      while (end < text.size() && name_char(text[end])) ++end;
      out.push_back({Token::Kind::Name, text.substr(i, end - i), line});
    } else if (lang.quotes.find(c) != std::string::npos) {
      while (end < text.size() && text[end] != c) end += text[end] == '\\' ? 2 : 1;
      end = std::min(end, text.size());
      out.push_back({Token::Kind::Text, text.substr(i + 1, end - i - 1), line});
      line += static_cast<int>(std::count(text.begin() + static_cast<long>(i), text.begin() + static_cast<long>(end), '\n'));
      ++end;
    } else {
      for (std::string_view sign : {"===", "!==", "==", "!=", "<=", ">=", "=>", "||", "&&", "??", "?.", "::", ":="}) {
        if (text.compare(i, sign.size(), sign) == 0) {
          end = i + sign.size();
          break;
        }
      }
      out.push_back({Token::Kind::Sign, text.substr(i, end - i), line});
    }
    i = end;
  }
  return out;
}

using Tokens = std::vector<Token>;
struct Reads {
  std::map<std::string, std::pair<std::string, int>> keys;  // key -> the file and line of its first read
  std::vector<std::set<std::string>> tried;                 // names tried for one value: tool.key || tool.hotkey
  std::set<std::string> own;                                // keys it writes there itself
};

bool is_key(std::string_view s) {
  return !s.empty() && std::isdigit(static_cast<unsigned char>(s[0])) == 0 && std::all_of(s.begin(), s.end(), name_char);
}

// What every object, list or text has.
bool built_in(std::string_view key) {
  static const std::set<std::string, std::less<>> kNames = {"length", "size",  "constructor", "prototype", "buffer",
                                                            "byteLength", "then", "catch",    "__proto__", "__class__", "__dict__"};
  return kNames.contains(key);
}

const Token& at(const Tokens& t, std::size_t i) {
  static const Token kNone;
  return i < t.size() ? t[i] : kNone;
}

// The end of the block of code that holds `i`: its closing brace, or the next function of a language without braces.
std::size_t end_of_scope(const Tokens& t, std::size_t i) {
  int depth = 0;
  for (; i < t.size(); ++i) {
    if (t[i].is("{")) ++depth;
    if (t[i].is("}") && --depth < 0) return i;
    if (depth == 0 && (t[i].named("def") || t[i].named("class")) && t[i].line != at(t, i - 1).line) return i;
  }
  return i;
}

std::size_t closing(const Tokens& t, std::size_t open, std::string_view left, std::string_view right) {
  int depth = 0;
  for (std::size_t i = open; i < t.size(); ++i) {
    if (t[i].is(left)) ++depth;
    if (t[i].is(right) && --depth == 0) return i;
  }
  return t.size();
}

struct Reader {
  const std::string& file;
  const Tokens& t;
  Reads& out;

  void add(const Token& key) {
    if (is_key(key.text) && !built_in(key.text)) out.keys.try_emplace(key.text, file, key.line);
  }

  // The keys read of the variable `name` in [from, to), and of the variables it goes on to, `follow` steps far: `var s = name || {}`
  // and the items of a list (`var list = tools || []`, `var tool = list[i]`).
  void read(const std::string& name, std::size_t from, std::size_t to, int follow = 3) {
    for (std::size_t i = from; i < to && i < t.size(); ++i) {
      if (!t[i].named(name)) continue;
      if (const auto& before = at(t, i - 1); i > 0 && (before.is(".") || before.is("?."))) continue;
      const auto& next = at(t, i + 1);
      if ((next.is(".") || next.is("?.")) && at(t, i + 2).kind == Token::Kind::Name) {
        const auto& key = t[i + 2];
        const auto& then = at(t, i + 3);
        if (then.is("(")) {
          if (key.text == "get" && at(t, i + 4).kind == Token::Kind::Text) add(t[i + 4]);  // d.get("key")
          if (follow > 0) items(key.text, i + 3, follow - 1);
        } else if (then.is("=")) {  // what it writes itself it need not get
          out.own.insert(key.text);
        } else {
          add(key);
          if ((then.is("||") || then.is("??")) && at(t, i + 4).named(name) && at(t, i + 5).is(".")) {
            if (out.tried.empty() || !out.tried.back().contains(key.text)) out.tried.push_back({key.text});
            out.tried.back().insert(at(t, i + 6).text);
          }
        }
      } else if (next.is("[") && at(t, i + 2).kind == Token::Kind::Text && at(t, i + 3).is("]") && !at(t, i + 4).is("=")) {
        add(t[i + 2]);
      } else if (i >= 2 && t[i - 1].is("=") && t[i - 2].is("}") && !next.is("(")) {  // var { a, b: c } = name
        int depth = 0;
        for (std::size_t k = i - 2;; --k) {
          if (t[k].is("}")) ++depth;
          if (t[k].is("{") && --depth == 0) break;
          if (k == 0) break;
          if (depth == 1 && t[k].kind == Token::Kind::Name && (t[k - 1].is("{") || t[k - 1].is(","))) add(t[k]);
        }
      }
      if (follow == 0) continue;
      if (i >= 2 && (t[i - 1].named("of") || t[i - 1].named("in")) && t[i - 2].kind == Token::Kind::Name) {  // for (const tool of tools)
        read(t[i - 2].text, i + 1, end_of_scope(t, i + 1), follow - 1);
      }
      if (i >= 4 && t[i - 1].is("?") && next.is(":")) {  // var list = Array.isArray(tools) ? tools : []
        std::size_t k = i - 1;
        while (k > 1 && i - k < 16 && !t[k].is("=") && !t[k].is(";") && !t[k].is("{") && !t[k].is("}")) --k;
        if (t[k].is("=") && t[k - 1].kind == Token::Kind::Name && t[k - 1].text != name) {
          while (i + 1 < t.size() && !t[i].is(";") && t[i].line == t[k].line) ++i;
          read(t[k - 1].text, i, end_of_scope(t, i), follow - 1);
        }
        continue;
      }
      if (i >= 2 && t[i - 1].is("=") && t[i - 2].kind == Token::Kind::Name && t[i - 2].text != name && !(i >= 3 && t[i - 3].is("."))) {
        const std::size_t after = next.is("[") ? closing(t, i + 1, "[", "]") + 1 : i + 1;  // strings || {}, or presets[index]
        const auto& then = at(t, after);
        if (after >= t.size() || then.is("||") || then.is("??") || then.is(";") || then.is(",") || then.line != t[after - 1].line) {
          read(t[i - 2].text, after, end_of_scope(t, after), follow - 1);
        }
      }
    }
  }

  // tools.forEach(function (tool) { ... }), tools.map(tool => ...)
  void items(std::string_view method, std::size_t open, int follow) {
    static const std::set<std::string, std::less<>> kEach = {"forEach", "map", "filter", "some", "every", "find", "findIndex", "flatMap"};
    if (!kEach.contains(method)) return;
    std::size_t i = open + 1;
    if (at(t, i).named("function")) ++i;
    if (at(t, i).is("(")) ++i;
    if (at(t, i).kind == Token::Kind::Name) read(t[i].text, i + 1, closing(t, open, "(", ")"), follow);
  }
};

// The names a file gives to values: `key: value`, `x.key = value`, `{ key, other }`, "key" and what it declares.
void gives(const Tokens& t, std::set<std::string>& out) {
  for (std::size_t i = 0; i < t.size(); ++i) {
    if (t[i].kind == Token::Kind::Text) {
      if (is_key(t[i].text)) out.insert(t[i].text);
      continue;
    }
    if (t[i].kind != Token::Kind::Name) continue;
    const auto& before = at(t, i == 0 ? t.size() : i - 1);
    const auto& next = at(t, i + 1);
    const bool member = before.is(".") || before.is("?.");
    const bool shorthand = (before.is("{") || before.is(",")) && (next.is("}") || next.is(","));
    if ((next.is(":") && !member) || (next.is("=") && member) || shorthand || before.named("def") || before.named("function") || before.named("get")) {
      out.insert(t[i].text);
    }
  }
}

}  // namespace

std::vector<project::Issue> handed_key_issues(const project::Schema& schema, const std::vector<CodeFile>& files, std::string_view only) {
  std::vector<project::Issue> out;
  if (!project::shapes_on_cards(schema.project)) return out;
  struct Code {
    std::vector<std::pair<std::string, Tokens>> files;
    std::set<std::string> given;
  };
  std::map<std::string, Code> read_code;
  auto code_of = [&](const std::string& block) -> const Code& {
    auto [it, fresh] = read_code.try_emplace(block);
    if (!fresh) return it->second;
    for (const auto& f : files) {
      const auto* lang = project::language_of(f.path);
      if (f.block != block || f.role == "test" || f.role == "mock" || f.skeleton || lang == nullptr) continue;
      auto t = tokens_of(*lang, base::read_file(schema.root / f.path).value_or(""));
      gives(t, it->second.given);
      it->second.files.emplace_back(f.path, std::move(t));
    }
    return it->second;
  };
  auto card_names = [](const project::Block& b) {
    std::set<std::string> names;
    auto take = [&](const std::string& text) {
      std::string cur;
      for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i < text.size() && name_char(text[i])) cur.push_back(text[i]);
        else if (!cur.empty()) names.insert(std::exchange(cur, {}));
      }
    };
    for (const auto& n : b.notes) take(n.text);
    for (const auto& n : b.invs) take(n.text);
    for (const auto& p : b.ports) take(p.signature());
    return names;
  };
  auto report = [&](const project::Block& b, const std::string& name, const std::vector<project::Handed>& from, const Reads& reads, std::set<std::string> given) {
    bool known = false;
    for (const auto& h : from) {
      const auto* source = schema.find(h.source);
      const auto& made = code_of(h.source);
      known = known || !made.files.empty() || !project::shape_notes(*source, h).empty();
      given.insert(made.given.begin(), made.given.end());
      given.merge(card_names(*source));
    }
    if (!known) return;  // nobody has said yet what it looks like
    std::vector<std::string> missing;
    const std::pair<std::string, int>* first = nullptr;
    given.insert(reads.own.begin(), reads.own.end());
    for (const auto& names : reads.tried) {  // one of the names fits: the others are spare
      if (std::any_of(names.begin(), names.end(), [&](const auto& n) { return given.contains(n); })) given.insert(names.begin(), names.end());
    }
    for (const auto& [key, where] : reads.keys) {
      if (given.contains(key)) continue;
      missing.push_back(key);
      if (first == nullptr || where < *first) first = &where;
    }
    if (missing.empty()) return;
    std::set<std::string> makers;
    for (const auto& h : from) makers.insert(h.source + ":" + h.source_fn);
    const std::size_t more = missing.size() > 8 ? missing.size() - 8 : 0;
    if (more > 0) missing.resize(8);
    out.push_back(project::Issue{"D12", 'W', b.id,
                              fmt::format("reads {}{} of {}, but {} gives no such key (by its card and its code)", base::join(missing, ", "),
                                          more > 0 ? fmt::format(" and {} more", more) : "", name,
                                          base::join(std::vector<std::string>(makers.begin(), makers.end()), ", ")),
                              {first->first, first->second, 0}});
  };
  const auto links = schema.links();
  for (const auto& b : schema.blocks) {
    if (!b.has_code() || b.external() || (!only.empty() && b.id != only)) continue;
    const auto& own = code_of(b.id);
    if (own.files.empty()) continue;

    // Handed over: a parameter of its functions.
    std::map<std::string, std::vector<project::Handed>> by_param;
    for (auto& h : project::handed_data(schema, b)) by_param[h.param].push_back(std::move(h));
    for (const auto& [param, from] : by_param) {
      Reads reads;
      for (const auto& [path, t] : own.files) Reader{path, t, reads}.read(param, 0, t.size());
      if (reads.keys.empty()) continue;
      std::set<std::string> given;
      // The block between them may give it other names: a page that passes { mute_label: texts.mute_on }.
      for (const auto& u : schema.blocks) {
        const bool user = u.kind == project::BlockKind::Entry || std::any_of(links.begin(), links.end(), [&](const project::LinkInfo& l) { return l.src_block == u.id && l.dst_block == b.id; });
        if (user && u.id != b.id) {
          const auto& between = code_of(u.id).given;
          given.insert(between.begin(), between.end());
        }
      }
      report(b, param, from, reads, std::move(given));
    }

    // Fetched by itself: var texts = content.texts().
    for (const auto& l : links) {
      if (l.src_block != b.id || l.kind != project::LinkKind::Call || l.dst_port.empty()) continue;
      const auto* o = schema.find(l.dst_block);
      const auto* f = o == nullptr ? nullptr : o->port(l.dst_port);
      if (f == nullptr || o->external()) continue;
      const std::string object = base::replace_all(o->id, ".", "_"), last = project::last_segment(o->id);
      std::map<std::string, Reads> by_name;
      for (const auto& [path, t] : own.files) {
        for (std::size_t i = 2; i < t.size(); ++i) {
          if (!t[i].named(l.dst_port) || !at(t, i + 1).is("(")) continue;
          std::size_t k = i - 1;
          if (t[k].is(".")) {
            if (k < 2 || (!t[k - 1].named(object) && !t[k - 1].named(last))) continue;
            k -= 2;
          }
          if (t[k].named("await") && k > 0) --k;
          if (!t[k].is("=") || k == 0 || t[k - 1].kind != Token::Kind::Name || (k >= 2 && t[k - 2].is("."))) continue;
          const auto after = closing(t, i + 1, "(", ")") + 1;
          if (at(t, after).is(".") || at(t, after).is("[")) continue;  // a part of it
          Reader{path, t, by_name[t[k - 1].text]}.read(t[k - 1].text, after, end_of_scope(t, after));
        }
      }
      for (const auto& [name, reads] : by_name) report(b, name, {project::Handed{"", name, o->id, f->name, f->ret}}, reads, {});
    }
  }
  return out;
}

}  // namespace kk::analysis
