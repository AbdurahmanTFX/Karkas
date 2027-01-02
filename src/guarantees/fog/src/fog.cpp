#include "kk/guarantees/fog.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/analysis/code_files.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

namespace {

constexpr double kSaturation = 1.2, kLength = 0.75;  // of BM25
constexpr int kSteps = 2;                            // so far a part counts as near
constexpr int kName = 2;                             // a name or a purpose counts so many times more than a word of the code

// "spreadSymbols" says spread and symbols; what is not ASCII is a letter of some alphabet.
std::vector<std::string> words_of(std::string_view text) {
  std::vector<std::string> out;
  std::string cur;
  auto flush = [&] {
    if (cur.size() >= 3) out.push_back(base::to_lower(cur));
    cur.clear();
  };
  auto is = [](int (*what)(int), char c) { return what(static_cast<unsigned char>(c)) != 0; };
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    const bool other = (static_cast<unsigned char>(c) & 0x80) != 0;
    if (!other && !is(std::isalpha, c)) {
      flush();
      continue;
    }
    if (!cur.empty() && is(std::isupper, c) && (is(std::islower, cur.back()) || (is(std::isupper, cur.back()) && i + 1 < text.size() && is(std::islower, text[i + 1])))) flush();
    cur += c;
  }
  flush();
  return out;
}

// Files git knows that no commit of the last `days` changed and nobody is changing now.
std::set<std::string> quiet_files(const std::filesystem::path& root, int days) {
  auto list = [&](std::vector<std::string> args) -> std::optional<std::set<std::string>> {
    base::RunOptions o;
    o.argv = {"git"};
    o.argv.insert(o.argv.end(), args.begin(), args.end());
    o.cwd = root;
    o.max_output = std::size_t{512} << 20;
    o.errors_apart = true;  // what git says to its user is no part of the answer
    const auto r = base::run(o);
    if (!r || !r->ok()) return std::nullopt;
    std::set<std::string> out;
    std::string cur;
    for (const char c : r->output) {
      if (c != '\0' && c != '\n') {
        cur += c;
      } else if (!cur.empty()) {
        out.insert(std::exchange(cur, {}));
      }
    }
    return out;
  };
  auto files = list({"ls-files", "-z"});
  const auto before = list({"log", "--since=" + std::to_string(days) + ".days.ago", "--format=", "--name-only", "--no-renames", "--relative", "-z"});
  const auto now = list({"diff", "HEAD", "--name-only", "--no-renames", "--relative", "-z"});
  if (!files || !before || !now) return {};
  std::erase_if(*files, [&](const std::string& f) { return before->contains(f) || now->contains(f); });
  return *files;
}

// "spreading", "spreads" and "spread" are one word. Rough is enough: both sides go through it.
std::string stem(std::string w) {
  auto cut = [&](std::string_view end, std::size_t least) {
    if (w.size() < least + end.size() || !w.ends_with(end)) return false;
    w.resize(w.size() - end.size());
    return true;
  };
  if (cut("ies", 2)) w += 'y';
  else if (!w.ends_with("ss")) (void)cut("s", 3);
  if (cut("ing", 3) || cut("ed", 3)) {
    if (w.size() > 3 && w.back() == w[w.size() - 2] && w.back() != 'l' && w.back() != 's') w.pop_back();
  }
  (void)cut("e", 3);
  return w;
}

bool says_nothing(const std::string& w) {
  static const std::set<std::string, std::less<>> kSmall = {"the", "and", "for", "are", "was", "not", "but", "its", "with", "that", "this", "from", "when", "then", "than", "into", "have", "has"};
  return kSmall.contains(w);
}

std::set<std::string, std::less<>> names_in_tests(const project::Schema& schema) {
  std::set<std::string, std::less<>> out;
  for (const auto& f : analysis::collect_code_files(schema)) {
    if (f.role != "test") continue;
    const auto text = base::read_file(schema.root / f.path);
    if (!text) continue;
    std::string cur;
    for (const char c : *text + "\n") {
      if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_') cur += c;
      else if (!cur.empty()) out.insert(std::exchange(cur, {}));
    }
  }
  return out;
}

