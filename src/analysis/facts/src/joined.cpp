// The facts of the texts of one file, each with other branches of its #ifs, made one.
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "conditions.hpp"
#include "cpp_tokens.hpp"
#include "definitions.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/text.hpp"

namespace kk::analysis {

namespace {

void add(std::vector<std::string>& to, const std::vector<std::string>& more, bool sorted) {
  for (const auto& x : more) {
    if (std::ranges::find(to, x) == to.end()) to.push_back(x);
  }
  if (sorted) std::ranges::sort(to);
}

struct Joined {
  DefFact fact;
  ByteSpan bytes;
  std::size_t way = 0;  // the last text it was in
  bool whole = true;  // in one of them the parser followed all of it
  std::pair<std::size_t, std::size_t> said;  // where its name comes from: which of the read, and which of its definitions
  std::vector<std::size_t> texts;  // it was in
};

// What stands in `of` and in none of `holes`, without comments and with `own` left out: the hash of code that no single text has as it is.
struct Hashed {
  std::string tokens;
  bool code = false;  // more than lines of the preprocessor
};
void add_code(Hashed& out, std::string_view code, const ByteSpan& of, std::vector<ByteSpan> holes, std::string_view own, bool only_lines = false) {
  std::ranges::sort(holes);
  auto hole = holes.begin();
  Tokens in(code);
  in.go(of.first);
  for (Token t = in.next(true); t.kind != 0 && t.from < of.second; t = in.next(true)) {
    while (hole != holes.end() && hole->second <= t.from) ++hole;
    if (hole != holes.end() && hole->first <= t.from) {
      in.go(hole->second);
      continue;
    }
    if (only_lines && t.kind != '#') continue;
    const auto said = code.substr(t.from, t.to - t.from);
    if (t.kind == '#') out.tokens += base::join(base::split_ws(without_comments(said)), " ");
    else if (t.kind == 'w' && said == own) out.tokens += '\x02';
    else out.tokens += said;
    out.tokens += '\x1f';
    out.code = out.code || t.kind != '#';
  }
}

bool meet(const DefFact& a, int from, int to) { return a.from <= to && from <= a.to; }

std::string_view last_part(std::string_view name) { return name.substr(name.rfind(':') + 1); }

// What another text says of the same definition.
void merge(Joined& j, const DefFact& d, const ByteSpan& bytes, bool whole) {
  auto& f = j.fact;
  if (whole || !j.whole) {  // where the parser lost its way the end of a function is a guess
    f.from = j.whole == whole ? std::min(f.from, d.from) : d.from;
    f.to = j.whole == whole ? std::max(f.to, d.to) : d.to;
    j.bytes = j.whole == whole ? ByteSpan(std::min(j.bytes.first, bytes.first), std::max(j.bytes.second, bytes.second)) : bytes;
    if (whole && !j.whole) f.hash = d.hash;
  }
  j.whole = j.whole || whole;
  f.hidden = f.hidden && d.hidden;
  add(f.calls, d.calls, true);
  add(f.uses, d.uses, true);
  add(f.also, d.also, false);
  add(f.flows, d.flows, true);
  add(f.writes, d.writes, true);
}

// K::set and set, or A::B::set and A::set.
bool leaves_out(std::string_view name, std::string_view full) {
  const auto parts = base::split(name, ':');
  auto at = parts.begin();
  for (const auto& p : base::split(full, ':')) {
    if (at != parts.end() && *at == p) ++at;
  }
  return at == parts.end();
}

// In one of the texts the parser may lose the class around a definition, or not see where the class before it ends. So one definition has two
// names, and right is the one whose class is around it.
void name_once(std::vector<Joined>& defs, const std::vector<Parsed>& ways) {
  std::vector<std::size_t> order(defs.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) {  // a class before what is in it
    return std::pair(defs[a].bytes.first, defs[b].bytes.second) < std::pair(defs[b].bytes.first, defs[a].bytes.second);
  });
  std::map<std::tuple<int, std::string, std::string>, std::vector<std::size_t>> at;  // by their line, their kind and their last name
  std::vector<bool> gone(defs.size());
  // The name by what its class is called and where it ends now that all texts are read. None: it ends before.
  const auto in_class = [&](const Joined& d) -> std::string {
    const auto cut = d.fact.name.rfind("::");
    if (cut == std::string::npos) return {};
    const auto& there = ways[d.said.first].facts.defs;
    const auto& as = there[d.said.second];
    const auto of = std::string_view(d.fact.name).substr(0, cut);
    const DefFact* around = nullptr;
    for (const auto& t : there) {
      if (t.kind == "type" && t.name == of && t.from <= as.from && as.to <= t.to && (around == nullptr || t.from > around->from)) around = &t;
    }
    if (around == nullptr) return d.fact.name;  // the parser lost it there too, but not its name
    const auto now = at.find({around->from, "type", std::string(last_part(of))});
    if (now == at.end()) return d.fact.name;
    for (const auto i : now->second) {
      const auto& t = defs[i].fact;
      if (t.from <= d.fact.from && d.fact.to <= t.to) return t.name + d.fact.name.substr(cut);
    }
    return {};
  };
  const auto other_texts = [](const Joined& a, const Joined& b) {  // two of one text are two
    return std::ranges::none_of(a.texts, [&](std::size_t t) { return std::ranges::binary_search(b.texts, t); });
  };
  for (const auto i : order) {
    auto& d = defs[i];
    auto& twins = at[{d.fact.from, d.fact.kind, std::string(last_part(d.fact.name))}];
    const auto twin = std::ranges::find_if(twins, [&](std::size_t o) {
      return d.bytes.first < defs[o].bytes.second && defs[o].bytes.first < d.bytes.second && other_texts(d, defs[o]) &&
             (leaves_out(d.fact.name, defs[o].fact.name) || leaves_out(defs[o].fact.name, d.fact.name));
    });
    if (twin == twins.end()) {
      twins.push_back(i);
      continue;
    }
    auto& o = defs[*twin];
    const bool fuller = d.fact.name.size() > o.fact.name.size();
    const auto& part = fuller ? o : d;
    auto name = in_class(fuller ? d : o);
    if (name.empty()) name = in_class(part);
    if (name.empty()) name = part.fact.name;
    if (fuller) o.said = d.said;
    merge(o, d.fact, d.bytes, d.whole);
    std::vector<std::size_t> texts;
    std::ranges::merge(o.texts, d.texts, std::back_inserter(texts));
    o.texts = std::move(texts);
    o.fact.name = std::move(name);
    gone[i] = true;
  }
  std::size_t i = 0;
  std::erase_if(defs, [&](const Joined&) { return gone[i++]; });
}

// The name of the definition a symbol stands for.
std::string_view name_at(const std::vector<DefFact>& defs, const SymbolFact& s) {
  const bool code = s.kind == "function" || s.kind == "method";
  const DefFact* in = nullptr;
  for (const auto& d : defs) {
    if (s.line < d.from || d.to < s.line || last_part(d.name) != s.name || code != (d.kind == "function" || d.kind == "declaration")) continue;
    if (in == nullptr || d.from >= in->from) in = &d;
  }
  return in == nullptr ? std::string_view() : std::string_view(in->name);
}

}  // namespace

