// Facts of TypeScript, Rust and Java by tree-sitter tag queries (docs/adr/0067).
#include "kk/analysis/tags.hpp"

#include <tree_sitter/api.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <memory>
#include <mutex>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "definitions.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"

extern "C" const TSLanguage* tree_sitter_typescript(void);
extern "C" const TSLanguage* tree_sitter_tsx(void);
extern "C" const TSLanguage* tree_sitter_rust(void);
extern "C" const TSLanguage* tree_sitter_java(void);

namespace kk::analysis {

namespace {

// Captures: @def.<kind> on a declaration with @name; @ref.call with @name; @ref.import with @target (or on
// the whole node when it has no @target); @ref.mod with @target (Rust `mod x;`).
constexpr const char* kTypeScript = R"scm(
(function_declaration name: (identifier) @name) @def.function
(generator_function_declaration name: (identifier) @name) @def.function
(function_signature name: (identifier) @name) @def.function
(class_declaration name: (type_identifier) @name) @def.class
(abstract_class_declaration name: (type_identifier) @name) @def.class
(interface_declaration name: (type_identifier) @name) @def.class
(enum_declaration name: (identifier) @name) @def.enum
(type_alias_declaration name: (type_identifier) @name) @def.alias
(method_definition name: (_) @name) @def.method
(method_signature name: (_) @name) @def.method
(abstract_method_signature name: (_) @name) @def.method
(variable_declarator name: (identifier) @name value: [(arrow_function) (function_expression)]) @def.function
(call_expression function: (identifier) @name) @ref.call
(call_expression function: (member_expression property: (property_identifier) @name)) @ref.call
(new_expression constructor: (identifier) @name) @ref.call
(import_statement source: (string (string_fragment) @target)) @ref.import
(export_statement source: (string (string_fragment) @target)) @ref.import
)scm";

constexpr const char* kRust = R"scm(
(function_item name: (identifier) @name) @def.function
(function_signature_item name: (identifier) @name) @def.function
(struct_item name: (type_identifier) @name) @def.struct
(union_item name: (type_identifier) @name) @def.struct
(enum_item name: (type_identifier) @name) @def.enum
(trait_item name: (type_identifier) @name) @def.class
(type_item name: (type_identifier) @name) @def.alias
(const_item name: (identifier) @name) @def.var
(static_item name: (identifier) @name) @def.var
(macro_definition name: (identifier) @name) @def.function
(call_expression function: (identifier) @name) @ref.call
(call_expression function: (field_expression field: (field_identifier) @name)) @ref.call
(call_expression function: (scoped_identifier name: (identifier) @name)) @ref.call
(macro_invocation macro: (identifier) @name) @ref.call
(use_declaration argument: (_) @target) @ref.import
(mod_item name: (identifier) @target) @ref.mod
)scm";

constexpr const char* kJava = R"scm(
(class_declaration name: (identifier) @name) @def.class
(interface_declaration name: (identifier) @name) @def.class
(enum_declaration name: (identifier) @name) @def.enum
(record_declaration name: (identifier) @name) @def.class
(annotation_type_declaration name: (identifier) @name) @def.class
(method_declaration name: (identifier) @name) @def.method
(constructor_declaration name: (identifier) @name) @def.method
(method_invocation name: (identifier) @name) @ref.call
(object_creation_expression type: (type_identifier) @name) @ref.call
(import_declaration) @ref.import
)scm";

struct Grammar {
  const TSLanguage* (*language)();
  const char* query;
};

const Grammar* grammar_of(std::string_view lang, std::string_view file) {
  static const Grammar ts{tree_sitter_typescript, kTypeScript};
  static const Grammar tsx{tree_sitter_tsx, kTypeScript};
  static const Grammar rust{tree_sitter_rust, kRust};
  static const Grammar java{tree_sitter_java, kJava};
  if (lang == "typescript") return file.ends_with(".tsx") ? &tsx : &ts;
  if (lang == "rust") return &rust;
  if (lang == "java") return &java;
  return nullptr;
}

