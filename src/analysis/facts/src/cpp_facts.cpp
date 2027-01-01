#include "kk/analysis/cpp_facts.hpp"

#include <tree_sitter/api.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "definitions.hpp"
#include "kk/analysis/analyzer.hpp"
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
    if (t == "function_declarator") return n;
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
  if (ts_node_is_null(d)) return {};
  auto t = type_of(d);
  if (t == "identifier" || t == "field_identifier" || t == "type_identifier" || t == "operator_name") {
    return text_of(d, src);
  }
  if (t == "destructor_name") return "~" + text_of(d, src).substr(1);
  if (t == "qualified_identifier") {
    TSNode name = field(d, "name");
    TSNode sc = field(d, "scope");
    std::string inner;
    auto n = declarator_name(name, src, &inner);
    if (scope != nullptr) {
      std::string outer =
          ts_node_is_null(sc) ? (text_of(d, src).starts_with("::") ? std::string("::") : std::string()) : text_of(sc, src);
      if (outer == "::") {
        *scope = inner.empty() ? "::" : "::" + inner;
      } else {
        *scope = outer.empty() ? inner : (inner.empty() ? outer : outer + "::" + inner);
      }
    }
    return n;
  }
  // template_function: f<int>; template_type: the name of a class template specialization,
  // struct serialize<T, true> { ... }.
  if (t == "template_function" || t == "template_type") return declarator_name(field(d, "name"), src, scope);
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
      if (type_of(d) == "identifier") {
        name = text_of(d, src);
        auto off = ts_node_start_byte(d) - ts_node_start_byte(p);
        if (off < full.size()) full.erase(off, name.size());
        break;
      }
      TSNode inner = field(d, "declarator");
      if (ts_node_is_null(inner) && ts_node_named_child_count(d) > 0) inner = ts_node_named_child(d, ts_node_named_child_count(d) - 1);
      d = inner;
    }
    out.emplace_back(std::string(base::trim(full)), name);
  });
  if (out.size() == 1 && out[0].first == "void" && out[0].second.empty()) out.clear();
  return out;
}

std::string local_var_name(TSNode d, std::string_view src) {
  for (int depth = 0; depth < 8 && !ts_node_is_null(d); ++depth) {
    auto t = type_of(d);
    if (t == "identifier") return text_of(d, src);
    if (t == "function_declarator") return {};
    TSNode inner = field(d, "declarator");
    if (ts_node_is_null(inner) && ts_node_named_child_count(d) > 0) inner = ts_node_named_child(d, ts_node_named_child_count(d) - 1);
    d = inner;
  }
  return {};
}

struct Walker {
  std::string_view src;
  bool api = false;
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
    auto params = ts_node_is_null(plist) ? std::vector<std::pair<std::string, std::string>>{} : params_of(plist, src);
    bool pure = false;
    TSNode def = field(decl, "default_value");
    if (!ts_node_is_null(def) && base::trim(text_of(def, src)) == "0") pure = true;
    // Return type: declaration text up to the function declarator.
    auto pre_len = ts_node_start_byte(fn) - ts_node_start_byte(decl);
    std::string ret = strip_specifiers(text_of(decl, src).substr(0, pre_len));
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

