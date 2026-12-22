#include "kk/guarantees/measure.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/search.hpp"
#include "kk/guarantees/task.hpp"
#include "kk/project/words.hpp"

namespace kk::guarantees {

using json = nlohmann::json;

namespace {

constexpr double kZ = 1.959964;  // of 95 %

bool names_parts(const Question& q) {
  return std::ranges::any_of(q.truth, [](const std::string& t) { return base::contains(t, ":"); });
}

// One question against the project. The unit is the part when the truth names parts, else the block.
class Asked {
 public:
  Asked(const project::Words& words, const std::vector<Subject>& subjects, const std::vector<int>& lines, const Question& q, const Profile& p)
      : subjects_(subjects), lines_(lines), q_(q), parts_(names_parts(q)), truth_(q.truth.begin(), q.truth.end()) {
    a_.id = q.id;
    a_.kind = q.task.kind;
    std::vector<std::string> unknown;
    std::ranges::copy_if(truth_, std::back_inserter(unknown), [&](const std::string& t) {
      return std::ranges::none_of(subjects, [&](const Subject& s) { return t == (parts_ ? s.id : s.block); });
    });
    if (!unknown.empty()) a_.problem = "the project has no " + base::join(unknown, ", ");
    if (!q.asked) {
      a_.problem = "it has no formula";
    } else if (const auto wrong = check_task(words, q.task); !wrong.empty()) {
      a_.problem = base::join(wrong, "; ");
    } else {
      count(search(words, subjects, q.task, p));
    }
  }
  [[nodiscard]] Answer answer() const { return a_; }

 private:
  [[nodiscard]] const std::string& unit(std::size_t subject) const { return parts_ ? subjects_[subject].id : subjects_[subject].block; }

  void count(const SearchResult& r) {
    std::set<std::string> seen;
    for (std::size_t i = 0; i < r.rows.size();) {  // a tie at a time
      const auto before = seen.size();
      std::set<std::string> here;
      auto k = i;
      for (; k < r.rows.size() && r.rows[k].first == r.rows[i].first; ++k) {
        if (const auto& u = unit(r.rows[k].subject); !seen.contains(u)) here.insert(u);
      }
      const bool hit = std::ranges::any_of(here, [&](const std::string& u) { return truth_.contains(u); });
      if (hit && a_.high == 0) {
        a_.low = before + 1;
        a_.high = before + here.size();
        a_.alone = before == 0 && here.size() == 1;
      }
      seen.insert(here.begin(), here.end());
      i = k;
    }
    std::set<std::size_t> found;
    std::set<std::string> rest;  // what the found ones rest on
    for (const auto& row : r.rows) found.insert(row.subject);
    for (const auto& s : r.closure) {
      const auto at = std::ranges::find(subjects_, s.subject, &Subject::id);
      if (at == subjects_.end()) continue;
      const auto i = static_cast<std::size_t>(at - subjects_.begin());
      found.insert(i);
      rest.insert(unit(i));
    }
    std::set<std::string> units;
    for (const auto i : found) {
      units.insert(unit(i));
      a_.lines += i < lines_.size() ? lines_[i] : 0;
    }
    const auto right = static_cast<double>(std::ranges::count_if(units, [&](const std::string& u) { return truth_.contains(u); }));
    a_.found = units.size();
    a_.recall = truth_.empty() ? 0 : right / static_cast<double>(truth_.size());
    a_.precision = units.empty() ? 0 : right / static_cast<double>(units.size());
    a_.home = std::ranges::any_of(r.homes, [&](const std::vector<std::size_t>& home) {
      return std::ranges::all_of(home, [&](std::size_t i) { return truth_.contains(unit(i)) || rest.contains(unit(i)); });
    });
    a_.tokens = static_cast<int>(base::estimate_tokens(to_text(r, subjects_)) + base::estimate_tokens(task_line(q_.task)));
  }

