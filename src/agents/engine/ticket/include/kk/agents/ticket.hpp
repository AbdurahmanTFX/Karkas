#pragma once
// What a human asks for: a task, a bug, a request about notes; and the run of a ticket down the schema (10, 11, 13.2, 13.3).
#include <string>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"

namespace kk::agents {

// The assistant of a notes project (docs/adr/0039): one run, read-only tools and proposed edits. before: the conversation the
// request goes on from (docs/adr/0098).
Result<std::string> notes(Desk& desk, const std::string& request, const std::string& scope, std::vector<Said> before = {});

VoidResult checked_agent(const std::string& agent);

Result<std::string> task(Desk& desk, const std::string& description, const std::string& scope, const std::string& agent);

Result<std::string> debug(Desk& desk, const std::string& symptom, const std::vector<std::string>& facts,
                              const std::string& origin, const std::string& scope, const std::string& agent);

// force: run even when the last run stopped on something only a human resolves and
// nothing changed since (otherwise refused without starting a model, ADR 0020).
// note: a message of the human about the ticket, added as a fact "human: ..." before the run;
// the run is then forced (the human gave something new) and a closed ticket reopens.
// agent: the one this message is for; a message without one goes the usual way again.
Result<std::string> run_ticket(Desk& desk, const std::string& id, bool force = false, const std::string& note = "",
                                   const std::string& agent = "");

}  // namespace kk::agents
