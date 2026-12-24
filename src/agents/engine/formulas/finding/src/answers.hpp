#pragma once
// The tools the models of the search answer with, and what the program makes of their answers.
#include <cstddef>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/task.hpp"
#include "kk/project/words.hpp"

namespace kk::agents {

Tool request_tool();
Result<guarantees::Task> task_of(const nlohmann::json& answer);
// Types, conditions and areas as lines of words.ksl; the rules of the project are applied by the program and not shown.
std::string all_words(const project::Words& words);

struct Cause {
  std::string part, file;
  int from = 0, to = 0;
  std::string confidence, reason;
  [[nodiscard]] std::string str() const;  // "src/fse.cpp:3-6 (high) it doubles"
};
Tool cause_tool();
// Reads the answer into `causes` and `more`; what is wrong with it, "" when nothing is. Only the parts that were shown and lines
// of them may be named.
std::string causes_of(const guarantees::Assembly& a, const std::vector<std::size_t>& shown, const nlohmann::json& answer, std::vector<Cause>& causes, std::vector<std::string>& more);

}  // namespace kk::agents
