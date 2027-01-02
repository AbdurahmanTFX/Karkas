#include "kk/analysis/cpp_facts.hpp"

#include <tree_sitter/api.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "c_names.hpp"
#include "cpp_tokens.hpp"
#include "definitions.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/commands.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"

extern "C" const TSLanguage* tree_sitter_cpp(void);

namespace kk::analysis {

using json = nlohmann::json;

namespace {

std::string_view type_of(TSNode n) { return ts_node_type(n); }

int line_of(TSNode n) { return static_cast<int>(ts_node_start_point(n).row) + 1; }

std::string text_of(TSNode n, std::string_view src) {
  auto b = ts_node_start_byte(n);
  auto e = ts_node_end_byte(n);
  if (e > src.size() || b > e) return {};
  return std::string(src.substr(b, e - b));
}

TSNode field(TSNode n, const char* name) { return ts_node_child_by_field_name(n, name, static_cast<uint32_t>(std::strlen(name))); }

template <class F>
void each_named(TSNode n, F&& f) {
  uint32_t c = ts_node_named_child_count(n);
  for (uint32_t i = 0; i < c; ++i) f(ts_node_named_child(n, i));
}

// Finds the function_declarator inside a declarator chain (pointer/reference wrappers).
TSNode find_fn_declarator(TSNode n) {
  for (int depth = 0; depth < 8 && !ts_node_is_null(n); ++depth) {
    auto t = type_of(n);
    if (t == "function_declarator") {
      const TSNode of = field(n, "declarator");  // int (*callback_of(int a))(int)
      const TSNode inner = !ts_node_is_null(of) && type_of(of) == "parenthesized_declarator" ? find_fn_declarator(of) : TSNode{};
      return ts_node_is_null(inner) ? n : inner;
    }
    if (t == "pointer_declarator" || t == "reference_declarator" || t == "parenthesized_declarator" ||
        t == "attributed_declarator") {
      TSNode inner = field(n, "declarator");
      if (ts_node_is_null(inner) && ts_node_named_child_count(n) > 0) {
        inner = ts_node_named_child(n, ts_node_named_child_count(n) - 1);
      }
      n = inner;
      continue;
    }
    break;
  }
  return TSNode{};
}

// Name of a declarator: identifier, field_identifier, qualified name (last part).
std::string declarator_name(TSNode d, std::string_view src, std::string* scope = nullptr) {
  std::string before;  // a::b of a::b::c; "::" of ::c
  while (!ts_node_is_null(d)) {
    const auto t = type_of(d);
    if (t == "qualified_identifier") {
      const TSNode sc = field(d, "scope");
      if (loses_operator(d)) before.clear();
      else if (!ts_node_is_null(sc)) before += (before.empty() || before == "::" ? "" : "::") + text_of(sc, src);
      else if (before.empty()) before = "::";
      d = field(d, "name");
    } else if (t == "template_function" || t == "template_method" || t == "template_type") {
      // f<int>; x.f<int>; the name of a class template specialization, struct serialize<T, true> { ... }.
      d = field(d, "name");
    } else if (t == "dependent_name" && ts_node_named_child_count(d) > 0) {
      d = ts_node_named_child(d, 0);  // x.template f<int>
    } else {
      if (scope != nullptr) *scope = std::move(before);
      if (t == "destructor_name") return "~" + text_of(d, src).substr(1);
      const bool known = t == "identifier" || t == "field_identifier" || t == "type_identifier" || t == "operator_name";
      return known ? text_of(d, src) : std::string();
    }
  }
  return {};
}

std::string strip_specifiers(std::string s) {
  for (const char* kw : {"virtual ", "static ", "inline ", "explicit ", "constexpr ", "friend ", "extern "}) {
    std::size_t p = 0;
    while ((p = s.find(kw, p)) != std::string::npos) {
      if (p == 0 || s[p - 1] == ' ' || s[p - 1] == '\n') {
        s.erase(p, std::strlen(kw));
      } else {
        p += 1;
      }
    }
  }
  // [[attributes]]
  for (std::size_t a = s.find("[["); a != std::string::npos; a = s.find("[[")) {
    auto e = s.find("]]", a);
    if (e == std::string::npos) break;
    s.erase(a, e + 2 - a);
  }
  return std::string(base::trim(s));
}

// Parameters: (type, name) pairs; type is the declaration text with the name removed.
std::vector<std::pair<std::string, std::string>> params_of(TSNode plist, std::string_view src) {
  std::vector<std::pair<std::string, std::string>> out;
  each_named(plist, [&](TSNode p) {
    auto t = type_of(p);
    if (t != "parameter_declaration" && t != "optional_parameter_declaration" && t != "variadic_parameter_declaration") {
      return;
    }
    std::string full = text_of(p, src);
    TSNode def = field(p, "default_value");
    if (!ts_node_is_null(def)) {
      auto cut = ts_node_start_byte(def) - ts_node_start_byte(p);
      full = full.substr(0, cut);
      auto eq = full.rfind('=');
      if (eq != std::string::npos) full = full.substr(0, eq);
    }
    // Locate the parameter name: the innermost identifier of the declarator.
    std::string name;
    TSNode d = field(p, "declarator");
    for (int i = 0; i < 6 && !ts_node_is_null(d); ++i) {
      if (const TSNode member = member_pointer(d); !ts_node_is_null(member)) d = member;
      if (type_of(d) == "identifier" || type_of(d) == "type_identifier") {
        name = text_of(d, src);
        auto off = ts_node_start_byte(d) - ts_node_start_byte(p);
        if (off < full.size()) full.erase(off, name.size());
        break;
      }
      TSNode inner = field(d, "declarator");
      if (ts_node_is_null(inner) && ts_node_named_child_count(d) > 0) inner = ts_node_named_child(d, ts_node_named_child_count(d) - 1);
      d = inner;
    }
    if (full.contains("  ")) full = base::join(base::split_ws(full), " ");  // where a __cdecl stood
    out.emplace_back(std::string(base::trim(full)), name);
  });
  if (out.size() == 1 && out[0].first == "void" && out[0].second.empty()) out.clear();
  return out;
}

// What a declarator declares: a variable, those of auto [a, b]; nothing where it is a function, unless a parameter is one.
std::vector<std::string> local_names(TSNode d, std::string_view src, bool parameter) {
  bool pointer = false;  // int (*callback)(int), but int (f)(int)
  TSNode function{};
  for (int depth = 0; depth < 16 && !ts_node_is_null(d); ++depth) {
    const auto t = type_of(d);
    if (const TSNode p = member_pointer(d); !ts_node_is_null(p)) return {text_of(p, src)};
    if (t == "identifier") {
      if (!ts_node_is_null(function) && !parameter && !pointer) return {};
      return {text_of(d, src)};
    }
    if (t == "structured_binding_declarator") {
      std::vector<std::string> out;
      each_named(d, [&](TSNode c) { out.push_back(text_of(c, src)); });
      return out;
    }
    if (t == "function_declarator") function = d, pointer = false;
    if (t == "pointer_declarator" || t == "reference_declarator") pointer = true;
    TSNode inner = field(d, "declarator");
    if (ts_node_is_null(inner) && ts_node_named_child_count(d) > 0) inner = ts_node_named_child(d, ts_node_named_child_count(d) - 1);
    d = inner;
  }
  return {};
}

// Has it parameters of its own?
bool has_parameters(TSNode d) {
  for (int depth = 0; depth < 16 && !ts_node_is_null(d); ++depth) {
    if (type_of(d) == "function_declarator") return true;
    TSNode inner = field(d, "declarator");
    if (ts_node_is_null(inner) && ts_node_named_child_count(d) > 0) inner = ts_node_named_child(d, ts_node_named_child_count(d) - 1);
    d = inner;
  }
  return false;
}

struct Walker {
  std::string_view src;
  bool api = false;
  const Instead* instead = nullptr;
  int deep_ = 0;
  FileFacts facts;
  std::vector<std::string> ns;      // namespace / class scope stack
  std::vector<std::string> access;  // per scope: "" for namespaces, current access in classes

