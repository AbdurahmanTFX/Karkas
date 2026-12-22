// karkas spec replay, karkas spec measure (docs/adr/0095): what the formulas are worth, in numbers. No model is asked.
#include <algorithm>
#include <iostream>
#include <nlohmann/json.hpp>
#include <string>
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
    const auto j = nlohmann::json::parse(text_of(file), nullptr, false);
    if (j.is_discarded()) die(file + " is no JSON");
    const auto questions = guarantees::questions_from_json(j);
    if (!questions) die(questions.error().message);
    auto idx = open_index(app.root());
    const auto book = open_book(*idx);
    const auto first = measured(*book, *questions, profile);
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
}

}  // namespace kk::cli
