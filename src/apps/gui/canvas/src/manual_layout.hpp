#pragma once
// Where the blocks of a level are and how large: what the layout gave them and what the human moved and resized by hand,
// which is saved and wins (14.2, 14.6).
#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "kk/analysis/snapshot.hpp"
#include "kk/gui/worker.hpp"
#include "kk/layout/layout.hpp"

namespace ax::NodeEditor {
struct EditorContext;
}  // namespace ax::NodeEditor

namespace kk::gui {

class State;

class ManualLayout {
 public:
  using Size = std::pair<float, float>;

  ManualLayout(State& s, ax::NodeEditor::EditorContext* editor) : s_(s), editor_(editor) {}

  void begin_frame(const Model& m);

  // The size of a block at scale 1 (its text fits at font scale 1), and the one it has now.
  [[nodiscard]] Size base_size(const Model& m, const std::string& id) const;
  [[nodiscard]] Size size(const Model& m, const std::string& id) const;
  // Ports of a block from a per-model map (the snapshot keeps them in one flat list).
  [[nodiscard]] const std::vector<const analysis::PortRow*>& ports_of(const Model& m, const std::string& id) const;

  // --- inside the editor ---
  void place_blocks(const Model& m);               // where a new layout puts them, once
  void move(const std::string& id, ImVec2 to);  // a block put somewhere by the program
  // The grip in the corner of a block whose text begins at `o`.
  void draw_grip(const std::string& unit, ImVec2 o, float inner_w, float inner_h, Size now);
  [[nodiscard]] bool resizing() const { return !resizing_.empty(); }

  // --- after it ---
  // Saves what was moved or resized in this frame; `drawn`: the nodes of the blocks.
  void save_changes(const Model& m, const std::map<std::uintptr_t, std::string>& drawn, bool nested);
  void save(const Model& m, bool reset_sizes = false, const std::string& reset_one = "");
  // These places instead of those of the model, which is laid out again.
  void replace(const Model& m, const std::map<std::string, layout::Pos>& places);
  void reset(const Model& m);  // the automatic layout, every block the size of its text

 private:
  [[nodiscard]] bool moved(const std::map<std::uintptr_t, std::string>& drawn) const;

  State& s_;
  ax::NodeEditor::EditorContext* editor_;
  std::map<std::string, Size> placed_;  // node positions we set
  std::map<std::string, Size> sizes_;   // saved, not in the model yet; {0,0} = auto
  std::uint64_t sizes_job_ = 0;         // that saves them (Model::jobs)
  bool relayout_ = false;  // positions are applied again from the first model after the job that saves them
  std::uint64_t relayout_job_ = 0;
  std::string resizing_;  // the block whose grip is held
  Size resize_start_{0, 0}, resize_mouse_{0, 0}, live_size_{0, 0};
  bool resized_ = false;  // the grip was let go in this frame
  mutable std::uint64_t ports_serial_ = ~0ULL;
  mutable std::unordered_map<std::string, std::vector<const analysis::PortRow*>> ports_;
  mutable std::uint64_t nodes_serial_ = ~0ULL;
  mutable std::unordered_map<std::string, std::size_t> nodes_;  // block → its place in the graph
};

}  // namespace kk::gui
