#pragma once
// Facts of TypeScript (and TSX), Rust and Java by their tree-sitter grammars and tag queries (docs/adr/0067):
// declarations with their scope, parameters and visibility, the imports and the called names, in the shape of
// the lexical analysis (index::FileFacts, docs/adr/0051), which stays the way for every other language and the
// fallback when a grammar cannot read a file.
#include <optional>
#include <string>
#include <string_view>

#include "kk/core/lang.hpp"
#include "kk/index/analyzer.hpp"

namespace kk::code {

// nullopt: the language has no grammar here. `file` picks TSX for .tsx; `interface_file`: every declaration
// is public (.d.ts).
std::optional<index::FileFacts> analyze_tags(const core::Language& lang, std::string_view text, bool interface_file = false,
                                             std::string_view file = {});
// Changes when the grammars or the queries change (part of the analyzer's version: cached facts are redone).
std::string tags_version();

}  // namespace kk::code
