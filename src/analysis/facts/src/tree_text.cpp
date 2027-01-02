#include <algorithm>
#include <cstring>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "definitions.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/text.hpp"

namespace kk::analysis {

// What a definition names, gathered while its nodes are walked.
struct Names {
  std::set<std::string> calls, uses, locals, writes;
};

namespace {

std::string_view type_of(TSNode n) { return ts_node_is_null(n) ? std::string_view() : ts_node_type(n); }
TSNode field(TSNode n, std::string_view name) { return ts_node_child_by_field_name(n, name.data(), static_cast<std::uint32_t>(name.size())); }
bool is_comment(std::string_view t) { return t == "comment" || t == "line_comment" || t == "block_comment"; }
// The insides of a string are no tokens of their own.
bool is_string(std::string_view t) { return t == "string_literal" || t == "raw_string_literal" || t == "char_literal" || t == "string" || t == "system_lib_string" || t == "character_literal" || t == "regex"; }

// Is the node inside one of the holes (sorted, none inside another)?
bool in_hole(TSNode n, const std::vector<ByteSpan>& holes) {
  if (holes.empty()) return false;
  const auto from = ts_node_start_byte(n), to = ts_node_end_byte(n);
  const auto after = std::ranges::upper_bound(holes, from, {}, &ByteSpan::first);
  return after != holes.begin() && to <= std::prev(after)->second && to > from;
}

bool word_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || (static_cast<unsigned char>(c) & 0x80U) != 0; }

void push_children(TSNode n, std::vector<TSNode>& next) {
  for (auto i = ts_node_child_count(n); i > 0; --i) next.push_back(ts_node_child(n, i - 1));
}

// The name a declarator introduces: past pointers, references, arrays, initial values.
TSNode declared(TSNode d) {
  for (int depth = 0; depth < 10 && !ts_node_is_null(d); ++depth) {
    const auto t = type_of(d);
    if (t == "identifier" || t == "structured_binding_declarator") return d;
    if (t == "qualified_identifier") return member_pointer(d);
    TSNode inner = field(d, "declarator");
    if (ts_node_is_null(inner) && ts_node_named_child_count(d) > 0) inner = ts_node_named_child(d, ts_node_named_child_count(d) - 1);
    d = inner;
  }
  return TSNode{};
}

// What an assignment changes: x of x = 1, x.a[2] += 1, *x = 1, x++; no node when `n` assigns nothing.
TSNode assigned(TSNode n) {
  const auto t = type_of(n);
  const bool assigns = t == "assignment_expression" || t == "augmented_assignment_expression" || t == "compound_assignment_expr" || t == "update_expression";
  if (!assigns) return TSNode{};
  TSNode x = field(n, t == "update_expression" ? "argument" : "left");
  if (ts_node_is_null(x) && ts_node_named_child_count(n) > 0) x = ts_node_named_child(n, 0);
  for (int depth = 0; depth < 20 && !ts_node_is_null(x); ++depth) {
    const auto k = type_of(x);
    if (k == "identifier" || k == "qualified_identifier") return x;
    TSNode inner{};
    for (std::string_view f : {"argument", "object", "value", "array"}) {
      if (ts_node_is_null(inner)) inner = field(x, f);
    }
    x = ts_node_is_null(inner) && ts_node_named_child_count(x) > 0 ? ts_node_named_child(x, 0) : inner;
  }
  return TSNode{};
}

}  // namespace

const Instead::Parameters* Instead::old_head(TSNode parameters) const {
  const auto it = ts_node_is_null(parameters) ? old_heads.end() : old_heads.find(ts_node_start_byte(parameters));
  return it == old_heads.end() ? nullptr : &it->second;
}

TSNode member_pointer(TSNode d) {
  while (type_of(d) == "qualified_identifier") d = field(d, "name");
  if (type_of(d) != "pointer_type_declarator") return TSNode{};
  while (!ts_node_is_null(d) && type_of(d) != "type_identifier") d = field(d, "declarator");
  return d;
}

bool loses_operator(TSNode name) {
  if (!ts_node_has_error(name)) return false;
  for (std::uint32_t i = 0; i < ts_node_child_count(name); ++i) {
    const auto c = ts_node_child(name, i);
    if (type_of(c) == "ERROR" && type_of(ts_node_named_child(c, 0)) == "operator_name") return true;
  }
  return false;
}

