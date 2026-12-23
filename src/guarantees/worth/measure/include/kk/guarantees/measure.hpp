#pragma once
// How well the search by guarantees finds the place of a change that is known (docs/adr/0095): the numbers a benchmark is
// announced with. No model is asked.
#include <cstddef>
#include <cstdint>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/guarantees/entail.hpp"
#include "kk/guarantees/search.hpp"
#include "kk/guarantees/task.hpp"
#include "kk/project/words.hpp"

namespace kk::guarantees {

struct Question {
  std::string id, text;
  Task task;
  bool asked = false;              // somebody has said it in claims: `task` holds it
  std::vector<std::string> truth;  // what had to change: blocks, or parts "lib.fse:table"
};
// [{"id", "text", "formula": "repair: ..." or karkas.spec.task/1.1, "truth": [...]}], bare or under "questions".
Result<std::vector<Question>> questions_from_json(const nlohmann::json& j);
nlohmann::json questions_to_json(const std::vector<Question>& q);

// A profile of the search with parts of it switched off or on: "v1.1-closure", "v1.1-rules-kinship", "legacy+roles".
// "-impl" leaves out how a part does it (kind=impl) and keeps what it promises.
struct Variant {
  Profile profile;
  bool impl = true;
};
Result<Variant> variant_of(std::string_view text);

// A share with its 95 % interval of Wilson.
struct Share {
  int hit = 0, of = 0;
  double low = 0, high = 1;
  [[nodiscard]] double value() const { return of == 0 ? 0 : static_cast<double>(hit) / of; }
};
Share wilson(int hit, int of);
// How likely two methods that are equally good would differ this much: McNemar's exact test on the questions only one of them hits.
double same_chance(int only_first, int only_second);

struct Answer {
  std::string id, kind, problem;    // why it could not be asked, or what is wrong with its truth
  std::size_t low = 0, high = 0;    // the best place of what had to change, the kind and the strict reading of a tie; 0 = not found
  bool alone = false;               // it stands first without an equal
  double recall = 0, precision = 0;
  std::size_t found = 0;            // blocks, or parts when the truth names parts
  int lines = 0;                    // of code of the parts found
  bool home = false;                // a smallest set that covers the task lies inside the truth and what it rests on
  int tokens = 0;                   // of the answer and the formula: what the orchestrator reads
};
// What the formulas that were searched took of the models that wrote and checked them.
struct Bill {
  int parts = 0;                       // a marker was asked about
  std::int64_t input = 0, output = 0;  // tokens
  double usd = 0;                      // 0 with tokens: no price is known
  std::vector<std::string> models;
};
struct Navigation {
  std::string profile;
  std::vector<Answer> answers;
  std::optional<Bill> bill;
  Share hit_any, alone, homes;
  double mrr = 0, recall = 0, precision = 0;  // means
  [[nodiscard]] Share hit_at(std::size_t k, bool kind_reading = false) const;
};
// `lines`: of each subject.
Navigation navigate(const project::Words& words, const std::vector<Subject>& subjects, const std::vector<int>& lines, const std::vector<Question>& questions, const Variant& v);

std::string to_text(const Navigation& n);
// What only one of two runs over the same questions finds among the first three, and how likely chance alone makes it.
std::string compared(const Navigation& first, const Navigation& second);
nlohmann::json to_json(const Navigation& n);  // karkas.spec.navigation/1
Result<Navigation> navigation_from_json(const nlohmann::json& j);

// How two shares over the same questions differ, the second minus the first, with the 95 % interval of Newcombe (1998, method 10).
struct Difference {
  double value = 0, low = -1, high = 1;
};
Difference paired(double both, double only_first, double only_second, double neither);

// Whether the formulas a cheaper model wrote may take the place of those of a better one (docs/adr/0097): the search has to find as much
// among the first three, but for so many points, and that has to be shown by the interval; a part has to cost so many times less.
struct AcceptOptions {
  double points = 5, times = 3;
};
struct Verdict {
  bool accepted = false;
  std::string text;
};
Result<Verdict> accept(const Navigation& first, const Navigation& second, const AcceptOptions& o);

}  // namespace kk::guarantees
