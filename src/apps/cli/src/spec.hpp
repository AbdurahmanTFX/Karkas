#pragma once
// The formulas of the parts (docs/adr/0095) for the commands and the MCP server: `karkas spec`, kk_spec_*.
#include <CLI/CLI.hpp>
#include <memory>
#include <string>

#include "app.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"
#include "kk/build/review.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/book.hpp"

namespace kk::cli {

// Over an index that is up to date.
std::unique_ptr<guarantees::Book> open_book(analysis::Index& idx);
// The writer over the same cards and code; functions with a new name are carried to the cards first.
Result<std::unique_ptr<edit::Marks>> open_marks(analysis::Index& idx);
// Writes what `json` says of a part (edit::draft_from_json) and tells what came of it; what is wrong with it is an error.
Result<std::string> mark_part(analysis::Index& idx, const std::string& part, const std::string& json);

// A file, or the standard input for "-"; the program ends when it cannot be read.
std::string text_of(const std::string& file);
// karkas spec replay, karkas spec measure (cmd_measure.cpp).
void add_measures(CLI::App& spec, App& app);
// karkas spec tests, suspects, mutants, shrink (cmd_evidence.cpp).
void add_evidence(CLI::App& spec, App& app);
// karkas spec review (cmd_review.cpp).
void add_review(CLI::App& spec, App& app);
// Two states of the project of `root` compared by what they guarantee; `before` and `after` are folders with their files.
build::Review review_between(const fs::path& root, const fs::path& before, const fs::path& after);
// The guarantees behind their code whose tests vouch for them hold (karkas spec holds --tested).
void confirm_tested(App& app);

}  // namespace kk::cli
