// C and C++ cut into definitions.
#include <algorithm>
#include <cctype>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "definitions.hpp"
#include "kk/base/text.hpp"

namespace kk::analysis {

namespace {

std::string_view type_of(TSNode n) { return ts_node_is_null(n) ? std::string_view() : ts_node_type(n); }
TSNode field(TSNode n, std::string_view name) { return ts_node_child_by_field_name(n, name.data(), static_cast<std::uint32_t>(name.size())); }

// "Ring<T>::Slot" → "Ring::Slot": a specialization is the same place.
std::string without_arguments(std::string_view s) {
  std::string out;
  int depth = 0;
  for (const char c : s) {
    if (c == '<') ++depth;
    if (depth == 0 && c != ' ' && c != '\n') out += c;
    if (c == '>') --depth;
  }
  while (out.starts_with("::")) out.erase(0, 2);
  return out;
}

// In "LIB_API std::string get()" the macro is the type for the parser, and it makes up a "::" between the type and the name.
TSNode past_type(TSNode d) {
  TSNode out = d;
  while (type_of(d) == "qualified_identifier") {
    bool made_up = false;
    for (std::uint32_t i = 0; i < ts_node_child_count(d); ++i) {
      const TSNode c = ts_node_child(d, i);
      made_up = made_up || (type_of(c) == "::" && ts_node_is_missing(c));
    }
    d = field(d, "name");
    if (made_up) out = d;
  }
  return out;
}

struct Cutter {
  TreeText tree;
  std::string_view src;
  std::vector<TreeDef> defs;
  std::vector<ByteSpan> taken;   // the outermost definitions
  std::vector<TSNode> loose;     // what is no definition
  int deep = 0;

  // Where the walk is: in a class, its name and the holes of its text.
  struct Place {
    std::string owner;
    std::vector<ByteSpan>* holes = nullptr;
    bool hidden = false;  // in a namespace without a name
  };

  // `static int f()`, outside of a class.
  static bool is_static(TSNode whole) {
    TSNode n = whole;
    if (type_of(n) == "template_declaration" && ts_node_named_child_count(n) > 0) n = ts_node_named_child(n, ts_node_named_child_count(n) - 1);
    for (std::uint32_t i = 0; i < ts_node_child_count(n); ++i) {
      const TSNode c = ts_node_child(n, i);
      if (type_of(c) == "storage_class_specifier" && ts_node_child_count(c) > 0 && type_of(ts_node_child(c, 0)) == "static") return true;
    }
    return false;
  }

  void put(TSNode whole, std::string name, std::string kind, const Place& at, std::vector<std::string> also = {}, std::vector<ByteSpan> holes = {}) {
    if (name.empty()) return;
    if (at.holes != nullptr) at.holes->push_back(TreeText::span(whole));
    else taken.push_back(TreeText::span(whole));
    TreeDef d;
    d.own = name;
    d.fact.name = at.owner.empty() ? name : at.owner + "::" + name;
    if (const auto cut = d.fact.name.rfind("::"); cut != std::string::npos && !d.fact.name.substr(cut + 2).empty()) {
      d.own = d.fact.name.substr(cut + 2);
      auto owner = d.fact.name.substr(0, cut);
      if (const auto last = owner.rfind("::"); last != std::string::npos) owner = owner.substr(last + 2);
      if (kind == "function" || kind == "declaration") d.also_uses.push_back(owner);
    }
    d.fact.hidden = at.hidden || (at.holes == nullptr && kind != "type" && kind != "macro" && is_static(whole));
    d.fact.kind = std::move(kind);
    d.fact.also = std::move(also);
    d.holes = std::move(holes);
    d.whole = whole;
    defs.push_back(std::move(d));
  }