  std::string scope() const { return base::join(ns, "::"); }

  void add(std::string name, std::string kind, int line, int params = -1, bool pure = false, std::string sig = {}) {
    if (name.empty()) return;
    facts.symbols.push_back(SymbolFact{std::move(name), std::move(kind), line, api, params, scope(), pure, std::move(sig),
                                              access.empty() ? std::string() : access.back()});
  }

  void function_like(TSNode decl, TSNode fn, bool in_class, bool definition) {
    std::string qual;
    std::string name = declarator_name(field(fn, "declarator"), src, &qual);
    if (name.empty() || name.starts_with("~")) return;
    if (name.starts_with("operator") && !std::ranges::all_of(name, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; })) return;
    if (in_class && !ns.empty()) {  // constructor
      auto parts = base::split(ns.back(), ':');
      if (!parts.empty() && name == parts.back()) return;
    }
    TSNode plist = field(fn, "parameters");
    const auto* old = instead->old_head(plist);
    const auto params = old != nullptr ? *old : ts_node_is_null(plist) ? Instead::Parameters{} : params_of(plist, src);
    bool pure = false;
    TSNode def = field(decl, "default_value");
    if (!ts_node_is_null(def) && base::trim(text_of(def, src)) == "0") pure = true;
    // Return type: declaration text up to the function declarator.
    auto pre_len = ts_node_start_byte(fn) - ts_node_start_byte(decl);
    std::string ret = strip_specifiers(text_of(decl, src).substr(0, pre_len));
    if (ret.ends_with('*') && ret.contains('(')) {  // it gives back a pointer to a function: what stands behind it is of its type
      TSNode of = ts_node_parent(fn);
      while (!ts_node_is_null(of) && type_of(of) != "function_declarator" && !ts_node_eq(of, decl)) of = ts_node_parent(of);
      if (!ts_node_is_null(of) && type_of(of) == "function_declarator") ret += src.substr(ts_node_end_byte(fn), ts_node_end_byte(of) - ts_node_end_byte(fn));
    }
    // Qualifiers after the parameter list.
    std::string after;
    if (!ts_node_is_null(plist)) after = std::string(std::string_view(src).substr(ts_node_end_byte(plist), ts_node_end_byte(fn) - ts_node_end_byte(plist)));
    json sig = {{"ret", ret},
                {"params", json::array()},
                {"const", base::contains(after, "const")},
                {"noexcept", base::contains(after, "noexcept")}};
    for (const auto& [t, n] : params) sig["params"].push_back(json::array({t, n}));
    std::string kind = (in_class || !qual.empty()) ? "method" : "function";
    if (!qual.empty()) {
      ns.push_back(qual);
      add(name, kind, line_of(decl), static_cast<int>(params.size()), pure, base::dump_json(sig));
      ns.pop_back();
    } else {
      add(name, kind, line_of(decl), static_cast<int>(params.size()), pure, base::dump_json(sig));
    }
    (void)definition;
  }

