#include "kk/gui/anim.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace kk::gui::anim {

namespace {

struct Value {
  float v = 0;
  int frame = 0;
};
struct Change {
  ImGuiID key = 0;
  float t = 1;
  int frame = 0;
};
struct Shown {
  float t = 0;         // 0..1 since it appeared
  int frame = 0;       // last frame it was seen
  bool popup = false;  // fades out too
  std::vector<ImDrawList*> last;  // what it drew in its last frame (popups)
};

bool g_on = true;
bool g_running = false;
float g_dt = 0;
int g_frame = 0;
std::unordered_map<ImGuiID, Value> g_values;
std::unordered_map<ImGuiID, Change> g_changes;
std::unordered_map<ImGuiID, Shown> g_windows;
int g_passes = 0;  // of windows(): the panels of the program take a few frames to come up

void drop(Shown& s) {
  for (auto* l : s.last) IM_DELETE(l);
  s.last.clear();
}

void fade(ImDrawList* dl, float alpha, float dy) {
  for (auto& v : dl->VtxBuffer) {
    const auto a = static_cast<ImU32>(static_cast<float>((v.col >> IM_COL32_A_SHIFT) & 0xFF) * alpha);
    v.col = (v.col & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
    v.pos.y += dy;
  }
  if (dy != 0.0f) {
    for (auto& c : dl->CmdBuffer) {
      c.ClipRect.y += dy;
      c.ClipRect.w += dy;
    }
  }
}

bool is_popup(const ImGuiWindow* w) { return (w->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) != 0; }

// The bars and the schema are always there; only what opens over them moves.
bool moves(const ImGuiWindow* w) {
  if ((w->Flags & ImGuiWindowFlags_DockNodeHost) != 0) return false;
  if (is_popup(w) || (w->Flags & ImGuiWindowFlags_Modal) != 0) return true;
  if ((w->Flags & ImGuiWindowFlags_NoTitleBar) != 0 && !w->DockIsActive) return false;
  return true;
}

}  // namespace

void begin_frame(bool on) {
  g_on = on;
  g_running = false;
  g_frame = ImGui::GetFrameCount();
  // After a quiet time the first frame has the whole pause as its time: a move starts now, not then.
  g_dt = std::min(ImGui::GetIO().DeltaTime, 1.0f / 24.0f);
  if (g_frame % 1024 == 0) {
    std::erase_if(g_values, [](const auto& e) { return g_frame - e.second.frame > 512; });
    std::erase_if(g_changes, [](const auto& e) { return g_frame - e.second.frame > 512; });
  }
}

bool running() { return g_running; }

bool enabled() { return g_on; }

void keep_moving() { g_running = g_running || g_on; }

float steps(double t, float step_seconds, float rest_seconds) {
  const double cycle = static_cast<double>(step_seconds) + static_cast<double>(rest_seconds);
  if (t <= 0 || cycle <= 0) return 0;
  const double done = std::floor(t / cycle);
  const auto into = static_cast<float>(t - done * cycle) - rest_seconds;
  const float x = std::clamp(into / std::max(0.01f, step_seconds), 0.0f, 1.0f);
  // Only the place within a full turn matters: the number stays small however long the work takes.
  return static_cast<float>(std::fmod(done, 4.0)) + x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f);
}

float to(ImGuiID id, float target, float seconds) { return to(id, target, seconds, target); }

float to(ImGuiID id, float target, float seconds, float from) {
  auto [it, fresh] = g_values.try_emplace(id, Value{from, g_frame});
  Value& s = it->second;
  // Not shown for a while (a closed panel): it does not go on from where it was.
  if (!fresh && g_frame - s.frame > 2) s.v = from;
  const bool same_frame = !fresh && s.frame == g_frame;
  s.frame = g_frame;
  if (!g_on) {
    s.v = target;
    return target;
  }
  if (!same_frame) s.v += (target - s.v) * (1.0f - std::exp(-g_dt * 4.6f / std::max(0.01f, seconds)));
  const float left = std::fabs(target - s.v);
  if (left < std::max(0.004f, std::fabs(target) * 0.0015f)) {
    s.v = target;
  } else {
    g_running = true;
  }
  return s.v;
}

