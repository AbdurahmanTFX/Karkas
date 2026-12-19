#pragma once
// The analysis of code (8.1: C and C++ by tree-sitter, other languages by their tags and words) and the deterministic drift
// checks D01–D12 (8.2).
#include <memory>
#include <string>
#include <string_view>

#include "kk/analysis/analyzer.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

class CodeAnalyzer final : public ICodeAnalyzer {
 public:
  // Extracts #include directives, declarations of api/ files (classes, structs, enums,
  // aliases, functions, methods with parameter counts and signatures), function
  // definitions and called names in other files.
  FileFacts analyze(const CodeFile& file, std::string_view content) override;
  // D01–D12 over the whole schema plus resolved include/call references.
  CheckOutput check(const project::Schema& schema, const IndexFacts& facts) override;
  // The hash of the sources of the analysis (ADR 0029, 0093): a change of analyze() or check() comes with another
  // one, so the index analyzes and checks again.
  [[nodiscard]] std::string version() const override;
};

// The analyzer of the program, for who needs no more than the interface.
std::unique_ptr<ICodeAnalyzer> code_analyzer();

}  // namespace kk::analysis
