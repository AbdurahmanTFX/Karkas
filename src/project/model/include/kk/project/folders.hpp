#pragma once
// The folders of a block have usual names (api/, impl/, tests/, mocks/ of a folder under blocks/); a project may call them otherwise: the
// line "dirs" of project.ksl (docs/adr/0001).
#include <string>
#include <string_view>

namespace kk::project {

struct Dirs;

// A text that says the usual names, in the names of this project: "impl/ring.cpp" -> "src/ring.cpp". For what an agent or a human reads
// (docs/adr/0100), not for text that names real files already. tests/integration/ is called the same everywhere.
std::string in_own_folders(std::string_view text, const Dirs& dirs);

}  // namespace kk::project
