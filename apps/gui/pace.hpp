#pragma once
// The time between two frames when the program keeps it itself (docs/adr/0089). On Wayland a swap that waits for the
// display (interval 1) waits for a sign of the compositor, and a window on a workspace nobody looks at gets none:
// the whole program stood still, with every window it has.

namespace kk::gui {

class FramePace {
 public:
  explicit FramePace(double hz) : period_(1.0 / (hz > 1.0 ? hz : 60.0)) {}
  // Seconds to sleep after the frame that was ready at `now` (seconds of any clock that only goes forward).
  double after_frame(double now) {
    const double due = last_ + period_;
    last_ = due > now ? due : now;
    return last_ - now;
  }

 private:
  double period_;
  double last_ = -1e9;
};

// Whether a wake-up of the idle window is worth a frame. On Wayland the answer of the compositor to a frame wakes the
// program too, and a frame drawn for it is answered again: without an end, 60 a second (docs/adr/0089). `news`: something
// to show is known (input, a new size, a result of a worker). Long after the last frame any wake-up counts.
[[nodiscard]] inline bool worth_a_frame(bool news, double since_frame) {
  return news || since_frame > 0.1;
}

}  // namespace kk::gui
