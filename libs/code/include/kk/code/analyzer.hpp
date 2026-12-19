#pragma once
// C++ code analysis with tree-sitter (8.1) and the deterministic drift checks D01–D12 (8.2).
#include <string>
#include <string_view>

#include "kk/index/analyzer.hpp"

namespace kk::code {

class CppAnalyzer final : public index::ICodeAnalyzer {
 public:
  // Extracts #include directives, declarations of api/ files (classes, structs, enums,
  // aliases, functions, methods with parameter counts and signatures), function
  // definitions and called names in other files.
  index::FileFacts analyze(const index::CodeFile& file, std::string_view content) override;
  // D01–D12 over the whole schema plus resolved include/call references.
  index::CheckOutput check(const core::Schema& schema, const index::IndexFacts& facts) override;
  // The hash of the sources of the analysis (ADR 0029, 0093): a change of analyze() or check() comes with another
  // one, so the index analyzes and checks again.
  [[nodiscard]] std::string version() const override;
};

}  // namespace kk::code
