#pragma once
// How well the search by guarantees finds the place of a change that is known (docs/adr/0095): the numbers a benchmark is
// announced with. No model is asked.
#include <cstddef>
#include <nlohmann/json_fwd.hpp>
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
struct Navigation {
  std::string profile;
  std::vector<Answer> answers;
  Share hit_any, alone, homes;
  double mrr = 0, recall = 0, precision = 0;  // means
  [[nodiscard]] Share hit_at(std::size_t k, bool kind_reading = false) const;
};
// `lines`: of each subject.
Navigation navigate(const project::Words& words, const std::vector<Subject>& subjects, const std::vector<int>& lines, const std::vector<Question>& questions, const Variant& v);

std::string to_text(const Navigation& n);
// What only one of two runs over the same questions finds among the first three, and how likely chance alone makes it.
std::string compared(const Navigation& first, const Navigation& second);
nlohmann::json to_json(const Navigation& n);

}  // namespace kk::guarantees