// A compiled query per grammar, made once (nullptr when it does not compile: the lexical analysis then).
const TSQuery* query_of(const Grammar* g) {
  static std::map<const Grammar*, std::unique_ptr<TSQuery, void (*)(TSQuery*)>> cache;
  static std::mutex mu;
  std::lock_guard lk(mu);
  auto it = cache.find(g);
  if (it == cache.end()) {
    uint32_t offset = 0;
    TSQueryError err = TSQueryErrorNone;
    TSQuery* q = ts_query_new(g->language(), g->query, static_cast<uint32_t>(std::string_view(g->query).size()), &offset, &err);
    it = cache.emplace(g, std::unique_ptr<TSQuery, void (*)(TSQuery*)>(q, ts_query_delete)).first;
  }
  return it->second.get();
}

struct Reader {
  std::string_view src;
  std::string_view lang;

  [[nodiscard]] std::string text(TSNode n) const {
    if (ts_node_is_null(n)) return {};
    return std::string(src.substr(ts_node_start_byte(n), ts_node_end_byte(n) - ts_node_start_byte(n)));
  }
  static std::string_view type(TSNode n) { return ts_node_is_null(n) ? std::string_view() : ts_node_type(n); }
  static TSNode field(TSNode n, std::string_view name) { return ts_node_child_by_field_name(n, name.data(), static_cast<uint32_t>(name.size())); }
  static int line(TSNode n) { return static_cast<int>(ts_node_start_point(n).row) + 1; }
  static TSNode child_of_type(TSNode n, std::string_view t) {
    for (uint32_t i = 0; i < ts_node_child_count(n); ++i) {
      TSNode c = ts_node_child(n, i);
      if (type(c) == t) return c;
    }
    return TSNode{};
  }

  [[nodiscard]] bool is_container(std::string_view t) const {
    if (lang == "typescript") return t == "class_declaration" || t == "abstract_class_declaration" || t == "interface_declaration" || t == "class";
    if (lang == "rust") return t == "impl_item" || t == "trait_item";
    return t == "class_declaration" || t == "interface_declaration" || t == "enum_declaration" || t == "record_declaration";
  }
  [[nodiscard]] bool is_function(std::string_view t) const {
    static const std::set<std::string_view> fns = {"function_declaration", "generator_function_declaration", "method_definition", "arrow_function",
                                                   "function_expression", "function_item", "closure_expression", "method_declaration",
                                                   "constructor_declaration", "lambda_expression"};
    return fns.contains(t);
  }

  // The type a declaration belongs to (the class, interface, impl or trait around it), stopping at a function
  // body for anything but a method: a function inside a method is not the class's.
  [[nodiscard]] TSNode owner(TSNode n, bool method) const {
    for (TSNode p = ts_node_parent(n); !ts_node_is_null(p); p = ts_node_parent(p)) {
      if (is_container(type(p))) return p;
      if (!method && is_function(type(p))) return TSNode{};
      if (method && is_function(type(p))) return TSNode{};
    }
    return TSNode{};
  }

  [[nodiscard]] std::string owner_name(TSNode o) const {
    if (ts_node_is_null(o)) return {};
    if (type(o) == "impl_item") {
      auto t = text(field(o, "type"));
      if (auto lt = t.find('<'); lt != std::string::npos) t = t.substr(0, lt);
      if (auto colon = t.rfind("::"); colon != std::string::npos) t = t.substr(colon + 2);
      return t;
    }
    return text(field(o, "name"));
  }

  // What a call is made on: "a.b" of a.b.f(), "this", "?" of what has no name, "" of a plain f().
  [[nodiscard]] std::string made_on(TSNode call) const {
    TSNode f = field(call, "function");
    TSNode on = type(call) == "method_invocation" ? field(call, "object")
                : type(f) == "member_expression"  ? field(f, "object")
                : type(f) == "field_expression"   ? field(f, "value")
                : type(f) == "scoped_identifier"  ? field(f, "path")
                                                  : TSNode{};
    if (ts_node_is_null(on)) return {};
    std::string out;
    for (const char c : text(on)) {
      if (c == '?' || c == '!' || c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;  // a?.b, a!.b, a chain over lines
      if (c == ':') {
        if (!out.ends_with('.')) out += '.';
      } else if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$' || c == '.') {
        out += c;
      } else {
        return "?";
      }
    }
    return out == "self" ? "this" : out;
  }

