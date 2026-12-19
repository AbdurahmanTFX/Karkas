#pragma once
// Dashes of a line of the prototype: the curve was cut into 48 pieces whatever its length, so its dashes stretched
// with the distance between the blocks. Now the dashes and gaps have fixed lengths along the line.
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace kk::gui {

// The dashes of the polyline `pts`: runs of points `dash` long along it, `gap` apart; the last one may be shorter.
inline std::vector<std::vector<ImVec2>> dash_runs(const std::vector<ImVec2>& pts, float dash, float gap) {
  std::vector<std::vector<ImVec2>> out;
  if (pts.size() < 2 || dash <= 0) return out;
  const float period = dash + std::max(0.0f, gap);
  float pos = 0;  // where along the period the line is
  std::vector<ImVec2> run;
  for (std::size_t i = 1; i < pts.size(); ++i) {
    const ImVec2 p = pts[i - 1];
    const ImVec2 q = pts[i];
    const float len = std::hypot(q.x - p.x, q.y - p.y);
    float done = 0;
    while (done < len) {
      const bool on = pos < dash;
      const float step = std::min(on ? dash - pos : period - pos, len - done);
      const auto at = [&](float d) { return ImVec2(p.x + (q.x - p.x) * d / len, p.y + (q.y - p.y) * d / len); };
      if (on) {
        if (run.empty()) run.push_back(at(done));
        run.push_back(at(done + step));
      }
      done += step;
      pos += step;
      if (on && pos >= dash && !run.empty()) {  // the dash is complete
        out.push_back(std::move(run));
        run.clear();
      }
      if (pos >= period) pos -= period;
    }
  }
  if (run.size() >= 2) out.push_back(std::move(run));
  return out;
}

}  // namespace kk::gui