std::string TreeText::text(TSNode n) const {
  if (ts_node_is_null(n)) return {};
  const auto [from, to] = span(n);
  return to > src_.size() || from > to ? std::string() : std::string(src_.substr(from, to - from));
}

const std::string* TreeText::block_macro(std::string_view name) const {
  if (instead_ == nullptr || !name.starts_with('$')) return nullptr;
  const auto it = instead_->blocks.find(name);
  return it == instead_->blocks.end() ? nullptr : &it->second;
}

void TreeText::tokens(TSNode start, const std::vector<ByteSpan>& holes, std::string_view own, std::string& out, bool* named) const {
  std::vector<TSNode> open{start};
  while (!open.empty()) {
    const TSNode n = open.back();
    open.pop_back();
    const auto t = type_of(n);
    if (is_comment(t) || in_hole(n, holes)) continue;
    if (ts_node_child_count(n) > 0 && !is_string(t)) {
      push_children(n, open);
      continue;
    }
    const auto [from, to] = span(n);
    if (to <= from || to > src_.size()) continue;
    auto s = base::trim(src_.substr(from, to - from));
    if (s.empty()) continue;
    if (const auto* macro = block_macro(s); macro != nullptr) s = *macro;
    if (named != nullptr && (word_start(s[0]) || is_string(t) || (s[0] >= '0' && s[0] <= '9'))) *named = true;
    out += s == own && !own.empty() ? std::string_view("\x02") : s;
    out += '\x1f';
  }
}

// A name of C or C++ in the walk of one definition; the nodes to look at next go to `next`.
void TreeText::cpp_names(TSNode n, Names& into, std::vector<TSNode>& next) const {
  const auto t = type_of(n);
  auto scope_of = [&](TSNode q) {  // "a::b" of a::b::c
    std::string out;
    while (type_of(q) == "qualified_identifier") {
      const auto s = text(field(q, "scope"));
      if (!s.empty()) out += (out.empty() ? "" : "::") + s.substr(0, s.find('<'));
      if (loses_operator(q)) out.clear();
      q = field(q, "name");
    }
    return std::pair(out, q);
  };
  auto last_of = [](TSNode x) {  // f of f<int> and of template f<int>
    if (type_of(x) == "dependent_name" && ts_node_named_child_count(x) > 0) x = ts_node_named_child(x, 0);
    const auto k = type_of(x);
    return k == "template_method" || k == "template_function" ? field(x, "name") : x;
  };
  auto template_args = [&](TSNode from) {
    std::vector<TSNode> open{from};
    while (!open.empty()) {
      const TSNode x = open.back();
      open.pop_back();
      if (type_of(x) == "template_argument_list") push_children(x, next);
      else if (!ts_node_is_null(x)) push_children(x, open);
    }
  };
  if (t == "call_expression") {
    TSNode f = field(n, "function");
    const auto ft = type_of(f);
    if (ft == "identifier") {
      into.calls.insert(text(f));
    } else if (ft == "field_expression") {
      const auto [scope, last] = scope_of(field(f, "field"));
      const auto name = text(last_of(last));
      template_args(field(f, "field"));
      TSNode object = field(f, "argument");
      if (scope.empty()) into.calls.insert((type_of(object) == "this" ? "this." : ".") + name);
      else if (scope != "std" && !scope.starts_with("std::")) into.calls.insert(scope + "::" + name);  // this->Base::name(): of that class, not of its own
      next.push_back(object);
    } else if (ft == "qualified_identifier" || ft == "template_function") {
      const auto [scope, last] = scope_of(f);
      const auto name = text(last_of(last));
      if (scope != "std" && !scope.starts_with("std::")) into.calls.insert(scope.empty() ? name : scope + "::" + name);
      template_args(f);
    } else if (!ts_node_is_null(f)) {
      next.push_back(f);
    }
    if (TSNode a = field(n, "arguments"); !ts_node_is_null(a)) next.push_back(a);
    return;
  }
  if (t == "attribute_declaration" || t == "attribute_specifier") return;  // [[nodiscard]]
  if (t == "qualified_identifier") {
    const auto [scope, last] = scope_of(n);
    if (scope != "std" && !scope.starts_with("std::")) {
      for (const auto& part : base::split(scope, ':')) into.uses.insert(part);
      const auto lt = type_of(last);
      if (lt == "identifier" || lt == "type_identifier") into.uses.insert(text(last));
      else if (lt == "template_type" || lt == "template_function") into.uses.insert(text(field(last, "name")));
    }
    template_args(n);
    return;
  }
  if (t == "identifier" || t == "type_identifier" || t == "namespace_identifier" || t == "field_identifier") {
    const auto name = text(n);
    const auto* macro = block_macro(name);
    if (macro != nullptr) into.uses.insert(*macro);
    else if (t != "field_identifier") into.uses.insert(name);
    return;
  }
  if (const auto* old = t == "parameter_list" && instead_ != nullptr ? instead_->old_head(n) : nullptr; old != nullptr) {
    for (const auto& p : *old) into.locals.insert(p.second);
  }
  if (t == "type_parameter_declaration" || t == "optional_type_parameter_declaration") {
    for (std::uint32_t i = 0; i < ts_node_named_child_count(n); ++i) {
      if (type_of(ts_node_named_child(n, i)) == "type_identifier") {
        into.locals.insert(text(ts_node_named_child(n, i)));
        break;
      }
    }
  }
  for (std::uint32_t i = 0; i < ts_node_child_count(n); ++i) {
    const char* f = ts_node_field_name_for_child(n, i);
    if (f == nullptr || std::strcmp(f, "declarator") != 0) continue;
    const TSNode d = declared(ts_node_child(n, i));
    if (type_of(d) == "identifier" || type_of(d) == "type_identifier") {
      into.locals.insert(text(d));
    } else if (!ts_node_is_null(d)) {
      for (std::uint32_t k = 0; k < ts_node_named_child_count(d); ++k) into.locals.insert(text(ts_node_named_child(d, k)));
    }
  }
  push_children(n, next);
}

