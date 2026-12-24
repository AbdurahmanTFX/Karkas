#pragma once
// "Arrange" (ADR 0042): the built-in layered layout with routes. The blocks get its positions (their sizes stay), every line of
// the level the bends of its route (straight when it joins neighbor ranks); and the way back.
#include <imgui.h>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "bends.hpp"
#include "frame.hpp"
#include "kk/layout/layout.hpp"
#include "line_plan.hpp"

namespace kk::gui {

class ManualLayout;
class State;

class Arrange {
 public:
  Arrange(State& s, Bends& bends, ManualLayout& layout) : s_(s), bends_(bends), layout_(layout) {}

  void buttons(const Model& m);  // of the toolbar: arrange the level, back to how it was
  void run(const Frame& f, const LinePlan& plan);

 private:
  struct Undo {
    std::string view;
    std::map<std::string, layout::Pos> manual;         // the level's positions before
    std::map<std::string, std::vector<ImVec2>> bends;  // its lines' bends before (empty: straight)
    std::set<std::string> ortho;                       // which of them were drawn with right angles
  };
  [[nodiscard]] Undo remember(const Frame& f, const LinePlan& plan) const;
  void undo(const Model& m);

  State& s_;
  Bends& bends_;
  ManualLayout& layout_;
  std::optional<Undo> undo_;
};

}  // namespace kk::gui