  // Not by calling itself: an expression may be as deep as it likes. `locals`: what the names around it stand for, and after it those of a declaration too.
  void calls_in(TSNode start, std::set<std::string>& locals) {
    using Names = std::shared_ptr<std::set<std::string>>;
    struct Step {
      TSNode n{};
      Names locals;
      enum { looked_at, declared, parameter } what = looked_at;  // a declared one: from here on its name is a local one
    };
    std::vector<Step> open{{start, Names(&locals, [](auto*) {})}}, next;
    while (!open.empty()) {
      const auto [n, names, what] = std::move(open.back());
      open.pop_back();
      if (what != Step::looked_at) {
        for (auto& v : local_names(n, src, what == Step::parameter)) names->insert(std::move(v));
        continue;
      }
      next.clear();
      const auto look = [&](TSNode at, const Names& with) {
        if (!ts_node_is_null(at)) next.push_back({at, with});
      };
      const auto declare = [&](TSNode at) {
        if (!ts_node_is_null(at)) next.push_back({at, names, Step::declared});
      };
      const auto inside = [&] { return std::make_shared<std::set<std::string>>(*names); };
      const auto t = type_of(n);
      if (t == "attribute_specifier" || t == "attribute_declaration" || t == "ms_declspec_modifier") continue;  // __attribute__((format(printf, 1, 2)))
      if (t == "compound_statement" || t == "lambda_expression" || t == "function_definition") {
        const auto sub = inside();
        each_named(n, [&](TSNode c) { look(c, sub); });
      } else if (t == "lambda_capture_initializer") {  // [f = g()]
        look(field(n, "right"), names);
        declare(field(n, "left"));
      } else if (t == "init_declarator") {
        if (const TSNode d = field(n, "declarator"); !ts_node_is_null(d)) look(d, has_parameters(d) ? inside() : names);  // int a[f()] = ...
        look(field(n, "value"), names);
        declare(field(n, "declarator"));
      } else if (t == "parameter_declaration" || t == "optional_parameter_declaration" || t == "variadic_parameter_declaration") {
        look(field(n, "default_value"), names);
        if (TSNode d = field(n, "declarator"); !ts_node_is_null(d)) next.push_back({d, names, Step::parameter});
      } else if (t == "declaration") {
        for (std::uint32_t i = 0; i < ts_node_child_count(n); ++i) {
          const TSNode c = ts_node_child(n, i);
          if (!ts_node_is_named(c)) continue;
          look(c, names);
          const char* as = ts_node_field_name_for_child(n, i);
          if (as != nullptr && std::string_view(as) == "declarator" && type_of(c) != "init_declarator") declare(c);
        }
      } else if (t == "for_range_loop") {
        const auto sub = inside();
        look(field(n, "right"), sub);
        if (TSNode d = field(n, "declarator"); !ts_node_is_null(d)) next.push_back({d, sub, Step::declared});
        look(field(n, "body"), sub);
      } else {
        if (const auto* old = t == "parameter_list" ? instead->old_head(n) : nullptr; old != nullptr) {
          for (const auto& p : *old) names->insert(p.second);
        }
        if (t == "call_expression") call(n, *names);
        each_named(n, [&](TSNode c) { look(c, names); });
      }
      std::ranges::move(std::views::reverse(next), std::back_inserter(open));
    }
  }

  void call(TSNode n, const std::set<std::string>& locals) {
    const TSNode f = field(n, "function");
    if (ts_node_is_null(f)) return;
    std::string name, before;
    const auto ft = type_of(f);
    if (ft == "identifier") name = text_of(f, src);
    if (locals.contains(name)) return;
    if (ft == "field_expression") name = declarator_name(field(f, "field"), src, &before);
    if (ft == "qualified_identifier" || ft == "template_function") name = declarator_name(f, src, &before);
    if (!name.empty() && name != "noexcept") facts.refs.push_back(RefFact{line_of(n), "call", name, false, before});
  }

  // The calls of what stands outside of a body: first values, values of an enum. `but`: what is walked by itself.
  void calls_of(TSNode n, std::initializer_list<TSNode> but = {}) {
    std::set<std::string> locals;
    each_named(n, [&](TSNode c) {
      if (std::ranges::none_of(but, [&](TSNode x) { return !ts_node_is_null(x) && ts_node_eq(c, x); })) calls_in(c, locals);
    });
  }

  // struct Ring { ... } ring, ring() { ... }: the type is one by itself. No node where it has no body.
  static TSNode type_with_body(TSNode n) {
    const TSNode ty = field(n, "type");
    return !ts_node_is_null(ty) && type_of(ty).ends_with("_specifier") && !ts_node_is_null(field(ty, "body")) ? ty : TSNode{};
  }

