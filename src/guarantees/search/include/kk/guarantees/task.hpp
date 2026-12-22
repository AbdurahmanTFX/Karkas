#pragma once
// The formula of a task (docs/adr/0095): what has to become true, written in the words of the project.
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/words.hpp"

namespace kk::guarantees {

struct Symptom {
  project::Claim claim;
  std::string observed;  // "missing", "a wrong value"
};

struct Task {
  std::string id;
  std::string kind = "add";              // add | change | repair
  std::vector<project::Claim> need;      // add: new; change: how it shall be; repair: what is broken now
  std::vector<project::Claim> given;     // the text says it is there already
  std::vector<std::string> context;      // conditions of the whole task
  std::vector<std::string> preserve;     // areas whose definition must not change
  std::vector<std::string> exclude;      // the same as the first experiment wrote it; only the profile `legacy` reads it
  std::vector<Symptom> symptom;          // repair: where it shows; the search does not use it
  std::string confidence;                // high | medium | low
  std::vector<std::string> proposed;     // words the dictionary lacks
  std::string notes;
};

// karkas.spec.task/1.1. A need is {"claim": "...", "when": [...]} or a line "claim @cond".
Result<Task> task_from_json(const nlohmann::json& j);
nlohmann::json task_to_json(const Task& t);
// One line, for a person and for a ticket: "repair: decodes(block) @multithread; reports(error_message, user) | given: ... |
// when: legacy & dict_mode | preserve: frame_format | symptom: ...". Only the claims have to be there.
Result<Task> parse_task(std::string_view line);
std::string task_line(const Task& t);
// What of it the dictionary cannot read, a sentence each.
std::vector<std::string> check_task(const project::Words& words, const Task& t);

}  // namespace kk::guarantees
