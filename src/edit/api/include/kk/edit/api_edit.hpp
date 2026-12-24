#pragma once
// Mechanical edits of api/ headers that need no model (ADR 0026). An approved change writes
//   - its constants: "+ const <name> <C++ type> <value> // note" under "~ @block <id>", after the last
//     constexpr of that block's header, in its style;
//   - the declaration of a new fn of a leaf card, when the header lacks that name, every type is one the
//     header can take as it is (builtin, std:: or declared in that header) and the header's style is
//     plain (free functions in a namespace, or one interface of pure virtual methods).
// Anything else stays with the block's worker, who now finds less to do.
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

struct ConstLine {
  std::string block, name, type, value, note;
  int line = 0;
};

// "const kPaceEvery int 10 // points per step" (the text of a diff line, after its "+ ").
bool is_const_line(std::string_view text);

// The const lines of a diff, each with the block selected before it. A malformed line, a removed
// constant or a constant outside a selected block is an error that says how to write it.
Result<std::vector<ConstLine>> change_constants(const std::vector<project::DiffLine>& diff);

// Checks that every constant can be written: its block has code and an api/ header. Empty when fine.
std::string check_constants(const project::Schema& schema, const std::vector<ConstLine>& consts);

// Writes the constants; a name the header already declares is left alone. One line per constant written.
Result<std::vector<std::string>> write_constants(const project::Schema& schema, const std::vector<ConstLine>& consts);

// Declares the fn lines that `diff` adds to existing leaf cards (see above). One line per declaration.
std::vector<std::string> write_declarations(const project::Schema& schema, const std::vector<project::DiffLine>& diff);

// The header of every block that has code and fn lines but nothing in api/ (docs/adr/0085): api/<name>.hpp with the fn
// lines of its card, in the types, names and namespace its code defines them with, else in the card's own. Without it
// the blocks that use this one guess its declarations, and no worker may write them. `scope`: only blocks inside it.
struct ApiFromCard {
  std::vector<std::string> written;  // the headers, relative to the project root
  std::vector<std::string> left;     // "<block>: why" where the card and the code do not say enough: an agent's work
};
Result<ApiFromCard> write_missing_api(const project::Schema& schema, const std::vector<std::string>& scope = {});

// "vector<Line>" → "std::vector<Line>", "string" → "std::string" (KSL types to C++).
std::string cxx_type(std::string_view ksl);

}  // namespace kk::edit