  void walk(TSNode n, bool in_class) {
    if (deep_ == kDeepest) return;
    const Deeper deeper(deep_);
    auto t = type_of(n);
    if (t == "preproc_include") {
      TSNode p = field(n, "path");
      if (const auto pt = ts_node_is_null(p) ? std::string_view() : type_of(p); pt != "string_literal" && pt != "system_lib_string") return;  // LIB_CONFIG_H: nobody knows which file it is
      std::string path = text_of(p, src);
      bool sys = !path.empty() && path[0] == '<';
      if (path.size() >= 2) path = path.substr(1, path.size() - 2);
      facts.refs.push_back(RefFact{line_of(n), "include", path, sys});
      return;
    }
    if (t == "namespace_definition") {
      TSNode name = field(n, "name");
      ns.push_back(ts_node_is_null(name) ? std::string() : text_of(name, src));
      access.emplace_back();
      TSNode body = field(n, "body");
      if (!ts_node_is_null(body)) each_named(body, [&](TSNode c) { walk(c, false); });
      access.pop_back();
      ns.pop_back();
      return;
    }
    if (t == "class_specifier" || t == "struct_specifier" || t == "union_specifier") {
      TSNode name = field(n, "name");
      TSNode body = field(n, "body");
      if (!ts_node_is_null(name) && !ts_node_is_null(body)) {
        std::string nm = declarator_name(name, src);
        add(nm, t == "class_specifier" ? "class" : "struct", line_of(n));
        ns.push_back(nm);
        access.emplace_back(t == "class_specifier" ? "private" : "public");
        each_named(body, [&](TSNode c) { walk(c, true); });
        access.pop_back();
        ns.pop_back();
      } else if (!ts_node_is_null(body)) {
        calls_of(body);
      }
      if (!ts_node_is_null(body)) calls_of(n, {body});  // what its bases are, and what a template is given
      return;
    }
    if (t == "access_specifier") {
      if (!access.empty()) access.back() = std::string(base::trim(text_of(n, src)));
      return;
    }
    if (t == "enum_specifier") {
      TSNode name = field(n, "name");
      if (!ts_node_is_null(name)) add(text_of(name, src), "enum", line_of(n));
      if (TSNode body = field(n, "body"); !ts_node_is_null(body)) calls_of(body);
      return;
    }
    if (t == "alias_declaration") {
      add(text_of(field(n, "name"), src), "alias", line_of(n));
      calls_of(n);
      return;
    }
    if (t == "type_definition") {
      TSNode d = field(n, "declarator");
      add(declarator_name(d, src), "alias", line_of(n));
      // typedef struct {...} X;
      TSNode ty = field(n, "type");
      if (!ts_node_is_null(ty)) walk(ty, in_class);
      calls_of(n, {type_with_body(n)});
      return;
    }
    if (t == "field_declaration" || t == "declaration") {
      TSNode ty = field(n, "type");
      if (!ts_node_is_null(ty)) {
        auto tt = type_of(ty);
        if (tt == "class_specifier" || tt == "struct_specifier" || tt == "enum_specifier" || tt == "union_specifier") walk(ty, in_class);
      }
      calls_of(n, {type_with_body(n)});
      // A declaration may hold several declarators; take every function declarator.
      uint32_t cnt = ts_node_child_count(n);
      for (uint32_t i = 0; i < cnt; ++i) {
        if (std::string_view(ts_node_field_name_for_child(n, i) ? ts_node_field_name_for_child(n, i) : "") != "declarator") continue;
        TSNode fn = find_fn_declarator(ts_node_child(n, i));
        if (!ts_node_is_null(fn)) function_like(n, fn, in_class, false);
      }
      return;
    }
    if (t == "function_definition") {
      const TSNode type = type_with_body(n);
      if (!ts_node_is_null(type)) walk(type, in_class);
      TSNode fn = find_fn_declarator(field(n, "declarator"));
      if (!ts_node_is_null(fn) && !instead->blocks.contains(declarator_name(field(fn, "declarator"), src))) function_like(n, fn, in_class, true);
      calls_of(n, {type});  // its parameters are known in its body, and in what a constructor begins with
      return;
    }
    if (t == "template_declaration" || t == "linkage_specification" || t == "declaration_list" ||
        t == "preproc_ifdef" || t == "preproc_if" || t == "preproc_else" || t == "preproc_elif" ||
        t == "translation_unit" || t == "field_declaration_list" || t == "ERROR") {  // what the parser did not follow has definitions (cpp_definitions.cpp), and so symbols
      each_named(n, [&](TSNode c) { walk(c, in_class); });
      return;
    }
    if (t.ends_with("_statement") || t == "static_assert_declaration" || t == "template_parameter_list" || t == "requires_clause" || t == "concept_definition") calls_of(n);  // a macro of the file, or a body the parser did not follow
  }
};

// Does the quote at `p` divide the digits of a number (1'000)?
bool in_number(std::string_view s, std::size_t p) {
  auto from = p;
  while (from > 0 && (std::isalnum(static_cast<unsigned char>(s[from - 1])) != 0 || s[from - 1] == '\'')) --from;
  return from < p && std::isdigit(static_cast<unsigned char>(s[from])) != 0;
}

// A #define without a value, from behind the word to the end of its last line: the parser takes blanks at the end of the line
// together with that end, and the next line of code for the value. So they go before the name, or into the comment behind it.
void end_at_name(std::string& s, std::size_t from, std::size_t to) {
  constexpr std::string_view kBlank = " \t\f\v";
  const auto name = std::min(s.find_first_not_of(kBlank, from), to);
  auto end = name;
  while (end < to && (std::isalnum(static_cast<unsigned char>(s[end])) != 0 || s[end] == '_' || s[end] == '$' || static_cast<unsigned char>(s[end]) >= 0x80)) ++end;
  if (end == name) return;
  if (end < to && s[end] == '(') end = std::min(s.find(')', end), to) + 1;
  std::vector<std::size_t> joints;    // each "\\" that goes on with the next line
  std::size_t line = to, close = 0;  // where the first line ends, and the "*/" before it
  for (auto i = end; i < to;) {
    if (s.compare(i, 2, "/*") == 0) {
      const auto past = s.find("*/", i + 2);
      if (past == std::string::npos || past + 2 > to) return;
      if (line == to) close = past;
      i = past + 2;
    } else if (kBlank.contains(s[i]) || s[i] == '\r' || s[i] == '\\' || s[i] == '\n') {
      if (s[i] == '\\') joints.push_back(i);
      if (s[i] == '\n') line = std::min(line, i);
      ++i;
    } else {
      return;  // a value
    }
  }
  if (end > to) return;
  for (const auto i : joints) s[i] = ' ';
  if (line > 0 && s[line - 1] == '\r') --line;
  const auto at = [&](std::size_t i) { return s.begin() + static_cast<std::ptrdiff_t>(i); };
  if (close != 0) std::rotate(at(close), at(close + 2), at(line));
  else if (line > end) std::rotate(at(name), at(end), at(line));
}

// The comments of one #define, from `p` (after the word) to the end of its last line, which is returned.
std::size_t plain_macro(std::string& s, std::size_t p) {
  const auto from = p;
  using Span = std::pair<std::size_t, std::size_t>;
  auto blank = [&](const Span& c) {
    for (auto i = c.first; i < c.second; ++i) {
      if (s[i] != '\n' && s[i] != '\r') s[i] = ' ';
      else if (s[i - 1] == ' ') s[i - 1] = '\\';  // the macro goes on after a comment of several lines
    }
  };
  std::vector<Span> last;  // comments nothing follows are read as they are
  char quote = 0;
  for (; p < s.size() && s[p] != '\n'; ++p) {
    const char c = s[p], next = p + 1 < s.size() ? s[p + 1] : '\n';
    if (c == '\\') {
      p += next == '\r' && p + 2 < s.size() ? 2 : 1;
    } else if (quote != 0) {
      if (c == quote) quote = 0;
      else if (c == '/' && next == '*') s[p] = '|';
    } else if (c == '/' && next == '/') {
      const auto end = std::min(s.find('\n', p), s.size());
      blank({p, end});
      p = end - 1;
    } else if (c == '/' && next == '*') {
      const auto end = s.find("*/", p + 2);
      last.emplace_back(p, end == std::string::npos ? s.size() : end + 2);
      p = last.back().second - 1;
    } else if (c != ' ' && c != '\t' && c != '\r') {
      for (const auto& x : last) blank(x);
      last.clear();
      if (c == '"' || (c == '\'' && !in_number(s, p))) quote = c;
    }
  }
  end_at_name(s, from, std::min(p, s.size()));
  return p;
}

// The value of a macro is plain text to the parser: it takes a // comment for a part of it and ends it at the first "/*",
// be it in a string or before more of the value - then the rest of the line and what follows are read as code. So such
// comments are blanks before it looks. Every place stays where it was.
std::string plain_macros(std::string_view content) {
  std::string out(content);
  for (std::size_t i = 0; i < out.size(); ++i) {  // at the start of a line
    i = std::min(out.find_first_not_of(" \t", i), out.size());
    if (i < out.size() && out[i] == '#') {
      i = std::min(out.find_first_not_of(" \t", i + 1), out.size());
      if (out.compare(i, 6, "define") == 0) i = plain_macro(out, i + 6);
    }
    i = std::min(out.find('\n', i), out.size());
  }
  return out;
}

// Each child, also those without a name. To ask for them by their number takes long where a node has many.
void each_child(TSNode n, const auto& fn) {
  TSTreeCursor at = ts_tree_cursor_new(n);
  for (bool more = ts_tree_cursor_goto_first_child(&at); more; more = ts_tree_cursor_goto_next_sibling(&at)) fn(ts_tree_cursor_current_node(&at));
  ts_tree_cursor_delete(&at);
}

void broken_lines(TSNode root, std::vector<std::pair<int, int>>& out) {
  std::vector<TSNode> open{root}, next;
  while (!open.empty()) {
    const TSNode n = open.back();
    open.pop_back();
    if (!ts_node_has_error(n)) continue;
    if (ts_node_is_missing(n) || type_of(n) == "ERROR") out.emplace_back(line_of(n), static_cast<int>(ts_node_end_point(n).row) + 1);
    next.clear();
    each_child(n, [&](TSNode c) { next.push_back(c); });
    std::ranges::move(std::views::reverse(next), std::back_inserter(open));
  }
}

// One text, read as a whole or in pieces: where the parser loses its way in one of them it finds it again in the next.
class Reading {
 public:
  Reading(std::string text, bool api) : text_(std::move(text)), api_(api), parser_(ts_parser_new()) {
    blank_declaration_macros(text_, instead_);
    ts_parser_set_language(parser_, tree_sitter_cpp());
  }
  ~Reading() { ts_parser_delete(parser_); }
  Reading(const Reading&) = delete;
  Reading& operator=(const Reading&) = delete;