  const std::vector<Subject>& subjects_;
  const std::vector<int>& lines_;
  const Question& q_;
  bool parts_;
  std::set<std::string> truth_;
  Answer a_;
};

struct Switch {
  std::string_view name;
  bool Profile::* flag;
};
constexpr std::array<Switch, 6> kSwitches{{{"roles", &Profile::roles}, {"guarded", &Profile::guarded}, {"kinship", &Profile::kinship}, {"defines", &Profile::defines}, {"rules", &Profile::rules}, {"closure", &Profile::closure}}};

bool among(const Answer& a, std::size_t k) { return a.high > 0 && a.high <= k; }

template <class T>
T median(std::vector<T> v) {
  if (v.empty()) return T{};
  std::ranges::sort(v);
  return v[(v.size() - 1) / 2];
}

std::string percent(const Share& s) { return fmt::format("{:>4.0f}%  {:.0f}-{:.0f}%  {} of {}", 100 * s.value(), 100 * s.low, 100 * s.high, s.hit, s.of); }

json share_json(const Share& s) { return {{"hit", s.hit}, {"of", s.of}, {"low", s.low}, {"high", s.high}}; }

}  // namespace

Result<std::vector<Question>> questions_from_json(const json& j) {
  const json& list = j.is_object() && j.contains("questions") ? j["questions"] : j;
  if (!list.is_array()) return fail("spec.questions", "questions are a list: [{\"id\", \"text\", \"formula\", \"truth\": [...]}]");
  std::vector<Question> out;
  for (const auto& x : list) {
    Question q;
    q.id = base::json_text(x, "id");
    q.text = base::json_text(x, "text");
    if (q.id.empty()) return fail("spec.questions", "a question without \"id\"");
    if (x.contains("truth") && x["truth"].is_array()) {
      for (const auto& t : x["truth"]) {
        if (t.is_string()) q.truth.push_back(t.get<std::string>());
      }
    }
    if (q.truth.empty()) return fail("spec.questions", q.id + ": \"truth\" names the blocks or parts that had to change");
    if (x.contains("formula") && !x["formula"].is_null()) {
      auto t = x["formula"].is_string() ? parse_task(x["formula"].get<std::string>()) : task_from_json(x["formula"]);
      if (!t) return fail("spec.questions", q.id + ": " + t.error().message);
      q.task = std::move(*t);
      q.asked = true;
    }
    out.push_back(std::move(q));
  }
  return out;
}

json questions_to_json(const std::vector<Question>& questions) {
  json out = json::array();
  for (const auto& q : questions) {
    json x{{"id", q.id}, {"truth", q.truth}};
    if (!q.text.empty()) x["text"] = q.text;
    if (q.asked) x["formula"] = task_to_json(q.task);
    out.push_back(std::move(x));
  }
  return {{"schema", "karkas.spec.questions/1"}, {"questions", std::move(out)}};
}

Result<Variant> variant_of(std::string_view text) {
  // The name of a profile has a point and may have no sign: "v1.1".
  const auto end = std::min(text.find_first_of("+-"), text.size());
  const auto* named = Profile::named(text.substr(0, end));
  if (named == nullptr) return fail("spec.profile", "no profile '" + std::string(text.substr(0, end)) + "': v1.1 or legacy, with switches such as v1.1-closure");
  Variant v{*named, true};
  for (auto rest = text.substr(end); !rest.empty();) {
    const bool on = rest.front() == '+';
    rest.remove_prefix(1);
    const auto word = rest.substr(0, rest.find_first_of("+-"));
    rest.remove_prefix(word.size());
    const auto at = std::ranges::find(kSwitches, word, &Switch::name);
    if (word == "impl") {
      v.impl = on;
    } else if (at != kSwitches.end()) {
      v.profile.*(at->flag) = on;
    } else {
      return fail("spec.profile", "no switch '" + std::string(word) + "': roles, guarded, kinship, defines, rules, closure, impl");
    }
  }
  v.profile.name = std::string(text);
  return v;
}

Share wilson(int hit, int of) {
  Share s{hit, of, 0, 1};
  if (of == 0) return s;
  const double n = of, p = hit / n, z2 = kZ * kZ;
  const double middle = p + z2 / (2 * n), wide = kZ * std::sqrt(p * (1 - p) / n + z2 / (4 * n * n));
  s.low = std::max(0.0, (middle - wide) / (1 + z2 / n));
  s.high = std::min(1.0, (middle + wide) / (1 + z2 / n));
  return s;
}

double same_chance(int only_first, int only_second) {
  const int n = only_first + only_second;
  double sum = 0;
  for (int i = 0; i <= std::min(only_first, only_second); ++i) {
    sum += std::exp(std::lgamma(n + 1) - std::lgamma(i + 1) - std::lgamma(n - i + 1) - n * std::log(2.0));
  }
  return std::min(1.0, 2 * sum);
}

Share Navigation::hit_at(std::size_t k, bool kind_reading) const {
  const auto hits = std::ranges::count_if(answers, [&](const Answer& a) { return kind_reading ? a.high > 0 && a.low <= k : among(a, k); });
  return wilson(static_cast<int>(hits), static_cast<int>(answers.size()));
}

Navigation navigate(const project::Words& words, const std::vector<Subject>& all, const std::vector<int>& lines, const std::vector<Question>& questions, const Variant& v) {
  auto subjects = all;
  if (!v.impl) {
    for (auto& s : subjects) std::erase_if(s.gives, [](const Offer& g) { return g.inner; });
  }
  const auto& p = v.profile;
  Navigation n;
  n.profile = p.name;
  int any = 0, alone = 0, homes = 0;
  for (const auto& q : questions) {
    const auto a = n.answers.emplace_back(Asked(words, subjects, lines, q, p).answer());
    any += a.recall > 0 ? 1 : 0;
    alone += a.alone ? 1 : 0;
    homes += a.home ? 1 : 0;
    n.mrr += a.high > 0 ? 1.0 / static_cast<double>(a.high) : 0;
    n.recall += a.recall;
    n.precision += a.precision;
  }
  const int of = static_cast<int>(questions.size());
  n.hit_any = wilson(any, of);
  n.alone = wilson(alone, of);
  n.homes = wilson(homes, of);
  for (auto* mean : {&n.mrr, &n.recall, &n.precision}) *mean /= std::max(1, of);
  return n;
}

std::string to_text(const Navigation& n) {
  std::size_t wide = 8;
  for (const auto& a : n.answers) wide = std::max(wide, a.id.size());
  std::string out = fmt::format("{:<{}}  kind    place  recall  precision  found  lines  tokens\n", "question", wide);
  std::vector<std::size_t> found;
  std::vector<int> lines, tokens;
  for (const auto& a : n.answers) {
    const auto place = a.high == 0 ? std::string("-") : a.low == a.high ? fmt::format("{}", a.low) : fmt::format("{}-{}", a.low, a.high);
    out += fmt::format("{:<{}}  {:<6}  {:>5}  {:>6.2f}  {:>9.2f}  {:>5}  {:>5}  {:>6}{}\n", a.id, wide, a.kind, place, a.recall, a.precision, a.found, a.lines, a.tokens, a.problem.empty() ? "" : "  ! " + a.problem);
    found.push_back(a.found);
    lines.push_back(a.lines);
    tokens.push_back(a.tokens);
  }
  out += fmt::format("\nprofile {}, shares with their 95 % interval; a tie counts at its last place\n", n.profile);
  out += "found at all         " + percent(n.hit_any) + "\n";
  for (const std::size_t k : {1, 3, 5}) out += fmt::format("Hit@{}                {}\n", k, percent(n.hit_at(k)));
  std::map<std::string, std::pair<int, int>> kinds;
  for (const auto& a : n.answers) {
    auto& [hit, of] = kinds[a.kind.empty() ? "none" : a.kind];
    hit += among(a, 3) ? 1 : 0;
    ++of;
  }
  std::vector<std::string> by_kind;
  for (const auto& [kind, x] : kinds) by_kind.push_back(fmt::format("{} {} of {}", kind, x.first, x.second));
  out += "  by the task        " + base::join(by_kind, ", ") + "\n";
  out += "first, no equal      " + percent(n.alone) + "\n";
  out += "a home in the truth  " + percent(n.homes) + "\n";
  out += fmt::format("mean reciprocal place {:.2f}, recall {:.2f}, precision {:.2f}\n", n.mrr, n.recall, n.precision);
  out += fmt::format("median: {} found, {} lines of code, {} tokens to read\n", median(found), median(lines), median(tokens));
  return out;
}

std::string compared(const Navigation& first, const Navigation& second) {
  std::vector<std::string> only_first, only_second;
  int both = 0, neither = 0;
  for (const auto& a : first.answers) {
    const auto b = std::ranges::find(second.answers, a.id, &Answer::id);
    if (b == second.answers.end()) continue;
    const bool x = among(a, 3), y = among(*b, 3);
    if (x && y) ++both;
    else if (x) only_first.push_back(a.id);
    else if (y) only_second.push_back(a.id);
    else ++neither;
  }
  auto out = fmt::format("among the first three: only {} {}, only {} {}, both {}, neither {}\n", first.profile, only_first.size(), second.profile, only_second.size(), both, neither);
  if (!only_first.empty()) out += fmt::format("  only {}: {}\n", first.profile, base::join(only_first, ", "));
  if (!only_second.empty()) out += fmt::format("  only {}: {}\n", second.profile, base::join(only_second, ", "));
  out += fmt::format("  as good as each other they would differ this much with p = {:.2f} (McNemar, exact)\n", same_chance(static_cast<int>(only_first.size()), static_cast<int>(only_second.size())));
  return out;
}

json to_json(const Navigation& n) {
  json answers = json::array();
  for (const auto& a : n.answers) {
    json x{{"id", a.id}, {"kind", a.kind}, {"low", a.low}, {"high", a.high}, {"alone", a.alone}, {"recall", a.recall}, {"precision", a.precision}, {"found", a.found}, {"lines", a.lines}, {"home", a.home}, {"tokens", a.tokens}};
    if (!a.problem.empty()) x["problem"] = a.problem;
    answers.push_back(std::move(x));
  }
  json hits;
  for (const std::size_t k : {1, 3, 5}) hits[std::to_string(k)] = {{"strict", share_json(n.hit_at(k))}, {"kind", share_json(n.hit_at(k, true))}};
  return {{"schema", "karkas.spec.navigation/1"}, {"profile", n.profile}, {"answers", std::move(answers)}, {"hit_any", share_json(n.hit_any)}, {"hit_at", std::move(hits)}, {"alone", share_json(n.alone)},
          {"homes", share_json(n.homes)}, {"mrr", n.mrr}, {"recall", n.recall}, {"precision", n.precision}};
}

}  // namespace kk::guarantees