float since_change(ImGuiID id, ImGuiID key, float seconds) {
  auto [it, fresh] = g_changes.try_emplace(id, Change{key, 1.0f, g_frame});
  Change& c = it->second;
  if (!fresh && c.key != key) {
    c.key = key;
    c.t = 0;
  } else if (c.frame != g_frame) {
    c.t = std::min(1.0f, c.t + g_dt / std::max(0.01f, seconds));
  }
  c.frame = g_frame;
  if (!g_on) c.t = 1;
  if (c.t < 1) g_running = true;
  return ease_out(c.t);
}

void windows() {
  ImGuiContext& g = *GImGui;
  ImDrawData* main = ImGui::GetDrawData();
  // The window as the program opens: what is there from the start does not move.
  const bool still = !g_on || g_passes < 3;
  g_passes = std::min(g_passes + 1, 3);
  std::unordered_map<ImGuiID, std::vector<ImGuiWindow*>> parts;
  for (ImGuiWindow* w : g.Windows) {
    if (!w->Active || w->Hidden || w->RootWindow == nullptr || !moves(w->RootWindow)) continue;
    parts[w->RootWindow->ID].push_back(w);
  }
  for (auto& [id, list] : parts) {
    ImGuiWindow* root = list.front()->RootWindow;
    auto [it, fresh] = g_windows.try_emplace(id);
    Shown& s = it->second;
    if (!fresh && s.frame != g_frame - 1) s.t = 0;
    if (still) s.t = 1;
    s.popup = (root->Flags & ImGuiWindowFlags_Popup) != 0;
    s.frame = g_frame;
    const bool tooltip = (root->Flags & ImGuiWindowFlags_Tooltip) != 0;
    const float seconds = s.popup || tooltip ? 0.12f : 0.18f;
    if (s.t < 1) {
      s.t = std::min(1.0f, s.t + g_dt / seconds);
      const float e = ease_out(s.t);
      // A menu comes down from its button; a docked panel changes in place.
      const float dy = root->DockIsActive || tooltip ? 0.0f : (1.0f - e) * (s.popup ? -6.0f : 10.0f);
      if (s.t < 1) {
        for (auto* w : list) fade(w->DrawList, e, std::round(dy));
        g_running = true;
      }
    }
    drop(s);
    if (s.popup && g_on && main != nullptr && root->Viewport == ImGui::GetMainViewport()) {
      for (auto* w : list) {
        if (w->DrawList->VtxBuffer.Size == 0 || w->DrawList->VtxBuffer.Size > 60000) continue;
        ImDrawList* copy = w->DrawList->CloneOutput();
        copy->_VtxWritePtr = copy->VtxBuffer.Data + copy->VtxBuffer.Size;  // what ImDrawData checks of a finished list
        copy->_VtxCurrentIdx = static_cast<unsigned int>(copy->VtxBuffer.Size);
        copy->_IdxWritePtr = copy->IdxBuffer.Data + copy->IdxBuffer.Size;
        s.last.push_back(copy);
      }
    }
  }
  // Popups that were closed: their last picture fades out.
  for (auto it = g_windows.begin(); it != g_windows.end();) {
    Shown& s = it->second;
    if (s.frame == g_frame) {
      ++it;
      continue;
    }
    if (s.last.empty() || !g_on) {
      drop(s);
      it = g_frame - s.frame > 600 ? g_windows.erase(it) : std::next(it);
      continue;
    }
    // Each step multiplies what is left: the copies carry the fade themselves.
    const float before = s.t;
    s.t = std::max(0.0f, std::min(s.t, 1.0f) - g_dt / 0.10f);
    if (s.t <= 0.02f || main == nullptr) {
      drop(s);
      s.t = 0;
      ++it;
      continue;
    }
    for (auto* l : s.last) {
      fade(l, s.t / std::max(0.01f, before), 0.0f);
      main->AddDrawList(l);
    }
    g_running = true;
    ++it;
  }
}

void shutdown() {
  for (auto& [id, s] : g_windows) drop(s);
  g_windows.clear();
  g_values.clear();
  g_changes.clear();
  g_passes = 0;
}

}  // namespace kk::gui::anim