  // The function a declarator declares: its name with its class ("" = it declares none), an operator as it is written.
  std::string function_name(TSNode d) const {
    for (int depth = 0; depth < 10 && !ts_node_is_null(d); ++depth) {
      d = past_type(d);
      const auto t = type_of(d);
      if (t == "operator_cast") return "operator " + tree.text(field(d, "type"));
      if (t == "function_declarator") {
        TSNode name = past_type(field(d, "declarator"));
        const auto nt = type_of(name);
        if (nt == "parenthesized_declarator") {  // int (*callback)(int) is none, int (*callback_of(int a))(int) is one
          d = name;
          continue;
        }
        return nt == "qualified_identifier" || nt == "identifier" || nt == "field_identifier" || nt == "operator_name" || nt == "destructor_name" || nt == "template_function" || nt == "type_identifier"
                   ? spelled(name)
                   : std::string();
      }
      if (t == "qualified_identifier") {  // Ring::operator bool() const
        TSNode last = d;
        std::string scope;
        while (type_of(last) == "qualified_identifier") {
          if (TSNode s = field(last, "scope"); !ts_node_is_null(s)) scope += without_arguments(tree.text(s)) + "::";
          last = field(last, "name");
        }
        return type_of(last) == "operator_cast" ? scope + "operator " + tree.text(field(last, "type")) : std::string();
      }
      TSNode inner = field(d, "declarator");
      if (ts_node_is_null(inner) && ts_node_named_child_count(d) > 0) inner = ts_node_named_child(d, ts_node_named_child_count(d) - 1);
      d = inner;
    }
    return {};
  }

  // "Ring<T>::pop" → "Ring::pop", "operator <" → "operator<"; a comma of an operator would end a list of names on a card.
  std::string spelled(TSNode name) const {
    std::string scope;
    if (const TSNode p = member_pointer(name); !ts_node_is_null(p)) return tree.text(p);
    while (type_of(name) == "qualified_identifier") {
      if (TSNode s = field(name, "scope"); !ts_node_is_null(s)) scope += without_arguments(tree.text(s)) + "::";
      name = field(name, "name");
    }
    if (type_of(name) == "template_function" || type_of(name) == "template_type") name = field(name, "name");
    auto text = tree.text(name);
    std::erase_if(text, [](char c) { return c == ' ' || c == '\n' || c == '\t'; });
    if (text == "operator,") text = "operator_comma";
    if (text == "operatornew" || text == "operatordelete") text.insert(8, " ");
    return scope + text;
  }

  // The variables of a declaration.
  std::vector<std::string> variables(TSNode n) const {
    std::vector<std::string> out;
    for (std::uint32_t i = 0; i < ts_node_child_count(n); ++i) {
      const char* f = ts_node_field_name_for_child(n, i);
      if (f == nullptr || std::string_view(f) != "declarator") continue;
      TSNode d = ts_node_child(n, i);
      for (int depth = 0; depth < 10 && !ts_node_is_null(d); ++depth) {
        d = past_type(d);
        const auto t = type_of(d);
        if (t == "identifier" || t == "qualified_identifier") {
          out.push_back(spelled(d));
          break;
        }
        TSNode inner = field(d, "declarator");
        if (ts_node_is_null(inner) && ts_node_named_child_count(d) > 0) inner = ts_node_named_child(d, ts_node_named_child_count(d) - 1);
        d = inner;
      }
    }
    return out;
  }

  void children(TSNode n, const Place& at) {
    for (std::uint32_t i = 0; i < ts_node_named_child_count(n); ++i) walk(ts_node_named_child(n, i), TSNode{}, at);
  }

  void type(TSNode n, TSNode whole, const Place& at, const std::string& other_name = {}) {
    TSNode name_node = field(n, "name");
    const auto tag = ts_node_is_null(name_node) ? std::string() : spelled(name_node);
    const auto name = other_name.empty() ? tag : other_name;
    std::vector<std::string> also;
    if (!other_name.empty() && !tag.empty() && tag != other_name) also.push_back(tag);
    TSNode body = field(n, "body");
    if (type_of(n) == "enum_specifier") {
      const bool scoped = [&] {
        for (std::uint32_t i = 0; i < ts_node_child_count(n); ++i) {
          const auto t = type_of(ts_node_child(n, i));
          if (t == "class" || t == "struct") return true;
        }
        return false;
      }();
      if (!scoped) {
        for (std::uint32_t i = 0; i < ts_node_named_child_count(body); ++i) {
          TSNode e = ts_node_named_child(body, i);
          if (type_of(e) == "enumerator") also.push_back(tree.text(field(e, "name")));
        }
      }
      if (name.empty() && !also.empty()) {  // enum { kA, kB };
        const auto first = also.front();
        also.erase(also.begin());
        put(whole, first, "data", at, std::move(also));
      } else {
        put(whole, name, "type", at, std::move(also));
      }
      return;
    }
    if (name.empty()) {
      loose.push_back(whole);
      return;
    }
    std::vector<ByteSpan> holes;
    const Place inside{at.owner.empty() ? name : at.owner + "::" + name, &holes, at.hidden};
    children(body, inside);
    put(whole, name, "type", at, std::move(also), std::move(holes));
  }

