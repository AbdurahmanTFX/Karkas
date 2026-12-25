#include "kk/project/handed.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::project {

namespace {

// "pigMask", "pig_mask" -> pig, mask; the last word in the singular, so that `tool` is one of `tools`.
std::vector<std::string> words_of(std::string_view name) {
  std::vector<std::string> out;
  std::string cur;
  for (std::size_t i = 0; i <= name.size(); ++i) {
    const char c = i < name.size() ? name[i] : '_';
    const bool letter = std::isalnum(static_cast<unsigned char>(c)) != 0;
    const bool hump = letter && std::isupper(static_cast<unsigned char>(c)) != 0 && i > 0 && std::islower(static_cast<unsigned char>(name[i - 1])) != 0;
    if (!letter || hump) {
      if (!cur.empty()) out.push_back(std::move(cur));
      cur.clear();
    }
    if (letter) cur.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  if (!out.empty()) {
    auto& w = out.back();
    if (w.size() > 3 && w.ends_with("ies")) w.replace(w.size() - 3, 3, "y");
    else if (w.size() > 2 && w.ends_with('s') && !w.ends_with("ss")) w.pop_back();
  }
  return out;
}

bool is_data(std::string_view ret) {
  static const std::set<std::string, std::less<>> kPlain = {"",      "void",  "none",  "null",   "undefined", "bool", "boolean", "int",
                                                            "integer", "float", "double", "number", "string",    "str",  "text"};
  return !kPlain.contains(base::to_lower(base::trim(ret)));
}

// The notes of the card say it in words: "labels: what content:texts returns" - the nearest parameter named before the reference.
void noted(const Schema& schema, const Block& b, std::vector<Handed>& out) {
  auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
  for (const auto& note : b.notes) {
    const std::string& text = note.text;
    std::pair<std::string, std::string> last;  // the function and its parameter
    for (std::size_t i = 0; i < text.size();) {
      if (!word(text[i])) {
        ++i;
        continue;
      }
      std::size_t end = i;
      while (end < text.size() && (word(text[end]) || (text[end] == '.' && end + 1 < text.size() && word(text[end + 1])))) ++end;
      const auto name = text.substr(i, end - i);
      const auto* o = end + 1 < text.size() && text[end] == ':' && word(text[end + 1]) ? schema.find(name) : nullptr;
      if (o != nullptr && o->id != b.id && o->has_code() && o->kind != BlockKind::Entry) {
        std::size_t stop = end + 1;
        while (stop < text.size() && word(text[stop])) ++stop;
        const auto* f = o->port(text.substr(end + 1, stop - end - 1));
        if (f != nullptr && f->dir == PortDir::Fn && is_data(f->ret) && !last.first.empty()) out.push_back({last.first, last.second, o->id, f->name, f->ret});
        i = stop;
        continue;
      }
      for (const auto& p : b.ports) {
        if (p.dir != PortDir::Fn) continue;
        for (const auto& param : p.params) {
          if (param_name(param) == name && last.second != name) last = {p.name, name};
        }
      }
      i = end;
    }
  }
}

// `name` is what `maker` is called, or the end of it: mask of pig_mask.
bool ends_like(const std::vector<std::string>& name, const std::vector<std::string>& maker) {
  return !name.empty() && name.size() <= maker.size() && std::equal(name.rbegin(), name.rend(), maker.rbegin());
}

}  // namespace

std::string param_name(std::string_view param) {
  auto s = param.substr(0, param.find_first_of(":="));
  s = base::trim(s);
  while (!s.empty() && (s.back() == '?' || s.back() == ']' || s.back() == '[')) s.remove_suffix(1);
  auto begin = s.size();
  while (begin > 0 && (std::isalnum(static_cast<unsigned char>(s[begin - 1])) != 0 || s[begin - 1] == '_' || s[begin - 1] == '$')) --begin;
  return std::string(s.substr(begin));
}

std::vector<Handed> handed_data(const Schema& schema, const Block& b) {
  std::vector<Handed> out;
  if (!b.has_code() || b.kind == BlockKind::Entry) return out;
  const auto links = schema.links();
  auto uses = [&](const Block& user, const std::string& id) {
    return user.kind == BlockKind::Entry ||
           std::any_of(links.begin(), links.end(), [&](const LinkInfo& l) {
             return (l.src_block == user.id && l.dst_block == id) || (l.kind == LinkKind::Data && l.dst_block == user.id && l.src_block == id);
           });
  };
  noted(schema, b, out);
  const std::size_t said = out.size();  // these are named by the human or the architect, the rest is found by name
  static const std::set<std::string, std::less<>> kMakers = {"create", "init", "make", "new", "start", "load", "list", "all", "get", "items", "data"};
  for (const auto& o : schema.blocks) {
    if (o.id == b.id || !o.has_code() || o.kind == BlockKind::Entry) continue;
    const bool meet = std::any_of(schema.blocks.begin(), schema.blocks.end(), [&](const Block& u) {
      return u.id != b.id && u.id != o.id && u.has_code() && uses(u, b.id) && uses(u, o.id);
    });
    if (!meet) continue;
    const auto block_words = words_of(last_segment(o.id));
    for (const auto& p : b.ports) {
      if (p.dir != PortDir::Fn) continue;
      for (const auto& param : p.params) {
        const auto name = param_name(param);
        const auto wanted = words_of(name);
        for (const auto& f : o.ports) {
          if (f.dir != PortDir::Fn || !is_data(f.ret)) continue;
          if (!ends_like(wanted, words_of(f.name)) && !(kMakers.contains(f.name) && ends_like(wanted, block_words))) continue;
          Handed h{p.name, name, o.id, f.name, f.ret};
          if (std::find(out.begin(), out.end(), h) == out.end()) out.push_back(std::move(h));
        }
      }
    }
  }
  // tools is what tools() gives, though apply_tool() of another block returns something too.
  auto whole = [&](const Handed& h) { return words_of(h.param) == words_of(h.source_fn); };
  std::vector<Handed> kept;
  for (std::size_t i = 0; i < out.size(); ++i) {
    const auto& h = out[i];
    const bool noted_param = std::any_of(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(said), [&](const Handed& o) { return o.param == h.param; });
    const bool better = std::any_of(out.begin(), out.end(), [&](const Handed& o) { return o.param == h.param && whole(o); });
    if (i < said || (!noted_param && (whole(h) || !better))) kept.push_back(h);
  }
  out = std::move(kept);
  return out;
}

std::vector<std::string> shape_notes(const Block& block, const Handed& h) {
  const auto fn = words_of(h.source_fn), param = words_of(h.param);
  std::vector<std::string> out;
  auto look = [&](const std::string& text) {
    if (!base::contains(text, "{") && !base::contains(base::to_lower(text), "key")) return;
    std::string cur;
    for (std::size_t i = 0; i <= text.size(); ++i) {
      const char c = i < text.size() ? text[i] : ' ';
      if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_') {
        cur.push_back(c);
        continue;
      }
      if (const auto w = words_of(cur); !w.empty() && (w == fn || w == param)) {
        out.push_back(text);
        return;
      }
      cur.clear();
    }
  };
  for (const auto& t : block.notes) look(t.text);
  for (const auto& t : block.invs) look(t.text);
  return out;
}

bool shapes_on_cards(const Project& p) {
  static const std::set<std::string, std::less<>> kUntyped = {"javascript", "python", "ruby", "lua",    "perl",    "php",
                                                              "r",          "julia",  "elixir", "erlang", "clojure"};
  if (!flat_blocks(p)) return false;
  const auto langs = project_languages(p);
  return std::any_of(langs.begin(), langs.end(), [](const Language* l) { return kUntyped.contains(l->id); });
}

}  // namespace kk::project
