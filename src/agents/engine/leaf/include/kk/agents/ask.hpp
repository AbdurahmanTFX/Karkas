#pragma once
// ask(block, question): a short cheap agent of the block, or its code when that is small (10.5); and the tools of the
// agents that decide over the schema, wired to it.
#include <map>
#include <string>

#include "kk/agents/desk.hpp"
#include "kk/agents/schema_tools.hpp"

namespace kk::agents {

std::string ask(Desk& desk, const std::string& block, const std::string& question, const std::string& tid);

SchemaCallbacks callbacks(Desk& desk, const std::string& tid, const std::map<std::string, std::string>* answered = nullptr);

}  // namespace kk::agents