  void calls_in(TSNode n, std::set<std::string>& locals) {
    auto t = type_of(n);
    if (t == "compound_statement" || t == "lambda_expression") {
      auto sub = locals;
      each_named(n, [&](TSNode c) { calls_in(c, sub); });
      return;
    }
    if (t == "init_declarator") {
      TSNode val = field(n, "value");
      if (!ts_node_is_null(val)) calls_in(val, locals);
      if (auto v = local_var_name(field(n, "declarator"), src); !v.empty()) locals.insert(std::move(v));
      return;
    }
    if (t == "parameter_declaration" || t == "optional_parameter_declaration") {
      TSNode def = field(n, "default_value");
      if (!ts_node_is_null(def)) calls_in(def, locals);
      if (auto v = local_var_name(field(n, "declarator"), src); !v.empty()) locals.insert(std::move(v));
      return;
    }
    if (t == "declaration") {
      uint32_t cnt = ts_node_child_count(n);
      for (uint32_t i = 0; i < cnt; ++i) {
        TSNode c = ts_node_child(n, i);
        if (!ts_node_is_named(c)) continue;
        calls_in(c, locals);
        if (std::string_view(ts_node_field_name_for_child(n, i) ? ts_node_field_name_for_child(n, i) : "") == "declarator" &&
            type_of(c) != "init_declarator") {
          if (auto v = local_var_name(c, src); !v.empty()) locals.insert(std::move(v));
        }
      }
      return;
    }
    if (t == "for_range_loop") {
      auto sub = locals;
      TSNode right = field(n, "right");
      if (!ts_node_is_null(right)) calls_in(right, sub);
      if (auto v = local_var_name(field(n, "declarator"), src); !v.empty()) sub.insert(std::move(v));
      TSNode body = field(n, "body");
      if (!ts_node_is_null(body)) calls_in(body, sub);
      return;
    }
    if (t == "call_expression") {
      TSNode f = field(n, "function");
      std::string name;
      std::string before;
      if (!ts_node_is_null(f)) {
        auto ft = type_of(f);
        if (ft == "identifier") {
          name = text_of(f, src);
          if (locals.contains(name)) name.clear();
        }
        if (ft == "field_expression") name = text_of(field(f, "field"), src);
        if (ft == "qualified_identifier" || ft == "template_function") name = declarator_name(f, src, &before);
      }
      if (!name.empty()) facts.refs.push_back(RefFact{line_of(n), "call", name, false, before});
    }
    each_named(n, [&](TSNode c) { calls_in(c, locals); });
  }

  void walk(TSNode n, bool in_class) {
    auto t = type_of(n);
    if (t == "preproc_include") {
      TSNode p = field(n, "path");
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
      }
      return;
    }
    if (t == "access_specifier") {
      if (!access.empty()) access.back() = std::string(base::trim(text_of(n, src)));
      return;
    }
    if (t == "enum_specifier") {
      TSNode name = field(n, "name");
      if (!ts_node_is_null(name)) add(text_of(name, src), "enum", line_of(n));
      return;
    }
    if (t == "alias_declaration") {
      add(text_of(field(n, "name"), src), "alias", line_of(n));
      return;
    }
    if (t == "type_definition") {
      TSNode d = field(n, "declarator");
      add(declarator_name(d, src), "alias", line_of(n));
      // typedef struct {...} X;
      TSNode ty = field(n, "type");
      if (!ts_node_is_null(ty)) walk(ty, in_class);
      return;
    }
    if (t == "field_declaration" || t == "declaration") {
      TSNode ty = field(n, "type");
      if (!ts_node_is_null(ty)) {
        auto tt = type_of(ty);
        if (tt == "class_specifier" || tt == "struct_specifier" || tt == "enum_specifier" || tt == "union_specifier") walk(ty, in_class);
      }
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
      TSNode fn = find_fn_declarator(field(n, "declarator"));
      std::set<std::string> locals;
      if (!ts_node_is_null(fn)) {
        function_like(n, fn, in_class, true);
        TSNode plist = field(fn, "parameters");
        if (!ts_node_is_null(plist)) {
          for (const auto& [pt, pn] : params_of(plist, src)) {
            if (!pn.empty()) locals.insert(pn);
          }
        }
      }
      TSNode body = field(n, "body");
      if (!ts_node_is_null(body)) calls_in(body, locals);
      return;
    }
    if (t == "template_declaration" || t == "linkage_specification" || t == "declaration_list" ||
        t == "preproc_ifdef" || t == "preproc_if" || t == "preproc_else" || t == "preproc_elif" ||
        t == "translation_unit" || t == "field_declaration_list") {
      each_named(n, [&](TSNode c) { walk(c, in_class); });
      return;
    }
    if (t == "expression_statement" || t == "compound_statement") {
      std::set<std::string> locals;
      calls_in(n, locals);
    }
  }
};