// The same for TypeScript, Rust and Java.
void TreeText::other_names(TSNode n, Names& into, std::vector<TSNode>& next) const {
  const auto t = type_of(n);
  auto on = [&](TSNode object, const std::string& name) {
    const auto o = type_of(object);
    if (o == "this" || o == "self") into.calls.insert("this." + name);
    else if (o == "identifier") into.calls.insert(text(object) + "." + name);
    else into.calls.insert("." + name);
    if (!ts_node_is_null(object)) next.push_back(object);
  };
  auto rest_of = [&](std::initializer_list<std::string_view> fields) {
    for (auto f : fields) {
      if (TSNode x = field(n, f); !ts_node_is_null(x)) next.push_back(x);
    }
  };
  if (t == "call_expression" || t == "new_expression") {
    TSNode f = field(n, t == "new_expression" ? "constructor" : "function");
    if (type_of(f) == "generic_function") f = field(f, "function");
    const auto ft = type_of(f);
    if (ft == "identifier") into.calls.insert(text(f));
    else if (ft == "member_expression") on(field(f, "object"), text(field(f, "property")));
    else if (ft == "field_expression") on(field(f, "value"), text(field(f, "field")));
    else if (ft == "scoped_identifier") {
      auto path = text(field(f, "path"));
      if (path != "std" && !path.starts_with("std::")) into.calls.insert(path.substr(0, path.find('<')) + "::" + text(field(f, "name")));
    } else if (!ts_node_is_null(f)) next.push_back(f);
    rest_of({"arguments", "type_arguments"});
    return;
  }
  if (t == "method_invocation") {
    TSNode object = field(n, "object");
    if (ts_node_is_null(object)) into.calls.insert(text(field(n, "name")));
    else on(object, text(field(n, "name")));
    rest_of({"arguments"});
    return;
  }
  if (t == "macro_invocation") into.calls.insert(text(field(n, "macro")));
  if (t == "identifier" || t == "type_identifier" || t == "shorthand_property_identifier") {
    into.uses.insert(text(n));
    return;
  }
  // Names that only mean something inside: variables, parameters, bindings of a loop.
  for (std::string_view f : {"name", "pattern", "left", "parameter"}) {
    TSNode d = field(n, f);
    if (ts_node_is_null(d) || (f == "name" && t != "variable_declarator" && t != "formal_parameter" && t != "catch_formal_parameter" && t != "enhanced_for_statement" && t != "resource")) continue;
    if (f == "left" && t != "for_in_statement") continue;
    std::vector<TSNode> open{d};
    while (!open.empty()) {
      const TSNode x = open.back();
      open.pop_back();
      if (type_of(x) == "identifier" || type_of(x) == "shorthand_property_identifier_pattern") into.locals.insert(text(x));
      for (std::uint32_t i = 0; i < ts_node_named_child_count(x); ++i) {
        const auto ct = type_of(ts_node_named_child(x, i));
        if (ct != "type_identifier" && ct != "type_annotation" && ct != "scoped_identifier") open.push_back(ts_node_named_child(x, i));
      }
    }
  }
  push_children(n, next);
}

