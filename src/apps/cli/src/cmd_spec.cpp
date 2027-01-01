// karkas spec (docs/adr/0095): the formulas of the parts of the blocks. What is known, the search by guarantees, the code of a
// part with what the others promise it, and writing: the division, a formula, "it still holds".
#include <fmt/format.h>

#include <algorithm>
#include <iostream>
#include <iterator>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "app.hpp"
#include "kk/agents/engine.hpp"
#include "kk/agents/finding_options.hpp"
#include "kk/agents/marking_options.hpp"
#include "kk/agents/proving_options.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/book.hpp"
#include "spec.hpp"

namespace kk::cli {

std::unique_ptr<guarantees::Book> open_book(analysis::Index& idx) {
  auto b = guarantees::Book::open(idx, analyzer());
  if (!b) die(b.error().str());
  return std::move(*b);
}

Result<std::unique_ptr<edit::Marks>> open_marks(analysis::Index& idx) {
  const auto b = guarantees::Book::open(idx, analyzer());
  if (!b) return std::unexpected(b.error());
  auto m = std::make_unique<edit::Marks>((*b)->schema(), (*b)->graph());
  if (auto r = m->carry_renames(); !r) return std::unexpected(r.error());
  return m;
}

Result<std::string> mark_part(analysis::Index& idx, const std::string& part, const std::string& json) {
  const auto j = nlohmann::json::parse(json, nullptr, false);
  if (j.is_discarded()) return kk::fail("args", "the formula is no JSON");
  const auto d = edit::draft_from_json(j);
  if (!d) return std::unexpected(d.error());
  auto m = open_marks(idx);
  if (!m) return std::unexpected(m.error());
  const auto r = (*m)->write_formula(part, *d);
  if (!r) return std::unexpected(r.error());
  if (!r->problems.empty()) return kk::fail("formula", edit::to_text(*r));
  return edit::to_text(*r);
}

std::string text_of(const std::string& file) {
  if (file == "-") return {std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>()};
  auto t = base::read_file(file);
  if (!t) die(t.error().str());
  return *t;
}

namespace {

std::string or_die(Result<std::string> r) {
  if (!r) die(r.error().message);
  return *r;
}

std::unique_ptr<edit::Marks> writer(App& app) {
  auto idx = open_index(app.root());
  auto m = open_marks(*idx);
  if (!m) die(m.error().str());
  return std::move(*m);
}

void questions(CLI::App& spec, App& app) {
  static std::string task, profile = "v1.1", why, what, part, about;
  static int top = 12, budget = 0;
  static bool json = false;

  auto* search = spec.add_subcommand("search", "the parts whose guarantees answer a task; no model is asked");
  search->add_option("task", task, "\"repair: decodes(block) @multithread; reports(error, user)\" (add | change | repair), or JSON")->required();
  search->add_option("--profile", profile, "v1.1 (default) or legacy");
  search->add_option("--top", top, "rows to show (default 12)");
  search->add_option("--why", why, "block:part or a block: why it is found or not, claim by claim, instead of the rows");
  search->add_flag("--json", json, "the whole answer as JSON (karkas.spec.search/1)");
  search->callback([&app] {
    auto idx = open_index(app.root());
    std::cout << or_die(guarantees::find_text(*open_book(*idx), task, {profile, static_cast<std::size_t>(std::max(top, 1)), json, why}));
  });

  auto* card = spec.add_subcommand("card", "what a part (lib.fse:table), a block, a group or the project guarantees and relies on; of a guarantee (lib.fse:table.G1): who relies on it");
  card->add_option("what", what, "block, block:part or \"block:part.G1, block:part.G2\"; none: the project");
  card->callback([&app] {
    auto idx = open_index(app.root());
    std::cout << or_die(guarantees::card_text(*open_book(*idx), what));
  });

  auto* slice = spec.add_subcommand("slice", "the code of a part with the guarantees of the parts around it, for whoever works on it");
  slice->add_option("part", part, "block:part; the block alone when it is one part")->required();
  slice->add_option("--budget", budget, "tokens; the neighbours tied least are left out first (default: everything)");
  slice->callback([&app] {
    auto idx = open_index(app.root());
    std::cout << or_die(guarantees::slice_text(*open_book(*idx), part, budget));
  });

  auto* words = spec.add_subcommand("words", "the words claims are made of: predicates, types, conditions, areas, rules");
  words->add_option("about", about, "only words with this in the name or the description");
  words->callback([&app] {
    auto s = project::load_schema(app.root());
    if (!s) die(s.error().str());
    std::cout << guarantees::words_text(s->words, about);
  });
}

void writing(CLI::App& spec, App& app) {
  static std::string block, part, file, out;
  static std::vector<std::string> ids;
  static bool all = false, human = false, keep = false, tested = false;

  auto* divide = spec.add_subcommand("divide", "divide blocks into parts of 60 to 400 lines and write them on the cards; no model is asked");
  divide->add_option("block", block, "a leaf");
  divide->add_flag("--all", all, "every block that is not divided yet");
  divide->add_flag("--keep", keep, "do not divide further what grew too large, only say it");
  divide->callback([&app] {
    if (block.empty() != all) die("name a block or give --all");
    auto m = writer(app);
    std::vector<std::string> blocks;
    if (!all) blocks.push_back(block);
    for (const auto& p : m->assembly().parts) {
      if (all && !p.declared) blocks.push_back(p.block);
    }
    std::size_t parts = 0;
    for (const auto& id : blocks) {
      const auto d = m->divide(id, !keep);
      if (!d) die(d.error().message);
      std::vector<std::string> names;
      for (const auto& p : d->parts) names.push_back(p.name);
      parts += names.size();
      std::cout << id << ": " << base::join(names, ", ") << "\n";
      for (const auto& n : d->notes) std::cout << "  " << n << "\n";
    }
    std::cout << blocks.size() << " blocks, " << parts << " parts\n";
  });

  auto* write = spec.add_subcommand("write", "write the formula of a part from JSON: {\"gives\": [{\"claim\", \"evidence\"}], \"needs\": [{\"claim\"}], \"words\": [...]}");
  write->add_option("part", part, "block:part")->required();
  write->add_option("file", file, "a file, - for the standard input")->required();
  write->callback([&app] {
    auto idx = open_index(app.root());
    std::cout << or_die(mark_part(*idx, part, text_of(file)));
  });

  auto* holds = spec.add_subcommand("holds", "the guarantees of a part hold for the code as it is now");
  holds->add_option("part", part, "block:part");
  holds->add_option("ids", ids, "G1 G2 (none: the whole formula)");
  holds->add_flag("--human", human, "a human looked at them and confirms them");
  holds->add_flag("--tested", tested, "every guarantee behind its code that is trusted by its tests, when karkas spec tests saw them pass on this code");
  holds->callback([&app] {
    if (tested) {
      if (!part.empty()) die("--tested looks at all guarantees, it takes no part");
      confirm_tested(app);
      return;
    }
    if (part.empty()) die("which part? block:part, or --tested");
    const auto r = writer(app)->still_holds(part, ids, human ? edit::Says::Human : edit::Says::Code);
    if (!r) die(r.error().message);
    if (!r->problems.empty()) die(edit::to_text(*r));
    std::cout << edit::to_text(*r);
  });

  auto* to = spec.add_subcommand("export", "the formulas as JSON cards (karkas.spec.card/1.1)");
  to->add_option("file", out, "a file (none: the standard output)");
  to->callback([&app] {
    auto idx = open_index(app.root());
    const auto text = base::dump_json(edit::cards_to_json(open_book(*idx)->assembly()), 2) + "\n";
    if (out.empty()) std::cout << text;
    else if (auto r = base::write_file(out, text); !r) die(r.error().str());
  });

  auto* from = spec.add_subcommand("import", "formulas from JSON cards: a list, or {\"cards\": [...], \"concepts\": {...}}");
  from->add_option("file", file, "a file, - for the standard input")->required();
  from->callback([&app] {
    const auto j = nlohmann::json::parse(text_of(file), nullptr, false);
    if (j.is_discarded()) die(file + " is no JSON");
    auto m = writer(app);
    const auto r = edit::import_cards(*m, j);
    if (!r.written.empty()) std::cout << "written: " << base::join(r.written, ", ") << "\n";
    for (const auto& p : r.problems) std::cerr << p << "\n";
    if (r.written.empty()) die("no formula was written");
  });
}

void by_models(CLI::App& spec, App& app) {
  static agents::MarkingOptions o;
  static bool dry = false;
  auto* mark = spec.add_subcommand("mark", "a model writes the formulas of the parts that have none or whose code changed, the program checks each (role marker)");
  mark->add_option("what", o.what, "a part (block:part), a block or a group; none: the project");
  mark->add_flag("--behind", o.behind, "only parts whose code changed under their formula");
  mark->add_flag("--again", o.again, "also the parts whose formula is in order");
  mark->add_flag("--afresh", o.afresh, "drop the formulas that are there first, a human's too, and have all written by a model that never saw them: to compare another model, in a copy of the project (docs/own-model.md)");
  mark->add_option("--about", o.about, "only parts without a formula whose code speaks of this text, the best first ([spec] fog of them)");
  mark->add_option("--parts", o.parts, "at most so many");
  mark->add_option("--budget", o.budget_usd, "USD; it stops between two parts and says what is left (default: [spec] budget_usd)");
  mark->add_flag("--dry-run", dry, "only say which parts, how many tokens and the price; no model is asked");
  mark->callback([&app] {
    const auto e = engine(app);
    out(dry ? e->mark_estimate(o) : e->mark(o));
  });

  static agents::LessonOptions l;
  auto* lessons = spec.add_subcommand("lessons", "the formulas there are as questions with their answers, for a model of your own (docs/own-model.md); no model is asked");
  lessons->add_option("file", l.file, "where they go: a line of JSON each, {\"messages\": [...], \"karkas\": {...}}")->required();
  lessons->add_option("what", l.what, "of a part (block:part), a block or a group; none: the project");
  lessons->add_option("--trust", l.trust, "only formulas whose guarantees are vouched for by tests (test, the default) or a human (human), or code: any that fits its code");
  lessons->callback([&app] { out(engine(app)->lessons(l)); });

  static agents::FindingOptions f;
  static bool localize = false, no_mark = false;
  auto* find = spec.add_subcommand("find", "a model says a request in the words of the dictionary (role translator), the program searches the guarantees");
  find->add_option("request", f.text, "in your own words; claims are for `karkas spec search`")->required();
  find->add_flag("--bug", f.bug, "something works wrongly");
  find->add_flag("--localize", localize, "for a bug: a model reads the parts found first and names the lines (role localizer)");
  find->add_flag("--no-mark", no_mark, "write no formula on the way, only name the parts without one");
  find->add_option("--top", f.top, "rows");
  find->callback([&app] {
    if (localize) f.localize = true;
    f.mark = !no_mark;
    out(engine(app)->find(f));
  });

  static agents::ProvingOptions p;
  static bool only_say = false;
  auto* link = spec.add_subcommand("link", "a model says which guarantees each test checks and by which lines, the program looks at these lines (role linker); after karkas spec tests");
  link->add_option("what", p.what, "only the tests of this block or group");
  link->add_option("--tests", p.tests, "at most so many");
  link->add_flag("--again", p.again, "also tests that were asked about before with the same guarantees");
  link->add_option("--budget", p.budget_usd, "USD; it stops between two tests and says what is left (default: [spec] budget_usd)");
  link->add_flag("--dry-run", only_say, "only say which tests, how many tokens and the price; no model is asked");
  link->callback([&app] {
    const auto e = engine(app);
    out(only_say ? e->link_estimate(p) : e->link(p));
  });

  static std::string block;
  auto* prove = spec.add_subcommand("prove", "a tester who does not see the code writes tests for the guarantees of a block that have none (role tester); one that fails becomes a bug for you");
  prove->add_option("block", block, "a block with a formula")->required();
  prove->callback([&app] { out(engine(app)->prove(block)); });
}

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* spec = cli.add_subcommand("spec", "formulas: what each part of a block guarantees, and the search by it (ADR 0095)");
  spec->require_subcommand(0, 1);
  spec->callback([&app, spec] {
    if (!spec->get_subcommands().empty()) return;
    auto idx = open_index(app.root());
    std::cout << guarantees::overview_text(*open_book(*idx));
  });
  questions(*spec, app);
  writing(*spec, app);
  by_models(*spec, app);
  add_measures(*spec, app);
  add_evidence(*spec, app);
  add_review(*spec, app);
});

}  // namespace
}  // namespace kk::cli
