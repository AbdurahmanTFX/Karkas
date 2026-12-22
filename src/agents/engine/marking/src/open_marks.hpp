#pragma once
#include <memory>

#include "kk/agents/desk.hpp"
#include "kk/base/error.hpp"
#include "kk/edit/marks.hpp"

namespace kk::agents {

// The writer of formulas over the cards and the code as they are now; functions with a new name are carried to the cards.
Result<std::unique_ptr<edit::Marks>> open_marks(Desk& desk, edit::Marks::Disk disk);

}  // namespace kk::agents
