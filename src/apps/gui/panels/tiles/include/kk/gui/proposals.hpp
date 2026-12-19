#pragma once
#include <string>

#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

// What can be done with a proposal of the notes assistant (ADR 0039): show, approve, reject (the chat, the side bar).
void proposal_buttons(State& s, const Model* m, const std::string& id);

}  // namespace kk::gui
