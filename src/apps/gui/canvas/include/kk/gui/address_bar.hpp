#pragma once
// Where the schema is: the path of the level, clicked part by part or typed.
#include <string>

#include "kk/gui/worker.hpp"

namespace kk::gui {

class State;

class AddressBar {
 public:
  explicit AddressBar(State& s) : s_(s) {}

  void draw(const Model& m, float width);
  [[nodiscard]] float width(const Model& m) const;

 private:
  void navigate(const Model& m, const std::string& text);

  State& s_;
  bool editing_path_ = false;
  bool focus_path_ = false;
  char path_buf_[256] = {};
  std::string path_error_;
};

}  // namespace kk::gui
