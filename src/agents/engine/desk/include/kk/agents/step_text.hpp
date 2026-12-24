#pragma once
// The words the steps of the engine share: reading an agent's answer, a line of a ticket's trail, the errors of the cards.
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

#include "kk/project/ksl.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// The way out of every message about errors of the cards (docs/adr/0086); karkas-gui has no terminal, its chat takes the command.
inline constexpr const char* kCorrectCards =
    "Correct the cards, or let the architect do it: karkas design \"correct the errors of the cards\" (in the chat of karkas-gui: /design ...)\n";

std::string sget(const nlohmann::json& j, const char* k);

std::vector<std::string> sarr(const nlohmann::json& j, const char* k);

std::string shorten(std::string s, std::size_t n);

project::TrailEntry level_entry(int level, std::string role, std::vector<project::Attr> attrs);

std::string issues_text(const std::vector<project::Issue>& issues);

// Errors that are mistakes: a group whose children are not designed yet is none.
bool card_errors(const std::vector<project::Issue>& issues);

}  // namespace kk::agents