void TreeText::names(TSNode start, const std::vector<ByteSpan>& holes, DefFact& out, std::string_view own) const {
  Names found;
  std::vector<TSNode> open{start};
  while (!open.empty()) {
    const TSNode n = open.back();
    open.pop_back();
    if (is_comment(type_of(n)) || is_string(type_of(n)) || in_hole(n, holes)) continue;
    if (TSNode x = assigned(n); !ts_node_is_null(x)) {
      while (type_of(x) == "qualified_identifier") x = field(x, "name");
      found.writes.insert(text(x));
    }
    if (lang_ == "cpp") cpp_names(n, found, open);
    else other_names(n, found, open);
  }
  found.locals.insert(std::string(own));
  static const std::set<std::string, std::less<>> kNoCall = {"", "static_cast", "dynamic_cast", "const_cast", "reinterpret_cast", "noexcept"};
  for (const auto& c : found.calls) {
    if (!kNoCall.contains(c) && !found.locals.contains(c)) out.calls.push_back(c);
  }
  static const std::set<std::string, std::less<>> kNoise = {"", "std", "string", "string_view", "size_t", "self", "Self", "this", "auto"};
  for (const auto& u : found.uses) {
    if (!kNoise.contains(u) && !found.locals.contains(u)) out.uses.push_back(u);
  }
  for (const auto& w : found.writes) {
    if (!kNoise.contains(w) && !found.locals.contains(w)) out.writes.push_back(w);
  }
}

DefFact TreeText::finish(TreeDef d) const {
  auto& f = d.fact;
  std::ranges::sort(d.holes);
  const auto from = ts_node_start_point(d.heads.empty() ? d.whole : d.heads.front()), to = ts_node_end_point(d.whole);
  f.from = static_cast<int>(from.row) + 1;
  f.to = static_cast<int>(to.row) + (to.column == 0 && to.row > from.row ? 0 : 1);
  std::string code;
  for (const auto& h : d.heads) tokens(h, {}, {}, code, nullptr);
  tokens(d.whole, d.holes, d.own, code, nullptr);
  f.hash = base::xxh3_hex(code);
  names(d.whole, d.holes, f, d.own);
  for (const auto& u : d.also_uses) {
    if (!u.empty() && std::ranges::find(f.uses, u) == f.uses.end()) f.uses.push_back(u);
  }
  std::ranges::sort(f.uses);
  std::string own_text;  // without the holes, for the strings in it
  auto at = ts_node_start_byte(d.whole);
  for (const auto& [a, b] : d.holes) {
    if (a > at) own_text += src_.substr(at, a - at);
    at = std::max(at, b);
  }
  if (const auto end = ts_node_end_byte(d.whole); end > at && end <= src_.size()) own_text += src_.substr(at, end - at);
  f.flows = shared_flows(own_text);
  return std::move(f);
}

std::string TreeText::rest(const std::vector<TSNode>& nodes, const std::vector<ByteSpan>& taken) const {
  std::string code;
  bool named = false;
  std::uint32_t done = 0;
  for (const auto& n : nodes) {
    if (ts_node_end_byte(n) <= done) continue;
    tokens(n, taken, {}, code, &named);
    done = ts_node_end_byte(n);
  }
  return named ? base::xxh3_hex(code) : std::string();
}

}  // namespace kk::analysis
