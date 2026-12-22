#include "kk/project/words.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <deque>
#include <functional>
#include <set>
#include <utility>

#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"

namespace kk::project {

namespace {

// The predicates of templates/spec/predicates.ksl.
const Dictionary& standard() {
  static const Dictionary d = [] {
    const auto text = base::templates::get("spec/predicates.ksl");
    auto parsed = parse_words(text.value_or("@words standard\n"), "predicates.ksl");
    return parsed ? std::move(*parsed) : Dictionary{};
  }();
  return d;
}

bool holds(const std::vector<std::string>& sorted, std::string_view x) { return std::ranges::binary_search(sorted, x); }

std::vector<std::string> sorted_set(std::set<std::string>&& s) { return {s.begin(), s.end()}; }

// Letters to change, add or drop to make one name of the other.
std::size_t distance(std::string_view a, std::string_view b) {
  std::vector<std::size_t> row(b.size() + 1);
  for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
  for (std::size_t i = 1; i <= a.size(); ++i) {
    std::size_t diagonal = std::exchange(row[0], i);
    for (std::size_t j = 1; j <= b.size(); ++j) {
      const auto up = row[j];
      row[j] = std::min({up + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0U : 1U)});
      diagonal = up;
    }
  }
  return row[b.size()];
}

}  // namespace

Words::Words() { index(); }
Words::Words(Dictionary d) : own_(std::move(d)) { index(); }

const Word* Words::find(std::string_view name) const {
  const auto it = std::ranges::find(own_.words, name, &Word::name);
  return it == own_.words.end() ? nullptr : &*it;
}

const Predicate* Words::predicate(std::string_view name) const {
  for (const auto* list : {&own_.predicates, &standard().predicates}) {
    if (const auto it = std::ranges::find(*list, name, &Predicate::name); it != list->end()) return &*it;
  }
  return nullptr;
}

std::vector<const Predicate*> Words::predicates() const {
  std::vector<const Predicate*> out;
  for (const auto& p : own_.predicates) out.push_back(&p);
  for (const auto& p : standard().predicates) {
    if (std::ranges::find(own_.predicates, p.name, &Predicate::name) == own_.predicates.end()) out.push_back(&p);
  }
  std::ranges::sort(out, {}, &Predicate::name);
  return out;
}

bool Words::has_area(std::string_view name) const { return std::ranges::find(own_.areas, name, &Area::name) != own_.areas.end(); }

void Words::index() {
  std::map<std::string, const Word*, std::less<>> by_name;
  for (const auto& w : own_.words) by_name.emplace(w.name, &w);
  for (const auto& [name, word] : by_name) {
    // Every way up, once without and once with a step to a whole.
    std::set<std::string> kinds, wholes;
    std::deque<std::pair<const Word*, bool>> open{{word, false}};
    kinds.insert(name);
    while (!open.empty()) {
      const auto [w, inside] = open.front();
      open.pop_front();
      auto step = [&, inside = inside](const std::string& up, bool to_whole) {
        const auto it = by_name.find(up);
        if (it == by_name.end()) return;
        const bool in = inside || to_whole;
        if ((in ? wholes : kinds).insert(up).second) open.emplace_back(it->second, in);
      };
      for (const auto& up : w->is) step(up, false);
      for (const auto& up : w->of) step(up, true);
    }
    reach_[name] = {sorted_set(std::move(kinds)), sorted_set(std::move(wholes))};
    for (const auto& whole : word->of) parts_[whole].push_back(name);
  }
  for (const auto* p : predicates()) {
    std::set<std::string> kinds{p->name};
    std::deque<const Predicate*> open{p};
    while (!open.empty()) {
      const auto* at = open.front();
      open.pop_front();
      for (const auto& up : at->is) {
        if (const auto* q = predicate(up); q != nullptr && kinds.insert(up).second) open.push_back(q);
      }
    }
    pred_kinds_[p->name] = sorted_set(std::move(kinds));
  }
}

bool Words::sub(std::string_view a, std::string_view b) const {
  const auto it = reach_.find(a);
  return it != reach_.end() && holds(it->second.kinds, b);
}

bool Words::within(std::string_view a, std::string_view b) const {
  const auto it = reach_.find(a);
  return it != reach_.end() && holds(it->second.wholes, b);
}

std::vector<std::string> Words::parts_of(std::string_view b) const {
  const auto it = parts_.find(b);
  return it == parts_.end() ? std::vector<std::string>{} : it->second;
}

bool Words::excludes(std::string_view a, std::string_view b) const {
  const auto x = reach_.find(a), y = reach_.find(b);
  if (x == reach_.end() || y == reach_.end()) return false;
  auto declared = [&](const std::vector<std::string>& from, const std::vector<std::string>& to) {
    return std::ranges::any_of(from, [&](const std::string& name) {
      const auto* w = find(name);
      return w != nullptr && std::ranges::any_of(w->excludes, [&](const std::string& other) { return holds(to, other); });
    });
  };
  return declared(x->second.kinds, y->second.kinds) || declared(y->second.kinds, x->second.kinds);
}

Kinship Words::kinship(std::string_view p, std::string_view q) const {
  const auto a = pred_kinds_.find(p), b = pred_kinds_.find(q);
  if (a == pred_kinds_.end() || b == pred_kinds_.end()) return Kinship::None;
  if (p == q) return Kinship::Same;
  if (predicate(p)->roles.size() != predicate(q)->roles.size()) return Kinship::None;
  if (holds(a->second, q)) return Kinship::Sub;
  if (holds(b->second, p)) return Kinship::Super;
  return std::ranges::any_of(a->second, [&](const std::string& up) { return holds(b->second, up); }) ? Kinship::Sibling : Kinship::None;
}

std::string Words::nearest(std::string_view name) const {
  std::string best;
  std::size_t least = std::max<std::size_t>(1, name.size() / 4) + 1;
  auto look = [&](const std::string& have) {
    if (have == name || (have.size() > name.size() ? have.size() - name.size() : name.size() - have.size()) >= least) return;
    if (const auto d = distance(name, have); d < least) {
      least = d;
      best = have;
    }
  };
  for (const auto& [have, reach] : reach_) look(have);
  for (const auto& [have, kinds] : pred_kinds_) look(have);
  return best;
}

}  // namespace kk::project
