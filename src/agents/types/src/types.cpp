#include "kk/agents/types.hpp"

#include <string_view>

namespace kk::agents {

std::string_view to_string(Role r) {
  switch (r) {
    case Role::Architect: return "architect";
    case Role::Orchestrator: return "orchestrator";
    case Role::Navigator: return "navigator";
    case Role::Worker: return "worker";
    case Role::Tester: return "tester";
    case Role::Designer: return "designer";
    case Role::Answerer: return "answerer";
    case Role::Assistant: return "assistant";
  }
  return "?";
}

}  // namespace kk::agents
