#pragma once
// The agents of Karkas itself (the modes "api" and "mcp") are switched off for now (docs/adr/0128): the AI of the user does the work in its own
// chat. Their code stays and its tests run, and nobody gets them by a setting. To bring them back: true in own_agents.cpp.

namespace kk::project {

// Where they are off load_config gives "tool" whatever a file says, no model is called for them, and none with a key is looked for, connected
// or offered.
[[nodiscard]] bool own_agents_on();

inline constexpr const char* kOwnAgentsOff =
    "the agents of Karkas are switched off for now: your own AI does the work in its chat. Connect it: karkas ai connect claude (or cursor, codex, ...)";

}  // namespace kk::project
