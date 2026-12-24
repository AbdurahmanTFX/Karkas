#pragma once
// The live feed of the agents (ADR 0021): the steps of a run as they come, from its journal.
#include <cstddef>
#include <set>
#include <string>

#include "kk/gui/feed.hpp"
#include "kk/gui/selectable.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

class AiLink;
class State;

class LiveFeed {
 public:
  LiveFeed(State& s, AiLink& ai) : s_(s), ai_(ai) {}

  void draw(const Model* m);

 private:
  void draw_step(const FeedRun& run, const FeedStep& s, std::size_t i);

  State& s_;
  AiLink& ai_;
  ui::TextSelect sel_;          // mouse selection of the chat's texts
  std::set<std::string> open_;  // expanded steps ("journal#index")
  float list_w_ = 0.0f;
};

}  // namespace kk::gui