  static bool has_body(TSNode t) {
    const auto k = type_of(t);
    return (k == "class_specifier" || k == "struct_specifier" || k == "union_specifier" || k == "enum_specifier") && !ts_node_is_null(field(t, "body"));
  }

  // `whole`: what wraps the node and belongs to it (template <...>, typedef ... X).
  void walk(TSNode n, TSNode whole, const Place& at) {
    if (ts_node_is_null(whole)) whole = n;
    if (deep == kDeepest) return loose.push_back(whole);
    const Deeper deeper(deep);
    const auto t = type_of(n);
    if (t == "comment" || t == "preproc_include" || t == "using_declaration" || t == "preproc_call" || t == "access_specifier" || t == "empty_declaration" ||
        t == "namespace_alias_definition") {
      return;
    }
    if (t == "namespace_definition") {
      Place in = at;
      in.hidden = at.hidden || ts_node_is_null(field(n, "name"));
      return children(field(n, "body"), in);
    }
    if (t == "linkage_specification") {
      TSNode body = field(n, "body");
      if (type_of(body) == "declaration_list") children(body, at);
      else if (!ts_node_is_null(body)) walk(body, TSNode{}, at);
      return;
    }
    if (t == "preproc_ifdef" || t == "preproc_if" || t == "preproc_elif" || t == "preproc_else") {
      for (std::uint32_t i = 0; i < ts_node_named_child_count(n); ++i) {
        TSNode c = ts_node_named_child(n, i);
        const auto ct = type_of(c);
        if (ct == "identifier" || ct == "preproc_defined" || ct == "binary_expression" || ct == "unary_expression" || ct == "number_literal" || ct == "parenthesized_expression") {
          const auto name = tree.text(c);
          const bool guard = name.ends_with("_H") || name.ends_with("_HPP") || name.ends_with("_H_") || name.ends_with("_HPP_") || name.ends_with("_INCLUDED");
          if (!guard && at.holes == nullptr) loose.push_back(c);
          continue;
        }
        walk(c, TSNode{}, at);
      }
      return;
    }
    if (t == "ERROR" && at.holes == nullptr) loose.push_back(n);  // what the parser did not follow is not lost
    if (t == "translation_unit" || t == "declaration_list" || t == "field_declaration_list" || t == "ERROR") return children(n, at);
    if (t == "template_declaration") {
      for (std::uint32_t i = ts_node_named_child_count(n); i > 0; --i) {
        TSNode c = ts_node_named_child(n, i - 1);
        if (type_of(c) != "comment") return walk(c, whole, at);
      }
      return;
    }
    if (t == "function_definition") {
      const auto name = function_name(field(n, "declarator"));
      if (!name.empty() && tree.block_macro(name) == nullptr) {
        std::vector<ByteSpan> holes;
        std::vector<std::string> made;
        if (TSNode ty = field(n, "type"); has_body(ty)) {  // struct Ring { ... } ring() { ... }, or a class the parser did not follow to its end
          type(ty, ty, at);
          holes.push_back(TreeText::span(ty));
          if (TSNode tag = field(ty, "name"); !ts_node_is_null(tag)) made.push_back(spelled(tag));
        }
        put(whole, name, ts_node_is_null(field(n, "body")) && !base::contains(tree.text(n), "try") ? "declaration" : "function", at, {}, std::move(holes));
        std::ranges::move(made, std::back_inserter(defs.back().also_uses));
        return;
      }
      if (TSNode body = field(n, "body"); has_body(field(n, "type")) || !ts_node_is_null(body)) loose.push_back(whole);
      return;
    }
    if (has_body(n)) return type(n, whole, at);
    if (t == "class_specifier" || t == "struct_specifier" || t == "union_specifier" || t == "enum_specifier") return;  // struct Forward;
    if (t == "alias_declaration" || t == "concept_definition") return put(whole, tree.text(field(n, "name")), "type", at);
    if (t == "type_definition") {
      TSNode ty = field(n, "type");
      const auto names = [&] {
        std::vector<std::string> out;
        for (std::uint32_t i = 0; i < ts_node_child_count(n); ++i) {
          const char* f = ts_node_field_name_for_child(n, i);
          if (f == nullptr || std::string_view(f) != "declarator") continue;
          TSNode d = ts_node_child(n, i);
          for (int depth = 0; depth < 10 && !ts_node_is_null(d) && type_of(d) != "type_identifier"; ++depth) {
            TSNode inner = field(d, "declarator");
            if (ts_node_is_null(inner) && ts_node_named_child_count(d) > 0) inner = ts_node_named_child(d, 0);
            d = inner;
          }
          if (!ts_node_is_null(d)) out.push_back(tree.text(d));
        }
        return out;
      }();
      if (names.empty()) return;
      if (has_body(ty)) return type(ty, whole, at, names.front());
      std::vector<std::string> also(names.begin() + 1, names.end());
      return put(whole, names.front(), "type", at, std::move(also));
    }
    if (t == "declaration" || t == "field_declaration") {
      if (TSNode ty = field(n, "type"); has_body(ty)) {
        const TSNode name = field(n, "declarator");  // missing: `static union { ... };`
        if (ts_node_is_null(name) || ts_node_is_missing(name)) return type(ty, whole, at);
      }
      // One declaration may hold several functions; a function pointer is a variable.
      bool function = false;
      for (std::uint32_t i = 0; i < ts_node_child_count(n); ++i) {
        const char* f = ts_node_field_name_for_child(n, i);
        if (f == nullptr || std::string_view(f) != "declarator") continue;
        if (const auto name = function_name(ts_node_child(n, i)); !name.empty()) {
          put(whole, name, "declaration", at);
          function = true;
        }
      }
      if (function || at.holes != nullptr) return;  // a field belongs to the text of its class
      auto names = variables(n);
      if (names.empty()) return;
      const auto first = names.front();
      names.erase(names.begin());
      return put(whole, first, "data", at, std::move(names));
    }
    if (t == "preproc_def" || t == "preproc_function_def") {
      if (ts_node_is_null(field(n, "value"))) return;  // an include guard, a switch
      return put(whole, tree.text(field(n, "name")), "macro", at);
    }
    if (at.holes == nullptr) loose.push_back(whole);
  }
};

}  // namespace

void cpp_definitions(TSNode root, std::string_view src, const Instead& instead, FileFacts& out, std::vector<ByteSpan>& bytes) {
  Cutter c{TreeText(src, "cpp", &instead), src, {}, {}, {}};
  c.walk(root, TSNode{}, {});
  std::ranges::stable_sort(c.defs, {}, [](const TreeDef& d) { return ts_node_start_point(d.whole).row; });
  out.rest = c.tree.rest(c.loose, c.taken);
  for (auto& d : c.defs) {
    const bool macro = d.fact.kind == "macro";
    const TSNode node = d.whole;
    auto f = c.tree.finish(std::move(d));
    if (macro) {  // the value of a macro is plain text to the parser
      const auto value = c.tree.text(field(node, "value"));
      std::vector<std::string> params;
      const TSNode list = field(node, "parameters");
      for (std::uint32_t i = 0; !ts_node_is_null(list) && i < ts_node_named_child_count(list); ++i) params.push_back(c.tree.text(ts_node_named_child(list, i)));
      auto is_param = [&](const std::string& word) { return std::ranges::find(params, word) != params.end(); };
      std::erase_if(f.uses, is_param);
      std::string word;
      char quote = 0;
      for (std::size_t i = 0; i <= value.size(); ++i) {
        const char ch = i < value.size() ? value[i] : ' ';
        if (quote != 0) {  // the words of a string are no names
          if (ch == '\\') ++i;
          else if (ch == quote) quote = 0;
          continue;
        }
        const bool digits = !word.empty() && word[0] >= '0' && word[0] <= '9';
        if (std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_' || (digits && ch == '\'')) {
          word += ch;
          continue;
        }
        if (ch == '"' || ch == '\'') quote = ch;
        if (!word.empty() && !digits && !is_param(word) && word != f.name) {
          auto& into = ch == '(' ? f.calls : f.uses;
          if (std::ranges::find(into, word) == into.end()) into.push_back(word);
        }
        word.clear();
      }
      std::ranges::sort(f.calls);
      std::ranges::sort(f.uses);
    }
    out.defs.push_back(std::move(f));
    bytes.push_back(TreeText::span(node));
  }
}

}  // namespace kk::analysis
