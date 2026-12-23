#pragma once
// Goes back and forth through the states of a document. No locks.
//
// A state is kept whole. For a large document make it a std::shared_ptr<const Document>: what did not change is shared.
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace undo {

using State = std::string;  // put the type of your project here

class History {
 public:
  explicit History(State first, std::size_t limit = 100);  // steps back that are possible

  void push(State state);        // the document changed to this
  std::optional<State> undo();   // the state before; nothing when there is none
  std::optional<State> redo();   // the state that was undone last; nothing when there is none
  const State& state() const;    // of now

 private:
  std::size_t limit_;
  std::vector<State> states_;
  std::size_t at_ = 0;
};

}  // namespace undo
