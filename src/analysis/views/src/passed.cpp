#include "passed.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/project/handed.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

namespace {

bool word(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$'; }

// The keys "name: { a, b: { c } }" of a text gives to `name`: a, b.
std::vector<std::string> keys_of(std::string_view text, std::string_view name) {
  std::vector<std::string> out;
  if (name.empty()) return out;
  for (auto at = text.find(name); at != std::string_view::npos; at = text.find(name, at + 1)) {
    auto i = at + name.size();
    if (at > 0 && word(text[at - 1])) continue;
    while (i < text.size() && text[i] == ' ') ++i;
    if (i >= text.size() || text[i] != ':') continue;
    i = text.find_first_not_of(' ', i + 1);
    if (i == std::string_view::npos || text[i] != '{') continue;
    int depth = 0;
    std::string key;
    bool named = false;  // its name is over: what it holds follows
    for (; i < text.size(); ++i) {
      const char c = text[i];
      const bool opens = c == '{' || c == '[' || c == '(', closes = c == '}' || c == ']' || c == ')';
      if (opens) ++depth;
      if (depth == 1 && !opens && !closes) {
        if (word(c) && !named) key += c;
        else if (!key.empty() && c != ',') named = true;
      }
      if (closes) --depth;
      if ((c == ',' && depth == 1) || depth == 0) {
        if (!key.empty()) out.push_back(key);
        key.clear();
        named = false;
      }
      if (depth == 0) break;
    }
  }
  return out;
}

// The block as if its functions took the parts of their parameters: draw(model) with "model: { shift }" takes `shift`.
project::Block of_parts(const project::Block& b) {
  project::Block out = b;
  out.notes.clear();
  std::erase_if(out.ports, [](const project::Port& p) { return p.dir != project::PortDir::Fn; });
  for (auto& p : out.ports) {
    std::vector<std::string> parts;
    for (const auto& param : p.params) {
      const auto colon = param.find(':');
      const auto type = colon == std::string::npos ? std::string() : std::string(base::trim(std::string_view(param).substr(colon + 1)));
      for (const auto& name : {project::param_name(param), type}) {
        for (const auto& n : b.notes) {
          for (auto& k : keys_of(n.text, name)) parts.push_back(project::param_name(param) + "." + k);
        }
      }
    }
    p.params = std::move(parts);
  }
  return out;
}

}  // namespace

std::vector<Passed> passed_data(const project::Schema& schema) {
  std::vector<Passed> out;
  for (const auto& b : schema.blocks) {  // a block of the library says it itself (docs/adr/0123)
    const auto from = b.from_shop();
    if (!from) continue;
    for (const auto& id : from->takes) {
      if (schema.find(id) != nullptr) out.push_back({id, b.id, fmt::format("{} -> {}", id, b.id)});
    }
  }
  if (!project::shapes_on_cards(schema.project)) return out;
  const auto add = [&](const project::Block& b, const project::Handed& h, const std::string& param) {
    Passed p{h.source, b.id, fmt::format("{}:{} -> {}:{}({})", h.source, h.source_fn, b.id, h.fn, param)};
    if (std::ranges::none_of(out, [&](const Passed& o) { return o.ends == p.ends; })) out.push_back(std::move(p));
  };
  for (const auto& b : schema.blocks) {
    if (!b.has_code() || b.kind == project::BlockKind::Entry) continue;
    for (const auto& h : project::handed_data(schema, b)) add(b, h, h.param);
    const auto parts = of_parts(b);
    if (std::ranges::all_of(parts.ports, [](const project::Port& p) { return p.params.empty(); })) continue;
    for (const auto& h : project::handed_data(schema, parts)) {
      std::string whole = h.param;
      for (const auto& p : parts.ports) {
        const auto it = p.name == h.fn ? std::ranges::find_if(p.params, [&](const std::string& x) { return x.ends_with("." + h.param); }) : p.params.end();
        if (it != p.params.end()) whole = *it;
      }
      add(b, h, whole);
    }
  }
  return out;
}

}  // namespace kk::analysis