  [[nodiscard]] bool blank(const ByteSpan& code) const { return std::string_view(text_).substr(code.first, code.second - code.first).find_first_not_of(" \t\r\n") == std::string_view::npos; }

  Parsed whole() {
    ts_parser_set_included_ranges(parser_, nullptr, 0);
    return parse();
  }

  Parsed piece(const Piece& p, std::size_t end) {
    std::vector<TSRange> ranges;
    for (const auto& s : p.spaces) add(ranges, s.first, s.second);
    without_blanks(ranges, p.code);
    if (p.open > 0) add(ranges, end, end + 1 + p.open);
    ts_parser_set_included_ranges(parser_, ranges.data(), static_cast<std::uint32_t>(ranges.size()));
    auto out = parse();
    out.lines = {static_cast<int>(point(p.code.first).row) + 1, static_cast<int>(point(p.code.second).row) + 1};
    return out;
  }

 private:
  Parsed parse() {
    Parsed out;
    TSTree* tree = ts_parser_parse_string(parser_, nullptr, text_.data(), static_cast<std::uint32_t>(text_.size()));
    if (tree == nullptr) return out;
    Walker w;
    w.src = text_;
    w.api = api_;
    w.instead = &instead_;
    const TSNode root = ts_tree_root_node(tree);
    broken_lines(root, out.broken);
    w.walk(root, false);
    cpp_definitions(root, text_, instead_, w.facts, out.bytes);
    out.facts = std::move(w.facts);
    ts_tree_delete(tree);
    return out;
  }

