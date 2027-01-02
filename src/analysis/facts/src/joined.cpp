// The facts of the texts of one file, each with other branches of its #ifs, made one.
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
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

}  // namespace

FileFacts joined(std::vector<Parsed> ways, const std::vector<Conditional>& open, std::string_view code) {
  FileFacts out;
  std::vector<Joined> defs;
  std::map<std::string, std::vector<std::size_t>, std::less<>> by_name;
  const auto put = [&](DefFact d, const ByteSpan& bytes, std::size_t way, bool whole) {
    by_name[d.kind + " " + d.name].push_back(defs.size());
    defs.push_back({std::move(d), bytes, way, whole});
  };
  const auto same = [&](const DefFact& d, std::size_t way) -> Joined* {
    const auto it = by_name.find(d.kind + " " + d.name);
    if (it == by_name.end()) return nullptr;
    const auto at = std::ranges::find_if(it->second, [&](std::size_t i) { return defs[i].way != way && meet(defs[i].fact, d.from, d.to); });
    return at == it->second.end() ? nullptr : &defs[*at];
  };
  for (auto& [w, bytes, broken, way, lines] : ways) {
    for (std::size_t i = 0; i < w.defs.size(); ++i) {
      auto& d = w.defs[i];
      const bool whole = std::ranges::none_of(broken, [&](const std::pair<int, int>& x) { return d.from <= x.first && x.second <= d.to; });
      auto* j = same(d, way);
      if (j == nullptr) {
        put(std::move(d), bytes[i], way, whole);
        continue;
      }
      auto& f = j->fact;
      if (whole || !j->whole) {  // where the parser lost its way the end of a function is a guess
        f.from = j->whole == whole ? std::min(f.from, d.from) : d.from;
        f.to = j->whole == whole ? std::max(f.to, d.to) : d.to;
        j->bytes = j->whole == whole ? ByteSpan(std::min(j->bytes.first, bytes[i].first), std::max(j->bytes.second, bytes[i].second)) : bytes[i];
        if (whole && !j->whole) f.hash = d.hash;
      }
      j->way = way;
      j->whole = j->whole || whole;
      f.hidden = f.hidden && d.hidden;
      add(f.calls, d.calls, true);
      add(f.uses, d.uses, true);
      add(f.also, d.also, false);
      add(f.flows, d.flows, true);
      add(f.writes, d.writes, true);
    }
  }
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
  std::set<std::tuple<std::string, std::string, int, std::string, std::string>> had;  // a symbol without its scope: a namespace may be left out
  std::vector<decltype(had)::value_type> now;
  const auto next = [&] {
    had.insert(std::make_move_iterator(now.begin()), std::make_move_iterator(now.end()));
    now.clear();
  };
  for (std::size_t text = 0; auto& w : ways) {
    if (w.text != text) next();
    text = w.text;
    for (auto& s : w.facts.symbols) {
      std::tuple key(s.kind, s.name, s.line, std::string(), s.signature);
      if (had.contains(key)) continue;
      now.push_back(std::move(key));
      out.symbols.push_back(std::move(s));
    }
    for (auto& r : w.facts.refs) {
      std::tuple key(r.kind + " of", r.target, r.line, r.scope, r.on);
      if (had.contains(key)) continue;
      now.push_back(std::move(key));
      out.refs.push_back(std::move(r));
    }
  }
  std::ranges::stable_sort(out.defs, {}, &DefFact::from);
  std::ranges::stable_sort(out.symbols, {}, &SymbolFact::line);
  std::ranges::stable_sort(out.refs, {}, &RefFact::line);
  return out;
}

}  // namespace kk::analysis
