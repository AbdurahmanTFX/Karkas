#include "kk/analysis/code_analyzer.hpp"

#include <algorithm>
#include <tuple>
#include <utility>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/cpp_facts.hpp"
#include "kk/analysis/drift.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/analysis/tags.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/page.hpp"
#include "kk/project/schema.hpp"
#include "rules.hpp"

namespace kk::analysis {

FileFacts CodeAnalyzer::analyze(const CodeFile& file, std::string_view content) {
  if (project::is_page_file(file.path)) return {};  // a page has no symbols and calls; what it loads is checked by D11
  // Other languages: the lexical analysis (ADR 0051); C and C++ (and a file without a path): tree-sitter.
  if (const auto* lang = project::language_of(file.path); lang != nullptr && lang->id != "cpp") {
    const bool interface = file.role == "api" || project::is_interface_file(file.path);
    // TypeScript, Rust and Java: their grammars (docs/adr/0067); the lexical analysis for the rest.
    if (auto f = analyze_tags(*lang, content, interface, file.path)) return std::move(*f);
    return analyze_lexical(*lang, content, interface, file.path);
  }
  return analyze_cpp(content, file.role == "api", file.path, file.build.get());
}

std::unique_ptr<ICodeAnalyzer> code_analyzer() { return std::make_unique<CodeAnalyzer>(); }

std::string CodeAnalyzer::version() const { return KK_ANALYSIS_VERSION; }

CheckOutput CodeAnalyzer::check(const project::Schema& schema, const IndexFacts& facts) {
  CheckOutput out;
  if (project::is_notes_project(schema.project)) return out;  // notes hold no code to drift from (docs/adr/0038)
  CodeMap code(schema, facts);
  rules::references(code, out);
  rules::cards(code, out);
  rules::tests(code, out);
  rules::pages(code, out);
  for (auto& i : handed_key_issues(schema, facts.files)) out.issues.push_back(std::move(i));  // D12 (docs/adr/0091)
  rules::calls_made(code, out);
  rules::bodies(code, out);
  rules::orphans(code, out);
  rules::generated_build(code, out);
  std::stable_sort(out.issues.begin(), out.issues.end(), [](const project::Issue& a, const project::Issue& b) {
    return std::tie(a.loc.file, a.loc.line, a.code) < std::tie(b.loc.file, b.loc.line, b.code);
  });
  return out;
}

}  // namespace kk::analysis
