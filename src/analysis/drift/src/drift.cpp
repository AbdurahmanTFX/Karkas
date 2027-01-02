#include "kk/analysis/drift.hpp"

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/paths.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"

namespace kk::analysis {

std::vector<project::Issue> check_drift(const project::Schema& schema, ICodeAnalyzer* analyzer) {
  CodeAnalyzer drift;
  ICodeAnalyzer& an = analyzer != nullptr ? *analyzer : drift;
  IndexFacts facts;
  facts.files = collect_code_files(schema);
  for (const auto& f : facts.files) {
    if (f.foreign) continue;
    auto text = base::read_file(schema.root / f.path);
    if (text) facts.facts[f.path] = an.analyze(f, *text);
  }
  for (const auto& b : schema.blocks) {
    if (b.has_code()) facts.api_hash[b.id] = block_api_hash(facts.files, b.id);
  }
  auto state = project::StateStore(schema.root).load();
  if (state) facts.state = &*state;
  return an.check(schema, facts).issues;
}

}  // namespace kk::analysis
