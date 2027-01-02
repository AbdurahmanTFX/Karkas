#include "rules.hpp"

#include <algorithm>
#include <cctype>
#include <fmt/format.h>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/signature.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"

namespace kk::analysis::rules {

namespace {

// D05: api changed after freeze.
void frozen_api(const CodeMap& m, const project::Block& b, CheckOutput& out) {
  if (m.facts.state == nullptr || (!b.external() && project::flat_block(m.schema.project, b))) return;
  auto fz = m.facts.state->frozen_api.find(b.id);
  auto cur = m.facts.api_hash.find(b.id);
  if (fz != m.facts.state->frozen_api.end() && cur != m.facts.api_hash.end() && fz->second != cur->second) {
    add(out, "D05", 'E', b.id, m.schema.project.dirs.api + "/ changed after it was frozen: contract change, needs approval", b.dir + "/" + m.schema.project.dirs.api, 0);
  }
}

// D04 of a classic script: each function of the card is named somewhere in its files.
void script_functions(const CodeMap& m, const project::Block& b, CheckOutput& out) {
  std::set<std::string> names;
  bool written = false;
  for (const auto& f : m.facts.files) {
    if (f.block != b.id || f.role == "test" || f.role == "mock") continue;
    written = written || !f.skeleton;
    for (const auto& n : identifiers_outside_comments(base::read_file(m.schema.root / f.path).value_or(""), f.path)) names.insert(base::to_ident(n));
  }
  for (const auto& p : b.ports) {
    if (p.dir == project::PortDir::Fn && written && !names.contains(p.name)) {
      add(out, "D04", 'E', b.id, fmt::format("fn {} of the card is nowhere in the files of the block", p.signature()), b.file, p.line);
    }
  }
}

const std::set<std::string>& builtin_types() {
  static const std::set<std::string> s = {
      "void", "bool", "char", "int", "long", "short", "float", "double", "unsigned", "signed", "const", "auto",
      "size_t", "ssize_t", "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t",
      "std", "string", "string_view", "vector", "span", "array", "map", "optional", "function", "byte", "path",
      "nullptr_t", "ptrdiff_t", "intptr_t", "uintptr_t", "char8_t", "char16_t", "char32_t", "wchar_t"};
  return s;
}

std::vector<std::string> type_identifiers(std::string_view type) {
  std::vector<std::string> out;
  std::string cur;
  auto flush = [&] {
    if (!cur.empty() && !builtin_types().contains(cur) && !(cur[0] >= '0' && cur[0] <= '9')) out.push_back(cur);
    cur.clear();
  };
  for (char c : type) {
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') {
      cur.push_back(c);
    } else {
      flush();
    }
  }
  flush();
  return out;
}

// D03: the types of the ports are declared in an api the block knows.
void port_types(const CodeMap& m, const project::Block& b, CheckOutput& out) {
  std::vector<std::string> sources = {b.id};
  for (const auto& u : b.uses) sources.push_back(u.target);
  for (const auto& x : m.schema.blocks) {
    if (x.kind == project::BlockKind::Shared && base::split(x.id, '.').back() == "types") sources.push_back(x.id);
  }
  auto check_type = [&](const std::string& type, std::vector<std::string> extra, const std::string& what, int line) {
    auto src = sources;
    src.insert(src.end(), extra.begin(), extra.end());
    for (const auto& id : type_identifiers(type)) {
      bool found = std::any_of(src.begin(), src.end(), [&](const std::string& s) { return m.declares_type(s, id); });
      if (!found) {
        // A language without declared types knows the types of a card only from comments: a hint, no error.
        add(out, "D03", m.untyped(b.id) ? 'W' : 'E', b.id, fmt::format("type '{}' of {} not found in {}/ of {}", id, what, m.schema.project.dirs.api, base::join(src, ", ")),
              b.file, line);
      }
    }
  };
  for (const auto& p : b.ports) {
    if (p.dir == project::PortDir::Fn) continue;
    std::vector<std::string> extra;
    if (p.from) extra.push_back(p.from->block);
    check_type(p.type, extra, fmt::format("{} {}", project::to_string(p.dir), p.name), p.line);
  }
}

// D04: fn in the card must exist in api/ (by name; parameter count is a soft check).
void functions(const CodeMap& m, const project::Block& b, CheckOutput& out) {
  for (const auto& p : b.ports) {
    if (p.dir != project::PortDir::Fn) continue;
    std::vector<const SymbolFact*> overloads;
    // Names are compared as KSL identifiers: imported C++ code keeps "ResolveCollision"
    // while the card says "resolve_collision".
    for (const auto* s : m.exported.at(b.id)) {
      if ((s->name == p.name || base::to_ident(s->name) == p.name) &&
          (s->kind == "method" || s->kind == "function" || s->kind == "command")) {
        overloads.push_back(s);
      }
    }
    if (overloads.empty()) {
      add(out, "D04", 'E', b.id, fmt::format("fn {} of the card is not declared in {}/", p.signature(), m.schema.project.dirs.api), b.file, p.line);
    } else if (std::none_of(overloads.begin(), overloads.end(), [&](const SymbolFact* s) {
                 // -1: the language does not say (a shell function or subcommand takes "$@").
                 return s->params < 0 || s->params == static_cast<int>(p.params.size());
               })) {
      add(out, "D04", 'W', b.id,
            fmt::format("fn {} takes {} parameter(s) in the card but {} in {}/", p.name, p.params.size(), overloads[0]->params, m.schema.project.dirs.api),
            b.file, p.line);
    } else if (!p.ret.empty()) {
      // The return type, in the card's form: a card saying "-> int" over a function returning int64_t
      // misleads every block that reads the card (ADR 0029). Only overloads whose signature is known count.
      // "std::" is left out on both sides: a card's size_t is the code's std::size_t.
      auto same_form = [](const std::string& t) { return base::replace_all(card_type(t), "std::", ""); };
      std::vector<std::string> code_rets;
      std::vector<std::string> forms;
      for (const auto* s : overloads) {
        if (s->signature.empty()) continue;
        auto ret = card_type(decode_signature(s->signature).ret);
        code_rets.push_back(ret.empty() ? std::string("void") : ret);
        forms.push_back(same_form(code_rets.back()));
      }
      if (!code_rets.empty() && std::find(forms.begin(), forms.end(), same_form(p.ret)) == forms.end()) {
        add(out, "D04", 'W', b.id, fmt::format("fn {} returns {} in the card but {} in the code", p.name, p.ret, code_rets[0]), b.file,
              p.line);
      }
    }
  }
}

// Written in C/C++, where other blocks include its header: without one they do not build. Nobody includes an entry block, and
// imported code has a layout of its own.
bool needs_header(const CodeMap& m, const project::Block& b) {
  return b.kind != project::BlockKind::Entry && !b.external() && std::ranges::any_of(m.facts.files, [&](const CodeFile& f) {
    const auto* lang = f.block == b.id && f.role == "impl" && !f.skeleton ? project::language_of(f.path) : nullptr;
    return lang != nullptr && lang->id == "cpp";
  });
}

// D04 of such a block without one: a line for all functions of its card, what is missing is the header (T-0006).
void missing_header(const CodeMap& m, const project::Block& b, CheckOutput& out) {
  std::vector<std::string> names;
  int line = 0;
  for (const auto& p : b.ports) {
    if (p.dir != project::PortDir::Fn) continue;
    if (names.empty()) line = p.line;
    names.push_back(p.name + "()");
  }
  if (names.empty()) return;
  add(out, "D04", 'E', b.id, fmt::format("the block has code, but no header in {}/ declares {} of its card", m.schema.project.dirs.api, base::join(names, ", ")), b.file, line);
}

}  // namespace

void cards(CodeMap& m, CheckOutput& out) {
  for (const auto& b : m.schema.blocks) {
    if (!b.has_code() || b.box != project::Box::None) continue;
    frozen_api(m, b, out);
    // A classic script shows nothing a module would export: its block is asked only whether a function of the card is
    // named in its code at all (docs/adr/0086).
    const auto shown = m.exported.find(b.id);
    const bool exports_code = shown != m.exported.end() &&
                              std::any_of(shown->second.begin(), shown->second.end(), [](const SymbolFact* s) { return s->kind != "alias"; });
    if (!exports_code && project::is_page_project(m.schema.project) && m.untyped(b.id) && (b.language.empty() || b.language == "javascript")) {
      script_functions(m, b, out);
      continue;
    }
    if (m.has_api(b.id)) {
      port_types(m, b, out);
      functions(m, b, out);
    } else if (needs_header(m, b)) {  // else its api is not written yet (design)
      port_types(m, b, out);
      missing_header(m, b, out);
    }
  }
}

}  // namespace kk::analysis::rules