FileFacts joined(std::vector<Parsed> ways, const std::vector<Conditional>& open, std::string_view code) {
  FileFacts out;
  std::vector<Joined> defs;
  std::map<std::string, std::vector<std::size_t>, std::less<>> by_name;
  const auto put = [&](const DefFact& d, const ByteSpan& bytes, std::size_t way, bool whole, std::pair<std::size_t, std::size_t> said) {
    by_name[d.kind + " " + d.name].push_back(defs.size());
    defs.push_back({d, bytes, way, whole, said, {way}});
  };
  const auto same = [&](const DefFact& d, std::size_t way) -> Joined* {
    const auto it = by_name.find(d.kind + " " + d.name);
    if (it == by_name.end()) return nullptr;
    const auto at = std::ranges::find_if(it->second, [&](std::size_t i) { return defs[i].way != way && meet(defs[i].fact, d.from, d.to); });
    return at == it->second.end() ? nullptr : &defs[*at];
  };
  for (std::size_t n = 0; n < ways.size(); ++n) {
    const auto& [w, bytes, broken, way, lines] = ways[n];
    for (std::size_t i = 0; i < w.defs.size(); ++i) {
      const auto& d = w.defs[i];
      const bool whole = std::ranges::none_of(broken, [&](const std::pair<int, int>& x) { return d.from <= x.first && x.second <= d.to; });
      auto* j = same(d, way);
      if (j == nullptr) {
        put(d, bytes[i], way, whole, {n, i});
        continue;
      }
      merge(*j, d, bytes[i], whole);
      j->way = way;
      if (j->texts.back() != way) j->texts.push_back(way);
    }
  }
  name_once(defs, ways);
  // A definition such an #if stands in, or that begins in one: no text has all of it. Its hash is that of its code, with the lines of the #if and
  // without the other definitions in it. What stands in the #if and in no definition is hashed with the rest of the file.
  const auto in = [](const ByteSpan& a, const ByteSpan& b) { return b.first <= a.first && a.second <= b.second; };
  const auto apart = [](const ByteSpan& a, const ByteSpan& b) { return a.second <= b.first || b.second <= a.first; };
  const auto parted = [&](const ByteSpan& d, const Conditional& c) { return !apart(d, c) && !in(d, c); };
  std::vector<std::string> hashes(defs.size());
  for (std::size_t i = 0; i < defs.size(); ++i) {
    const auto& d = defs[i];
    std::vector<Conditional> of;
    std::ranges::copy_if(open, std::back_inserter(of), [&](const Conditional& c) { return parted(d.bytes, c); });
    if (of.empty()) continue;
    std::vector<ByteSpan> holes;
    for (const auto& j : defs) {
      if (j.bytes == d.bytes || !in(j.bytes, d.bytes)) continue;
      if (d.fact.kind == "type" || std::ranges::any_of(of, [&](const Conditional& c) { return in(j.bytes, c); })) holes.push_back(j.bytes);
    }
    std::erase_if(of, [&](const Conditional& c) { return std::ranges::any_of(holes, [&](const ByteSpan& h) { return in(c, h); }); });  // of a method
    if (of.empty()) continue;
    const auto own = std::string_view(d.fact.name).substr(d.fact.name.rfind(':') + 1);
    Hashed hashed;
    for (const auto& c : of) {
      if (c.first < d.bytes.first) add_code(hashed, code, {c.first, d.bytes.first}, {}, {}, true);
    }
    add_code(hashed, code, d.bytes, holes, own);
    for (const auto& c : of) {
      if (c.second > d.bytes.second) add_code(hashed, code, {d.bytes.second, c.second}, {}, {}, true);
    }
    hashes[i] = base::xxh3_hex(hashed.tokens);
  }
  std::vector<std::string> rest;
  for (const auto& w : ways) {
    if (w.text == 0 && !w.facts.rest.empty()) rest.push_back(w.facts.rest);
  }
  for (const auto& c : open) {
    std::vector<ByteSpan> holes;
    bool stands_out = true;  // it is no part of a definition
    for (const auto& j : defs) {
      if (apart(j.bytes, c)) continue;
      holes.push_back(j.bytes);
      stands_out = stands_out && in(j.bytes, c);
    }
    Hashed hashed;
    add_code(hashed, code, c, std::move(holes), {});
    if (hashed.code || stands_out) rest.push_back(base::xxh3_hex(hashed.tokens));
  }
  for (std::size_t i = 0; i < defs.size(); ++i) {
    if (!hashes[i].empty()) defs[i].fact.hash = std::move(hashes[i]);
    out.defs.push_back(std::move(defs[i].fact));
  }
  out.rest = rest.size() > 1 ? base::xxh3_hex(base::join(rest, "\n")) : rest.empty() ? std::string() : rest.front();
  // A symbol or a call several texts have is one; two in one text are two.
  std::map<std::tuple<std::string, std::string, int, std::string>, std::pair<std::size_t, std::size_t>> symbols;  // which, and of which text. Without the scope: a namespace may be left out
  std::set<std::tuple<std::string, std::string, int, std::string, std::string>> refs;
  std::vector<decltype(symbols)::value_type> new_symbols;
  std::vector<decltype(refs)::value_type> new_refs;
  const auto next = [&] {
    symbols.insert(std::make_move_iterator(new_symbols.begin()), std::make_move_iterator(new_symbols.end()));
    refs.insert(std::make_move_iterator(new_refs.begin()), std::make_move_iterator(new_refs.end()));
    new_symbols.clear();
    new_refs.clear();
  };
  for (std::size_t i = 0; i < ways.size(); ++i) {
    auto& w = ways[i];
    if (i > 0 && w.text != ways[i - 1].text) next();
    for (auto& s : w.facts.symbols) {
      std::tuple key(s.kind == "method" ? "function" : s.kind, s.name, s.line, s.signature);
      if (const auto had = symbols.find(key); had != symbols.end()) {
        auto& o = out.symbols[had->second.first];
        if (o.scope == s.scope && o.kind == s.kind) continue;
        const auto right = name_at(out.defs, s);
        if (right.empty() || name_at(ways[had->second.second].facts.defs, o) == right || name_at(w.facts.defs, s) != right) continue;
        o = std::move(s);
        had->second.second = i;
        continue;
      }
      new_symbols.emplace_back(std::move(key), std::pair(out.symbols.size(), i));
      out.symbols.push_back(std::move(s));
    }
    for (auto& r : w.facts.refs) {
      std::tuple key(r.kind, r.target, r.line, r.scope, r.on);
      if (refs.contains(key)) continue;
      new_refs.push_back(std::move(key));
      out.refs.push_back(std::move(r));
    }
  }
  std::ranges::stable_sort(out.defs, {}, &DefFact::from);
  std::ranges::stable_sort(out.symbols, {}, &SymbolFact::line);
  std::ranges::stable_sort(out.refs, {}, &RefFact::line);
  return out;
}

}  // namespace kk::analysis