  TSPoint point(std::size_t at) {
    if (lines_.empty()) {
      lines_.push_back(0);
      for (auto i = text_.find('\n'); i != std::string::npos; i = text_.find('\n', i + 1)) lines_.push_back(i + 1);
    }
    const auto row = static_cast<std::size_t>(std::ranges::upper_bound(lines_, at) - lines_.begin()) - 1;
    return {static_cast<std::uint32_t>(row), static_cast<std::uint32_t>(at - lines_[row])};
  }

  void add(std::vector<TSRange>& out, std::size_t from, std::size_t to) {
    if (from < to) out.push_back({point(from), point(to), static_cast<std::uint32_t>(from), static_cast<std::uint32_t>(to)});
  }

  // The parser goes through blanks as slowly as through code. The end of a line stays: it ends a line of the preprocessor.
  void without_blanks(std::vector<TSRange>& out, const ByteSpan& code) {
    constexpr std::size_t kLong = 256;
    const auto text = std::string_view(text_).substr(0, code.second);
    std::size_t from = code.first;
    for (auto i = from; i < text.size();) {
      const auto blank = std::min(text.find_first_of(" \t\r\n", i), text.size());
      i = std::min(text.find_first_not_of(" \t\r\n", blank), text.size());
      const auto line = i - blank > kLong ? text.find('\n', blank) : std::string_view::npos;
      if (line >= i) continue;
      add(out, from, line + 1);
      from = i;
    }
    add(out, from, text.size());
  }