std::vector<int> steps_from(const Assembly& a, const std::vector<std::size_t>& found) {
  std::vector<int> steps(a.parts.size(), -1);
  std::deque<std::size_t> next;
  for (const auto i : found) {
    steps[i] = 0;
    next.push_back(i);
  }
  while (!next.empty()) {
    const auto i = next.front();
    next.pop_front();
    if (steps[i] == kSteps) continue;
    for (const auto* to : {&a.parts[i].uses, &a.parts[i].used_by}) {
      for (const auto k : *to) {
        if (steps[k] >= 0) continue;
        steps[k] = steps[i] + 1;
        next.push_back(k);
      }
    }
  }
  return steps;
}

}  // namespace

std::vector<Guess> guess(const Assembly& a, std::string_view request, const std::vector<std::size_t>& found, std::size_t most) {
  std::map<std::string, std::string> asked;  // stem -> as the request says it
  for (const auto& w : words_of(request)) {
    if (!says_nothing(w)) asked.emplace(stem(w), w);
  }
  struct Text {
    std::size_t part;
    std::map<std::string, int> count;  // of the words asked for
    double length = 0;
  };
  std::vector<Text> texts;
  std::map<std::string, int> in;  // word -> texts that have it
  double length = 0;
  for (std::size_t i = 0; i < a.parts.size(); ++i) {
    const auto& p = a.parts[i];
    if (!p.gives.empty() || !p.needs.empty()) continue;
    Text t{i, {}, 0};
    auto read = [&](std::string_view text, int weight) {
      for (const auto& w : words_of(text)) {
        t.length += weight;
        if (const auto s = stem(w); asked.contains(s)) t.count[s] += weight;
      }
    };
    if (!asked.empty()) {
      read(p.block + " " + p.name + " " + p.card->purpose.value, kName);
      for (const auto u : p.units) read(a.graph->units[u].name, kName);
      read(code_of(a, p.units), 1);
    }
    for (const auto& [w, n] : t.count) ++in[w];
    length += t.length;
    texts.push_back(std::move(t));
  }
  if (texts.empty()) return {};
  length = std::max(1.0, length / static_cast<double>(texts.size()));
  const auto steps = steps_from(a, found);
  std::vector<Guess> out;
  for (const auto& t : texts) {
    Guess g{.part = t.part, .score = 0, .words = {}, .steps = steps[t.part]};
    std::vector<std::pair<double, std::string>> by_weight;
    for (const auto& [w, n] : t.count) {
      const double rare = std::log(1 + (static_cast<double>(texts.size()) - in[w] + 0.5) / (in[w] + 0.5));
      g.score += rare * n * (kSaturation + 1) / (n + kSaturation * (1 - kLength + kLength * t.length / length));
      by_weight.emplace_back(-rare, asked[w]);
    }
    if (g.score == 0 && g.steps < 0) continue;
    if (g.steps > 0) g.score *= 1 + 1.0 / g.steps;
    std::ranges::sort(by_weight);
    for (auto& [_, w] : by_weight) g.words.push_back(std::move(w));
    out.push_back(std::move(g));
  }
  std::ranges::stable_sort(out, {}, [](const Guess& g) { return std::tuple(-g.score, g.steps < 0 ? kSteps + 1 : g.steps); });
  if (out.size() > most) out.resize(most);
  return out;
}

std::vector<std::size_t> cold(const Assembly& a, int days) {
  const auto& units = a.graph->units;
  const bool program = std::ranges::any_of(a.schema->blocks, [](const project::Block& b) { return b.kind == project::BlockKind::Entry; });
  std::vector<std::size_t> out;
  for (std::size_t i = 0; i < a.parts.size(); ++i) {
    const auto& p = a.parts[i];
    if (p.used_by.empty() && !p.units.empty() && p.card->kind != project::BlockKind::Entry && (program || !p.exported)) out.push_back(i);
  }
  if (out.empty()) return out;
  const auto quiet = quiet_files(a.schema->root, days);
  std::erase_if(out, [&](std::size_t i) {
    return std::ranges::any_of(a.parts[i].units, [&](std::size_t u) { return std::ranges::any_of(units[u].at, [&](const analysis::CodeSpan& at) { return !quiet.contains(at.path); }); });
  });
  if (out.empty()) return out;
  const auto named = names_in_tests(*a.schema);
  std::erase_if(out, [&](std::size_t i) {
    return std::ranges::any_of(a.parts[i].units, [&](std::size_t u) {
      const auto name = units[u].plain();
      const auto scope = name.rfind(':');
      return named.contains(name.substr(scope == std::string_view::npos ? 0 : scope + 1));
    });
  });
  return out;
}

}  // namespace kk::guarantees
