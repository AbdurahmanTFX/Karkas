// TypeScript, Rust and Java cut into definitions.
#include <algorithm>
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

// What wraps a definition and belongs to it: `const add = ...;` with its export.
TSNode wrapped(TSNode n) {
  if (type_of(n) == "variable_declarator") {
    TSNode p = ts_node_parent(n);
    int count = 0;
    for (std::uint32_t i = 0; i < ts_node_named_child_count(p); ++i) count += type_of(ts_node_named_child(p, i)) == "variable_declarator" ? 1 : 0;
    if (count != 1) return n;
    n = p;
  }
  TSNode p = ts_node_parent(n);
  return type_of(p) == "export_statement" ? p : n;
}

// Rust writes #[test] and #[derive(...)] as items of their own before the one they are about.
std::vector<TSNode> attributes(TSNode n) {
  std::vector<TSNode> out;
  for (TSNode p = ts_node_prev_named_sibling(n); type_of(p) == "attribute_item"; p = ts_node_prev_named_sibling(p)) out.push_back(p);
  std::ranges::reverse(out);
  return out;
}

std::string kind_of(const TagDef& d) {
  static constexpr std::string_view kPrototypes[] = {"function_signature", "method_signature", "abstract_method_signature", "function_signature_item"};
  if (d.kind == "var") return "data";
  if (d.kind != "function" && d.kind != "method") return "type";
  if (std::ranges::find(kPrototypes, type_of(d.node)) != std::end(kPrototypes)) return "declaration";
  if (type_of(d.node) == "method_declaration" && ts_node_is_null(field(d.node, "body"))) return "declaration";
  return "function";
}

bool is_import(TSNode n) {
  const auto t = type_of(n);
  if (t == "import_statement" || t == "use_declaration" || t == "import_declaration" || t == "package_declaration" || t == "extern_crate_declaration") return true;
  if (t == "export_statement") return !ts_node_is_null(field(n, "source"));
  return t == "mod_item" && ts_node_is_null(field(n, "body"));
}

}  // namespace

void tag_definitions(TSNode root, std::string_view src, std::string_view lang, std::vector<TagDef> found, FileFacts& out) {
  const TreeText tree(src, lang);
  const std::string_view between = lang == "rust" ? "::" : ".";
  if (lang == "typescript") {  // the constants of the file: no symbols, but code of their own
    for (std::uint32_t i = 0; i < ts_node_named_child_count(root); ++i) {
      TSNode n = ts_node_named_child(root, i);
      if (type_of(n) == "export_statement") n = field(n, "declaration");
      if (type_of(n) != "lexical_declaration" && type_of(n) != "variable_declaration") continue;
      for (std::uint32_t k = 0; k < ts_node_named_child_count(n); ++k) {
        TSNode v = ts_node_named_child(n, k);
        const bool known = std::ranges::any_of(found, [&](const TagDef& d) { return ts_node_eq(d.node, v); });
        if (!known && type_of(v) == "variable_declarator" && type_of(field(v, "name")) == "identifier") found.push_back({v, tree.text(field(v, "name")), {}, "var"});
      }
    }
  }
  std::vector<TreeDef> defs;
  for (const auto& d : found) {
    if (d.own.empty()) continue;
    TreeDef t;
    t.whole = wrapped(d.node);
    if (lang == "rust") t.heads = attributes(t.whole);
    t.own = d.own;
    t.fact.name = d.owner.empty() ? d.own : d.owner + std::string(between) + d.own;
    t.fact.kind = kind_of(d);
    if (!d.owner.empty()) t.also_uses.push_back(d.owner);
    defs.push_back(std::move(t));
  }
  auto span_of = [](const TreeDef& d) {
    auto s = TreeText::span(d.whole);
    if (!d.heads.empty()) s.first = ts_node_start_byte(d.heads.front());
    return s;
  };
  std::ranges::stable_sort(defs, [&](const TreeDef& a, const TreeDef& b) {
    const auto x = span_of(a), y = span_of(b);
    return x.first != y.first ? x.first < y.first : x.second > y.second;
  });
  // What lies in a function is the function's; what lies in a type stands for itself.
  std::vector<ByteSpan> taken;
  std::vector<std::size_t> open, kept;
  for (std::size_t i = 0; i < defs.size(); ++i) {
    const auto s = span_of(defs[i]);
    while (!open.empty() && span_of(defs[open.back()]).second < s.second) open.pop_back();
    if (!open.empty()) {
      auto& outer = defs[open.back()];
      if (outer.fact.kind != "type" || span_of(outer) == s) continue;
      outer.holes.push_back(s);
    } else {
      taken.push_back(s);
    }
    kept.push_back(i);
    open.push_back(i);
  }
  std::vector<TSNode> loose;
  for (std::uint32_t i = 0; i < ts_node_child_count(root); ++i) {
    if (!is_import(ts_node_child(root, i))) loose.push_back(ts_node_child(root, i));
  }
  out.rest = tree.rest(loose, taken);
  for (const auto i : kept) out.defs.push_back(tree.finish(std::move(defs[i])));
}

}  // namespace kk::analysis