  std::string text_;
  Instead instead_;
  bool api_;
  TSParser* parser_;
  std::vector<std::size_t> lines_;  // where each begins
};

std::string_view own_name(std::string_view name) { return name.substr(name.rfind(':') + 1); }

// Where the parser lost its way in a piece it may follow the code as it is written, by what stands around: what it has found there, and only there.
void add_written(const Parsed& written, const std::vector<std::pair<int, int>>& lost, FileFacts& out) {
  const auto within = [](int from, int to, const std::pair<int, int>& x) { return x.first <= from && to <= x.second; };
  const auto bare = [](const DefFact& d) { return !d.name.contains(':'); };
  // The parser may not see where the class before it ends.
  std::map<std::pair<int, std::string>, int> ends;  // of each class: its line, its name without what it is in, and its end
  for (const auto& o : out.defs) {
    if (o.kind != "type") continue;
    auto& end = ends[{o.from, std::string(own_name(o.name))}];
    end = std::max(end, o.to);
  }
  std::map<std::string, std::vector<std::pair<int, int>>, std::less<>> classes;
  for (const auto& d : written.facts.defs) {
    if (d.kind == "type") classes[d.name].emplace_back(d.from, d.to);
  }
  const auto outside = [&](const DefFact& d) {
    if (bare(d)) return false;
    const auto of = std::string_view(d.name).substr(0, d.name.rfind("::"));
    const auto it = classes.find(of);
    if (it == classes.end()) return false;
    return std::ranges::any_of(it->second, [&](const auto& x) {
      if (!within(d.from, d.to, x)) return false;
      const auto end = ends.find({x.first, std::string(own_name(of))});
      return end != ends.end() && end->second < d.to;
    });
  };
  std::vector<std::pair<int, int>> found;
  std::set<std::pair<int, std::string>> in_class;  // the class around them was lost
  for (const auto& d : written.facts.defs) {
    if (std::ranges::none_of(lost, [&](const auto& x) { return within(d.from, d.to, x); })) continue;
    if (std::ranges::any_of(written.broken, [&](const auto& x) { return within(x.first, x.second, {d.from, d.to}); })) continue;
    if (outside(d)) continue;
    const auto same = [&](const DefFact& o) { return o.kind == d.kind && o.from == d.from && own_name(o.name) == own_name(d.name); };
    if (std::ranges::any_of(out.defs, same)) {
      if (bare(d)) continue;
      const bool had = std::ranges::any_of(out.defs, [&](const DefFact& o) { return same(o) && o.name == d.name; });
      if (const auto o = std::ranges::find_if(out.defs, [&](const DefFact& x) { return same(x) && bare(x); }); !had && o != out.defs.end()) o->name = d.name;
      if (std::erase_if(out.defs, [&](const DefFact& o) { return same(o) && bare(o); }) > 0 || !had) in_class.emplace(d.from, own_name(d.name));
      continue;
    }
    // None begins in it and ends behind it, and it is none in a function.
    const auto apart = [&](const DefFact& o) {
      return o.to < d.from || d.to < o.from || within(o.from, o.to, {d.from, d.to}) || (within(d.from, d.to, {o.from, o.to}) && o.kind != "function");
    };
    if ((d.kind != "function" && d.kind != "type") || !std::ranges::all_of(out.defs, apart)) continue;
    found.emplace_back(d.from, d.to);
    out.defs.push_back(d);
  }
  const auto here = [&](int line) { return std::ranges::any_of(found, [&](const auto& x) { return within(line, line, x); }); };
  std::map<std::pair<int, std::string>, std::size_t> symbols;
  std::set<std::tuple<std::string, std::string, int>> refs;
  for (std::size_t i = 0; i < out.symbols.size(); ++i) symbols.emplace(std::pair(out.symbols[i].line, out.symbols[i].name), i);
  for (const auto& r : out.refs) refs.emplace(r.kind, r.target, r.line);
  for (const auto& s : written.facts.symbols) {
    const auto had = symbols.find({s.line, s.name});
    if (had == symbols.end() && here(s.line)) out.symbols.push_back(s);
    else if (had != symbols.end() && in_class.contains(had->first) && out.symbols[had->second].scope.empty()) out.symbols[had->second] = s;
  }
  for (const auto& r : written.facts.refs) {
    if (here(r.line) && !refs.contains({r.kind, r.target, r.line})) out.refs.push_back(r);
  }
  std::ranges::stable_sort(out.defs, {}, &DefFact::from);
  std::ranges::stable_sort(out.symbols, {}, &SymbolFact::line);
  std::ranges::stable_sort(out.refs, {}, &RefFact::line);
}

// Behind a macro that stands alone, LIB_NAMESPACE_END, the parser may not see them.
void add_includes(std::string_view code, std::vector<RefFact>& refs) {
  std::set<int> had;
  for (const auto& r : refs) {
    if (r.kind == "include") had.insert(r.line);
  }
  const auto known = refs.size();
  int line = 1;
  std::size_t at = 0;
  Tokens in(code);
  for (Token t = in.next(true); t.kind != 0; t = in.next(true)) {
    if (t.kind != '#') continue;
    auto said = base::trim(code.substr(t.from + 1, t.to - t.from - 1));
    if (!said.starts_with("include")) continue;
    said = base::trim(said.substr(7));
    const auto end = said.empty() ? npos : said.find(said[0] == '<' ? '>' : '"', 1);
    if (end == npos || (said[0] != '<' && said[0] != '"')) continue;
    line += static_cast<int>(std::ranges::count(code.substr(at, t.from - at), '\n'));
    at = t.from;
    if (!had.contains(line)) refs.push_back(RefFact{line, "include", std::string(said.substr(1, end - 1)), said[0] == '<'});
  }
  if (refs.size() > known) std::ranges::stable_sort(refs, {}, &RefFact::line);
}

FileFacts facts_of(const std::string& content, bool api) {
  std::vector<Conditional> open;
  auto ways = ways_through(content, open);
  Parsed written;
  if (ways.empty() || ways.front().spare) {
    written = Reading(content, api).whole();
    if (ways.empty() || written.broken.empty()) return std::move(written.facts);
  }
  const bool even = ways.front().even;
  std::vector<std::pair<int, int>> lost;  // the lines of the pieces the parser did not follow
  std::vector<Parsed> read;
  for (std::size_t i = 0; i < ways.size(); ++i) {
    Reading one(std::move(ways[i].text), api);
    for (const auto& p : ways[i].pieces) {
      if (one.blank(p.code)) continue;
      read.push_back(one.piece(p, ways[i].end));
      read.back().text = i;
      if (even && !read.back().broken.empty()) lost.push_back(read.back().lines);
    }
  }
  auto out = joined(std::move(read), open, content);
  if (!lost.empty()) add_written(ways.front().spare ? written : Reading(content, api).whole(), lost, out);
  add_includes(content, out.refs);
  const auto same = [](const DefFact& a, const DefFact& b) { return a.kind == b.kind && a.name == b.name && a.hash == b.hash; };
  if (!written.broken.empty() && std::ranges::equal(written.facts.defs, out.defs, same)) out.rest = std::move(written.facts.rest);  // as it was before
  return out;
}

// The code with the macros of its build written out, each in its line; nothing where it has none of them. One the code defines itself is its own.
std::optional<std::string> with_macros(const std::string& code, std::map<std::string, std::string, std::less<>> macros) {
  std::erase_if(macros, [](const auto& m) { return m.second.find_first_of("\"<\n") != std::string::npos; });  // a string, a file to include
  Tokens lines(code);
  for (Token t = lines.next(true); t.kind != 0 && !macros.empty(); t = lines.next(true)) {
    if (t.kind != '#') continue;
    auto said = base::trim(std::string_view(code).substr(t.from + 1, t.to - t.from - 1));
    if (!said.starts_with("define") && !said.starts_with("undef")) continue;
    said = base::trim(said.substr(said.starts_with("define") ? 6 : 5));
    std::size_t end = 0;
    while (end < said.size() && word_char(said[end])) ++end;
    if (const auto it = macros.find(said.substr(0, end)); it != macros.end()) macros.erase(it);
  }
  if (macros.empty()) return std::nullopt;
  std::string out;
  std::size_t done = 0;
  Tokens in(code);
  for (Token t = in.next(); t.kind != 0; t = in.next()) {
    const auto it = t.kind == 'w' ? macros.find(std::string_view(code).substr(t.from, t.to - t.from)) : macros.end();
    if (it == macros.end()) continue;
    out += code.substr(done, t.from - done) + it->second;
    done = t.to;
  }
  return done == 0 ? std::nullopt : std::optional(out + code.substr(done));
}

// Everything `less` has is in `more`, which has more of it.
bool has_more(const FileFacts& more, const FileFacts& less) {
  const auto names = [](const FileFacts& f) {
    std::multiset<std::pair<std::string, std::string>> out;
    for (const auto& d : f.defs) out.emplace(d.kind, d.name);
    for (const auto& s : f.symbols) out.emplace("shown " + s.kind, s.scope + "::" + s.name);
    return out;
  };
  const auto a = names(more), b = names(less);
  return a.size() > b.size() && std::ranges::includes(a, b);
}

// What was read without the macros stays as it is: a macro written out may be the name of a call, and the hash of a definition is that of its text.
void keep(FileFacts less, FileFacts& more) {
  std::map<std::tuple<std::string, std::string, int, int>, DefFact*> defs;
  for (auto& d : less.defs) defs.emplace(std::tuple(d.kind, d.name, d.from, d.to), &d);
  for (auto& d : more.defs) {
    if (const auto it = defs.find({d.kind, d.name, d.from, d.to}); it != defs.end()) d = *it->second;
  }
  std::map<std::tuple<std::string, std::string, std::string, int>, SymbolFact*> symbols;
  for (auto& s : less.symbols) symbols.emplace(std::tuple(s.kind, s.scope, s.name, s.line), &s);
  for (auto& s : more.symbols) {
    if (const auto it = symbols.find({s.kind, s.scope, s.name, s.line}); it != symbols.end()) s = *it->second;
  }
  std::set<std::tuple<std::string, std::string, int>> refs;
  for (const auto& r : more.refs) refs.emplace(r.kind, r.target, r.line);
  for (auto& r : less.refs) {
    if (!refs.contains({r.kind, r.target, r.line})) more.refs.push_back(std::move(r));
  }
  std::ranges::stable_sort(more.refs, {}, &RefFact::line);
}

// #include LIB_CONFIG_H with -DLIB_CONFIG_H="lib.h"
void add_named_includes(std::string_view code, const std::map<std::string, std::string>& macros, std::vector<RefFact>& refs) {
  const auto known = refs.size();
  int line = 1;
  std::size_t at = 0;
  Tokens in(code);
  for (Token t = in.next(true); t.kind != 0; t = in.next(true)) {
    if (t.kind != '#') continue;
    auto said = base::trim(code.substr(t.from + 1, t.to - t.from - 1));
    if (!said.starts_with("include")) continue;
    said = base::trim(said.substr(7));
    std::size_t end = 0;
    while (end < said.size() && word_char(said[end])) ++end;
    const auto it = macros.find(std::string(said.substr(0, end)));
    if (it == macros.end() || it->second.size() < 3 || (it->second[0] != '"' && it->second[0] != '<')) continue;
    line += static_cast<int>(std::ranges::count(code.substr(at, t.from - at), '\n'));
    at = t.from;
    refs.push_back(RefFact{line, "include", it->second.substr(1, it->second.size() - 2), it->second[0] == '<'});
  }
  if (refs.size() > known) std::ranges::stable_sort(refs, {}, &RefFact::line);
}

}  // namespace

FileFacts analyze_cpp(std::string_view text, bool api, std::string_view file, const FileBuild* build) {
  auto content = plain_macros(text);
  const CNames names(content, file, build != nullptr ? std::string_view(build->lang) : std::string_view());
  auto facts = facts_of(content, api);
  if (build != nullptr && !build->macros.empty()) {
    if (const auto written_out = with_macros(content, {build->macros.begin(), build->macros.end()})) {
      if (auto more = facts_of(*written_out, api); has_more(more, facts)) {
        keep(std::move(facts), more);
        facts = std::move(more);
      }
    }
    add_named_includes(content, build->macros, facts.refs);
  }
  return names.restored(std::move(facts));
}

}  // namespace kk::analysis
