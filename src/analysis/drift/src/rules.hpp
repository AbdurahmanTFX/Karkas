#pragma once
#include "code_map.hpp"

#include <set>
#include <string>

#include "kk/analysis/analyzer.hpp"

namespace kk::analysis {

// The drift rules (8.2): what the code of a project says against its cards. Each takes the same map of the code and
// adds what it finds to `out`; D12 is handed_key_issues() (kk/analysis/drift.hpp).
namespace rules {

// D01, D02 and D09, and where every include, import and call of the code goes (out.refs).
void references(CodeMap& m, CheckOutput& out);
// D05: an api/ changed after it was frozen. D03 and D04: the types and functions of a card that its api/ does not have.
void cards(CodeMap& m, CheckOutput& out);
// D08: a leaf without tests.
void tests(CodeMap& m, CheckOutput& out);
// D10: a call link the caller's code never makes (docs/adr/0085): the card promises a connection that is not there.
// Of the imported blocks when `imported`, else of the others.
void calls_made(CodeMap& m, CheckOutput& out, bool imported = false);
// D13: a function an api/ declares and no file of the project writes (docs/adr/0123): it builds until somebody calls it.
void bodies(CodeMap& m, CheckOutput& out);
// D11: a page that loads a file nobody wrote, or a module as a classic script (docs/adr/0086): the browser shows an
// unstyled or dead page and no test sees it.
void pages(CodeMap& m, CheckOutput& out);
// D06: code files outside block folders.
void orphans(CodeMap& m, CheckOutput& out);
// D07: generated CMakeLists.txt edited by hand, or stale.
void generated_build(CodeMap& m, CheckOutput& out);

void add(CheckOutput& out, std::string code, char severity, std::string block, std::string message, std::string file, int line);
// The identifiers of the code of `file` that are in no comment and in no text of three quotes: its name says the language.
std::vector<std::string> identifiers_outside_comments(std::string_view text, const std::string& file);

}  // namespace rules

}  // namespace kk::analysis
