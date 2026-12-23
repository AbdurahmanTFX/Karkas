// karkas spec replay, karkas spec measure (docs/adr/0095), karkas spec accept (docs/adr/0097): what the formulas are worth, in numbers.
// No model is asked.
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "app.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/guarantees/history.hpp"
#include "kk/guarantees/measure.hpp"
#include "spec.hpp"

namespace kk::cli {

namespace {

guarantees::Navigation measured(const guarantees::Book& book, const std::vector<guarantees::Question>& questions, const std::string& profile) {
  const auto v = guarantees::variant_of(profile);
  if (!v) die(v.error().message);
  std::vector<int> lines;
  for (const auto& p : book.assembly().parts) lines.push_back(p.lines);
  return guarantees::navigate(book.schema().words, book.subjects(), lines, questions, *v);
}

nlohmann::json json_of(const std::string& file) {
  auto j = nlohmann::json::parse(text_of(file), nullptr, false);
  if (j.is_discarded()) die(file + " is no JSON");
  return j;
}

guarantees::Navigation measure_in(const std::string& file) {
  auto n = guarantees::navigation_from_json(json_of(file));
  if (!n) die(file + ": " + n.error().message);
  return std::move(*n);
}

// What the runs took that wrote and checked formulas in this project, and about how many parts a marker was asked.
guarantees::Bill bill_of(analysis::Index& idx) {
  guarantees::Bill b;
  std::set<std::string> models;
  for (const auto& r : idx.runs()) {
    if (r.role != "marker" && r.role != "critic") continue;
    if (r.role == "marker" && r.attempt <= 1) ++b.parts;
    b.input += r.input_tokens + r.cache_write_tokens + r.cache_read_tokens;
    b.output += r.output_tokens;
    b.usd += r.cost_usd;
    models.insert(r.model);
  }
  b.models.assign(models.begin(), models.end());
  return b;
}

}  // namespace

void add_measures(CLI::App& spec, App& app) {
  static std::string range, file, profile = "v1.1", against;
  static int commits = 40;
  static bool json = false;

  auto* replay = spec.add_subcommand("replay", "what it would have cost to look at the last commits again: whole blocks, their parts, the changed functions");
  replay->add_option("--commits", commits, "how many of the last ones (default 40)");
  replay->add_option("--range", range, "as git takes it: v1.0..HEAD");
  replay->callback([&app] {
    auto idx = open_index(app.root());
    const auto book = open_book(*idx);
    const auto c = guarantees::commits_of(app.root(), commits, range);
    if (!c) die(c.error().message);
    std::cout << guarantees::to_text(guarantees::replay(book->assembly(), *c, *analyzer()));
  });

  auto* measure = spec.add_subcommand("measure", "how well the search finds places that are known");
  measure->add_option("questions", file, "JSON: [{\"id\", \"text\", \"formula\": \"repair: decodes(block)\", \"truth\": [\"block\" or \"block:part\"]}]; - = standard input")->required();
  measure->add_option("--profile", profile, "v1.1 (default) or legacy, with switches: v1.1-closure, legacy+roles");
  measure->add_option("--against", against, "a second profile, compared with the first one");
  measure->add_flag("--json", json, "karkas.spec.navigation/1");
  measure->callback([&app] {
    const auto questions = guarantees::questions_from_json(json_of(file));
    if (!questions) die(questions.error().message);
    auto idx = open_index(app.root());
    const auto book = open_book(*idx);
    auto first = measured(*book, *questions, profile);
    first.bill = bill_of(*idx);
    if (against.empty()) {
      std::cout << (json ? base::dump_json(guarantees::to_json(first), 2) + "\n" : guarantees::to_text(first));
      return;
    }
    const auto second = measured(*book, *questions, against);
    if (json) {
      std::cout << base::dump_json(nlohmann::json::array({guarantees::to_json(first), guarantees::to_json(second)}), 2) << "\n";
    } else {
      std::cout << guarantees::to_text(first) << "\n" << guarantees::to_text(second) << "\n" << guarantees::compared(first, second);
    }
  });

  static std::string better, cheaper;
  static guarantees::AcceptOptions o;
  auto* accept = spec.add_subcommand("accept", "whether the formulas of a cheaper model may take the place of those of a better one: of two copies of the project, each with the formulas of one, what karkas spec measure --json says to the same questions");
  accept->add_option("first", better, "the file of the better model")->required();
  accept->add_option("second", cheaper, "the file of the cheaper one")->required();
  accept->add_option("--points", o.points, "so many points less it may find among the first three (default 5)");
  accept->add_option("--times", o.times, "so many times less a part has to cost (default 3)");
  accept->callback([] {
    const auto v = guarantees::accept(measure_in(better), measure_in(cheaper), o);
    if (!v) die(v.error().message);
    std::cout << v->text;
    if (!v->accepted) std::exit(1);
  });
}

}  // namespace kk::cli