// Does the quote at `p` divide the digits of a number (1'000)?
bool in_number(std::string_view s, std::size_t p) {
  auto from = p;
  while (from > 0 && (std::isalnum(static_cast<unsigned char>(s[from - 1])) != 0 || s[from - 1] == '\'')) --from;
  return from < p && std::isdigit(static_cast<unsigned char>(s[from])) != 0;
}

// The comments of one #define, from `p` (after the word) to the end of its last line, which is returned.
std::size_t plain_macro(std::string& s, std::size_t p) {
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

void broken_lines(TSNode n, std::vector<std::pair<int, int>>& out) {
  if (!ts_node_has_error(n)) return;
  if (ts_node_is_missing(n) || type_of(n) == "ERROR") out.emplace_back(line_of(n), static_cast<int>(ts_node_end_point(n).row) + 1);
  for (std::uint32_t i = 0; i < ts_node_child_count(n); ++i) broken_lines(ts_node_child(n, i), out);
}

// What is not blank. The parser goes through blanks as slowly as through code, and a text with one function of a large file is all blanks.
std::vector<TSRange> without_blanks(std::string_view text) {
  constexpr std::size_t kLong = 256;
  std::vector<TSRange> out;
  TSPoint at{0, 0};
  TSRange now{at, at, 0, 0};
  for (std::size_t i = 0; i < text.size();) {
    const auto next = std::min(text.find_first_not_of(" \t\r\n", i), text.size());
    const bool cut = next - i > kLong && text.substr(i, next - i).find('\n') != std::string_view::npos;
    const auto pass = [&](std::size_t to) {
      for (; i < to; ++i) at = text[i] == '\n' ? TSPoint{at.row + 1, 0} : TSPoint{at.row, at.column + 1};
    };
    if (cut) {  // the end of its line stays: it ends a line of the preprocessor
      pass(text.find('\n', i) + 1);
      now.end_point = at;
      now.end_byte = static_cast<std::uint32_t>(i);
      out.push_back(now);
      pass(next);
      now.start_point = at;
      now.start_byte = static_cast<std::uint32_t>(i);
    } else {
      pass(next);
    }
    pass(std::min(text.find_first_of(" \t\r\n", i), text.size()));
  }
  now.end_point = at;
  now.end_byte = static_cast<std::uint32_t>(text.size());
  out.push_back(now);
  return out;
}

Parsed parsed(std::string content, bool api, bool mostly_blank = false) {
  blank_declaration_macros(content);
  TSParser* parser = ts_parser_new();
  ts_parser_set_language(parser, tree_sitter_cpp());
  if (mostly_blank) {
    const auto ranges = without_blanks(content);
    ts_parser_set_included_ranges(parser, ranges.data(), static_cast<std::uint32_t>(ranges.size()));
  }
  TSTree* tree = ts_parser_parse_string(parser, nullptr, content.data(), static_cast<uint32_t>(content.size()));
  Walker w;
  w.src = content;
  w.api = api;
  Parsed out;
  if (tree != nullptr) {
    const TSNode root = ts_tree_root_node(tree);
    broken_lines(root, out.broken);
    w.walk(root, false);
    cpp_definitions(root, content, w.facts, out.bytes);
    ts_tree_delete(tree);
  }
  ts_parser_delete(parser);
  out.facts = std::move(w.facts);
  return out;
}

}  // namespace

FileFacts analyze_cpp(std::string_view text, bool api) {
  const auto content = plain_macros(text);
  auto written = parsed(content, api);
  if (written.broken.empty()) return std::move(written.facts);
  std::vector<Conditional> open;
  std::vector<Parsed> ways;
  for (auto& way : ways_through(content, open)) ways.push_back(parsed(std::move(way), api, !ways.empty()));
  return ways.empty() ? std::move(written.facts) : joined(std::move(ways), open, std::move(written), content);
}

}  // namespace kk::analysis
