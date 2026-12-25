#pragma once
// Facts of TypeScript (and TSX), Rust and Java by their tree-sitter grammars and tag queries (docs/adr/0067):
// declarations with their scope, parameters and visibility, the imports and the called names, in the shape of
// the lexical analysis (analysis::FileFacts, docs/adr/0051), which stays the way for every other language and the
// fallback when a grammar cannot read a file.
#include <optional>
#include <string>
#include <string_view>

#include "kk/analysis/analyzer.hpp"
#include "kk/project/lang.hpp"

namespace kk::analysis {

// nullopt: the language has no grammar here. `file` picks TSX for .tsx; `interface_file`: every declaration
// is public (.d.ts).
std::optional<FileFacts> analyze_tags(const project::Language& lang, std::string_view text, bool interface_file = false,
                                             std::string_view file = {});
}  // namespace kk::analysis
