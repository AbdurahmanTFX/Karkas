#pragma once
// What the node editor knows by number in this frame: the blocks and the points drawn, and where each point lies.
#include <imgui.h>

#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace kk::gui {

struct Socket {  // canvas units: the arrows follow the same curves as the editor's lines
  ImVec2 c;
  ImVec2 dir;  // its lines leave this way
};

struct Pins {
  std::map<std::uintptr_t, std::string> blocks;                    // node → block
  std::map<std::uintptr_t, std::string> names;                     // point → "block:port:side"
  std::unordered_set<std::uintptr_t> shown;                        // the points drawn
  std::unordered_map<std::uintptr_t, std::uintptr_t> folded;  // point of a port → the "+N" point it folds into
  std::unordered_map<std::uintptr_t, Socket> sockets;
  std::unordered_set<std::string> cards;  // blocks drawn as cards: their points are hidden

  [[nodiscard]] std::string name(std::uintptr_t id) const {
    auto it = names.find(id);
    return it == names.end() ? std::string{} : it->second;
  }
  // The point a line to `id` attaches to; 0 when neither it nor the one it folds into is drawn.
  [[nodiscard]] std::uintptr_t resolve(std::uintptr_t id) const {
    if (id == 0) return 0;
    if (shown.contains(id)) return id;
    auto it = folded.find(id);
    return it == folded.end() ? 0 : it->second;
  }
  [[nodiscard]] const Socket* socket(std::uintptr_t id) const {
    auto it = sockets.find(id);
    return it == sockets.end() ? nullptr : &it->second;
  }
};

}  // namespace kk::gui