  [[nodiscard]] int params(TSNode decl) const {
    TSNode list = field(decl, "parameters");
    if (ts_node_is_null(list)) {
      if (lang == "typescript") {
        TSNode value = field(decl, "value");  // a const bound to an arrow function
        if (!ts_node_is_null(value)) {
          list = field(value, "parameters");
          if (ts_node_is_null(list) && !ts_node_is_null(field(value, "parameter"))) return 1;
        }
      }
      if (ts_node_is_null(list)) return -1;
    }
    int n = 0;
    for (uint32_t i = 0; i < ts_node_named_child_count(list); ++i) {
      auto t = type(ts_node_named_child(list, i));
      if (t == "self_parameter" || t == "comment" || t == "attribute_item" || t == "line_comment" || t == "block_comment") continue;
      ++n;
    }
    return n;
  }
};

}  // namespace

std::optional<FileFacts> analyze_tags(const project::Language& lang, std::string_view text, bool interface_file, std::string_view file) {
  const Grammar* g = grammar_of(lang.id, file);
  if (g == nullptr) return std::nullopt;
  const TSQuery* q = query_of(g);
  if (q == nullptr) return std::nullopt;
  TSParser* parser = ts_parser_new();
  ts_parser_set_language(parser, g->language());
  TSTree* tree = ts_parser_parse_string(parser, nullptr, text.data(), static_cast<uint32_t>(text.size()));
  if (tree == nullptr) {
    ts_parser_delete(parser);
    return std::nullopt;
  }
  Reader rd{text, lang.id};
  FileFacts facts;
  // TypeScript names exported by a list or by module.exports.
  std::set<std::string> listed;
  if (lang.id == "typescript") {
    static const std::regex lists(R"((?:export\s*\{|module\.exports\s*=\s*\{)([^}]*)\})");
    for (std::cregex_iterator it(text.data(), text.data() + text.size(), lists), end; it != end; ++it) {
      for (const auto& part : base::split((*it)[1].str(), ',')) {
        auto name = base::trim(std::string_view(part).substr(0, part.find(" as ")));
        if (auto colon = name.find(':'); colon != std::string::npos) name = base::trim(name.substr(0, colon));
        if (!name.empty()) listed.insert(std::string(name));
      }
    }
  }
  TSQueryCursor* cur = ts_query_cursor_new();
  ts_query_cursor_exec(cur, q, ts_tree_root_node(tree));
  TSQueryMatch m;
  std::set<std::pair<int, std::string>> seen_calls;
  std::vector<TagDef> found;
  while (ts_query_cursor_next_match(cur, &m)) {
    TSNode whole{};
    TSNode name{};
    TSNode target{};
    std::string kind;
    for (uint16_t i = 0; i < m.capture_count; ++i) {
      uint32_t len = 0;
      const char* cap_name = ts_query_capture_name_for_id(q, m.captures[i].index, &len);  // sets len first
      const std::string_view cap(cap_name, len);
      if (cap == "name") {
        name = m.captures[i].node;
      } else if (cap == "target") {
        target = m.captures[i].node;
      } else {
        whole = m.captures[i].node;
        kind = std::string(cap);
      }
    }
    if (kind.starts_with("def.")) {
      SymbolFact s;
      s.kind = kind.substr(4);
      s.name = rd.text(name);
      s.line = Reader::line(whole);
      const bool method_like = s.kind == "method" || s.kind == "function";
      TSNode own = rd.owner(whole, method_like);
      if (s.kind == "function" && !ts_node_is_null(own) && (lang.id == "rust" || Reader::type(whole) == "function_signature")) s.kind = "method";
      if (s.kind == "method" && ts_node_is_null(own)) s.kind = "function";
      s.scope = rd.owner_name(own);
      found.push_back({whole, s.name, s.scope, s.kind});
      if (s.kind == "var" && !ts_node_is_null(own)) continue;  // an associated constant: not a symbol of its own here
      if (s.kind == "method" || s.kind == "function") s.params = rd.params(whole);
      // Visibility.
      if (interface_file) {
        s.exported = true;
      } else if (lang.id == "rust") {
        const bool trait_member = !ts_node_is_null(own) && (Reader::type(own) == "trait_item" || !ts_node_is_null(Reader::field(own, "trait")));
        s.exported = trait_member || !ts_node_is_null(Reader::child_of_type(whole, "visibility_modifier"));
      } else if (lang.id == "java") {
        const bool in_interface = !ts_node_is_null(own) && Reader::type(own) == "interface_declaration";
        auto mods = rd.text(Reader::child_of_type(whole, "modifiers"));
        s.exported = base::contains(mods, "public") || (in_interface && !base::contains(mods, "private"));
        if (s.name == "main" && base::contains(mods, "static")) {
          SymbolFact entry = s;  // a program's entry: main without scope (as the lexical analysis says)
          entry.kind = "function";
          entry.scope.clear();
          facts.symbols.push_back(entry);
        }
      } else {
        TSNode decl = Reader::type(whole) == "variable_declarator" ? ts_node_parent(whole) : whole;
        bool exp = Reader::type(ts_node_parent(decl)) == "export_statement" || listed.contains(s.name);
        if (!ts_node_is_null(own)) {
          TSNode od = own;
          const bool owner_exported = Reader::type(ts_node_parent(od)) == "export_statement" || listed.contains(s.scope);
          auto access = rd.text(Reader::child_of_type(whole, "accessibility_modifier"));
          exp = owner_exported && access != "private" && access != "protected" && !s.name.starts_with("#");
        }
        s.exported = exp;
      }
      facts.symbols.push_back(std::move(s));
    } else if (kind == "ref.call") {
      RefFact r;
      r.kind = "call";
      r.target = rd.text(name);
      r.line = Reader::line(whole);
      r.on = rd.made_on(whole);
      if (lang.id == "typescript" && r.target == "require") {  // require('x') is an import
        TSNode args = Reader::field(whole, "arguments");
        if (!ts_node_is_null(args) && ts_node_named_child_count(args) > 0) {
          auto a = rd.text(ts_node_named_child(args, 0));
          if (a.size() >= 2 && (a.front() == '\'' || a.front() == '"' || a.front() == '`')) {
            facts.refs.push_back({r.line, "import", a.substr(1, a.size() - 2), false});
            continue;
          }
        }
      }
      if (seen_calls.insert({r.line, r.on + "." + r.target}).second) facts.refs.push_back(std::move(r));
    } else if (kind == "ref.import") {
      RefFact r;
      r.kind = "import";
      r.line = Reader::line(whole);
      if (!ts_node_is_null(target)) {
        r.target = rd.text(target);
      } else {  // Java: import [static] a.b.C[.*];
        auto t = rd.text(whole);
        for (const char* w : {"import", "static", ";"}) {
          if (auto p = t.find(w); p != std::string::npos) t.erase(p, std::string_view(w).size());
        }
        r.target = std::string(base::trim(t));
        r.target.erase(std::remove_if(r.target.begin(), r.target.end(), [](char c) { return c == ' ' || c == '\t' || c == '\n'; }), r.target.end());
      }
      facts.refs.push_back(std::move(r));
    } else if (kind == "ref.mod") {
      if (ts_node_is_null(Reader::field(whole, "body"))) facts.refs.push_back({Reader::line(whole), "import", "mod " + rd.text(target), false});
    }
  }
  tag_definitions(ts_tree_root_node(tree), text, lang.id, std::move(found), facts);
  ts_query_cursor_delete(cur);
  ts_tree_delete(tree);
  ts_parser_delete(parser);
  return facts;
}

}  // namespace kk::analysis
