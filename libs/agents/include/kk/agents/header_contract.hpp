#pragma once
// The contract a code file is to others (ADR 0020, 0027, 0051): what an edit of it may change without breaking them.
#include <filesystem>
#include <string>
#include <string_view>

namespace kk::agents {

// The contract shape of a header: comments dropped, initializers of constexpr constants
// replaced by a placeholder, whitespace collapsed. Two headers with the same shape declare
// the same contract; only values differ.
std::string api_shape(std::string_view header);
// True when `after` keeps every declaration of `before` and adds at most new constexpr
// constants (plus changed values): nothing a user of the header can break on.
bool api_values_or_new_constants(std::string_view before, std::string_view after);
// The header of an imported block after an edit keeps every declaration other code can see (outside
// private sections; bodies, initial values and comments do not count) and adds at most public
// constants and #include lines (ADR 0027). `why` names the first declaration that breaks it.
bool header_contract_kept(std::string_view before, std::string_view after, std::string* why = nullptr);
// The same for any contract file of an imported block (ADR 0051): a C/C++ header as above; a file of
// another language keeps its public names (functions, methods, types, shell subcommands) with their
// parameter counts and adds none; private names and bodies are free.
bool contract_kept(const std::filesystem::path& file, std::string_view before, std::string_view after, std::string* why = nullptr);

}  // namespace kk::agents
