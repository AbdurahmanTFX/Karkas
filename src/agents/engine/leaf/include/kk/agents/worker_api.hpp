#pragma once
// What a worker may do with the api/ of its own block in a ticket (ADR 0020, 0027), and what becomes of it afterwards.
#include <string>

#include "kk/agents/desk.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// The access to the own api/ and the words that tell the worker of it.
struct OwnApi {
  ApiAccess access = ApiAccess::None;
  std::string note;
};

// A frozen api lets constant values change (tuning a number is not a contract change); an api unfrozen by an approved
// @change is brought in line with the card by the worker itself. Outside tickets api/ is read-only, and so it is for
// a run whose job is not the block's own code (`writes_api`).
OwnApi own_api(Desk& desk, const project::Schema& s, const project::Block& card, const std::string& ticket, bool writes_api);

// The note after a change of the card was approved in the run: the access is then ApiAccess::Full.
std::string approved_api_note(const project::Block& card, bool files_only);

// The run wrote to the api/: what it may keep is frozen again with the new text. Returns what is said of it.
std::string settle_own_api(Desk& desk, const project::Block& card, ApiAccess access);

}  // namespace kk::agents
