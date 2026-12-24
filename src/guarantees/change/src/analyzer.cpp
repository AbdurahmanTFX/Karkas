// The analyzer of the program: drift and formulas.
#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/drift.hpp"
#include "kk/analysis/units.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

namespace {

class Analyzer final : public analysis::ICodeAnalyzer {
 public:
  analysis::FileFacts analyze(const analysis::CodeFile& file, std::string_view content) override { return drift_.analyze(file, content); }
  analysis::CheckOutput check(const project::Schema& schema, const analysis::IndexFacts& facts) override {
    auto out = drift_.check(schema, facts);
    if (std::ranges::none_of(schema.blocks, [](const project::Block& b) { return !b.parts.empty(); })) return out;
    const auto graph = analysis::build_units(schema, facts);
    auto more = check_formulas(assemble(schema, graph));
    out.issues.insert(out.issues.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    std::ranges::stable_sort(out.issues, [](const project::Issue& a, const project::Issue& b) { return std::tie(a.loc.file, a.loc.line, a.code) < std::tie(b.loc.file, b.loc.line, b.code); });
    return out;
  }
  // What the drift rules say of themselves, and the hash of the sources of the formulas (ADR 0029).
  [[nodiscard]] std::string version() const override { return drift_.version() + "+" + KK_FORMULA_VERSION; }

 private:
  analysis::CodeAnalyzer drift_;
};

}  // namespace

std::unique_ptr<analysis::ICodeAnalyzer> code_analyzer() { return std::make_unique<Analyzer>(); }

std::vector<project::Issue> check_code(const project::Schema& schema) {
  Analyzer an;
  return analysis::check_drift(schema, &an);
}

}  // namespace kk::guarantees
