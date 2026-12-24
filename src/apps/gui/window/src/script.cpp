#include "kk/gui/script.hpp"

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <fmt/format.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "kk/gui/drop.hpp"
#include "kk/base/text.hpp"

namespace kk::gui {

namespace {

// The window of the desktop the mouse actions go to ("win N"): 0 the main window, N the N-th other one.
int g_window = 0;

// The N-th window of the desktop (0: the main one); the main one when there is no such window.
ImGuiViewport* desktop_window(int n) {
  ImGuiViewport* main = ImGui::GetMainViewport();
  if (n <= 0) return main;
  for (ImGuiViewport* vp : ImGui::GetPlatformIO().Viewports) {
    if (vp != main && --n == 0) return vp;
  }
  return main;
}

// Script positions are in the window of the desktop chosen by "win N" (the main one by default); with
// windows of the desktop on, ImGui's mouse is in desktop coordinates.
void mouse_at(ImGuiIO& io, float x, float y) {
  bool windows = (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) != 0;
  ImGuiViewport* vp = windows ? desktop_window(g_window) : ImGui::GetMainViewport();
  ImVec2 o = windows ? vp->Pos : ImVec2(0, 0);
  io.AddMousePosEvent(o.x + x, o.y + y);
  // The hidden window of a headless run is under no real cursor: say the mouse is over it.
  if (windows) io.AddMouseViewportEvent(vp->ID);
}

struct KeyPress {
  ImGuiKey key = ImGuiKey_None;
  bool ctrl = false, shift = false, alt = false;
};

std::optional<KeyPress> key_named(std::string name) {
  KeyPress k;
  for (bool more = true; more;) {
    more = false;
    if (name.starts_with("ctrl+")) k.ctrl = more = true;
    if (name.starts_with("shift+")) k.shift = more = true;
    if (name.starts_with("alt+")) k.alt = more = true;
    if (more) name = name.substr(name.find('+') + 1);
  }
  static const std::pair<const char*, ImGuiKey> names[] = {
      {"esc", ImGuiKey_Escape},    {"enter", ImGuiKey_Enter}, {"tab", ImGuiKey_Tab},     {"backspace", ImGuiKey_Backspace},
      {"delete", ImGuiKey_Delete}, {"home", ImGuiKey_Home},   {"end", ImGuiKey_End},     {"left", ImGuiKey_LeftArrow},
      {"right", ImGuiKey_RightArrow}, {"up", ImGuiKey_UpArrow}, {"down", ImGuiKey_DownArrow}, {",", ImGuiKey_Comma}};
  for (const auto& [n, key] : names) {
    if (name == n) k.key = key;
  }
  for (int i = 1; i <= 12; ++i) {
    if (name == "f" + std::to_string(i)) k.key = static_cast<ImGuiKey>(ImGuiKey_F1 + (i - 1));
  }
  if (name.size() == 1 && name[0] >= 'a' && name[0] <= 'z') k.key = static_cast<ImGuiKey>(ImGuiKey_A + (name[0] - 'a'));
  if (k.key == ImGuiKey_None) return std::nullopt;
  return k;
}

}  // namespace

std::optional<InputScript> InputScript::parse(std::string_view text, std::string* error) {
  InputScript s;
  auto fail = [&](const std::string& what) -> std::optional<InputScript> {
    if (error != nullptr) *error = what;
    return std::nullopt;
  };
  auto num = [](const std::string& v) { return std::strtof(v.c_str(), nullptr); };
  auto& f = s.frames_;
  float lx = 0, ly = 0;  // where the mouse is after the commands so far (glide starts there)
  for (const auto& raw : base::split(text, ';')) {
    auto w = base::split_ws(raw);
    if (w.empty()) continue;
    const auto& cmd = w[0];
    const bool ctrl = w.back() == "ctrl+shift";
    const bool shift = ctrl || w.back() == "shift";
    auto key_shift = [&](bool down) {
      if (shift) f.emplace_back([down](ImGuiIO& io) { io.AddKeyEvent(ImGuiMod_Shift, down); });
      if (ctrl) f.emplace_back([down](ImGuiIO& io) { io.AddKeyEvent(ImGuiMod_Ctrl, down); });
    };
    if (w.size() >= 3 && cmd != "key" && cmd != "type" && cmd != "drop") {
      bool two_points = (cmd == "drag" || cmd == "rdrag") && w.size() == 5;
      float px = num(w[two_points ? 3 : 1]), py = num(w[two_points ? 4 : 2]);
      if (cmd != "glide") {
        lx = px;
        ly = py;
      }
    }
    if (cmd == "glide" && w.size() == 4) {
      // Eased, so a recorded demo shows where the mouse goes (karkas-gui --show).
      float x0 = lx, y0 = ly, x = num(w[1]), y = num(w[2]);
      int n = std::max(1, static_cast<int>(num(w[3])));
      for (int i = 1; i <= n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(n);
        float e = t * t * (3 - 2 * t);
        f.emplace_back([=](ImGuiIO& io) { mouse_at(io, x0 + (x - x0) * e, y0 + (y - y0) * e); });
      }
      lx = x;
      ly = y;
    } else if (cmd == "move" && w.size() == 3) {
      float x = num(w[1]), y = num(w[2]);
      f.emplace_back([x, y](ImGuiIO& io) { mouse_at(io, x, y); });
    } else if ((cmd == "click" || cmd == "dclick") && w.size() >= 3) {
      float x = num(w[1]), y = num(w[2]);
      f.emplace_back([x, y](ImGuiIO& io) { mouse_at(io, x, y); });
      key_shift(true);
      for (int i = 0; i < (cmd == "dclick" ? 2 : 1); ++i) {
        f.emplace_back([](ImGuiIO& io) { io.AddMouseButtonEvent(0, true); });
        f.emplace_back([](ImGuiIO& io) { io.AddMouseButtonEvent(0, false); });
      }
      key_shift(false);
    } else if (cmd == "rclick" && w.size() == 3) {
      float x = num(w[1]), y = num(w[2]);
      f.emplace_back([x, y](ImGuiIO& io) { mouse_at(io, x, y); });
      f.emplace_back([](ImGuiIO& io) { io.AddMouseButtonEvent(1, true); });
      f.emplace_back([](ImGuiIO& io) { io.AddMouseButtonEvent(1, false); });
    } else if (cmd == "drag" && w.size() == 5) {
      float x1 = num(w[1]), y1 = num(w[2]), x2 = num(w[3]), y2 = num(w[4]);
      f.emplace_back([x1, y1](ImGuiIO& io) { mouse_at(io, x1, y1); });
      f.emplace_back([](ImGuiIO& io) { io.AddMouseButtonEvent(0, true); });
      for (int i = 1; i <= 10; ++i) {
        float t = static_cast<float>(i) / 10.0f;
        f.emplace_back([=](ImGuiIO& io) { mouse_at(io, x1 + (x2 - x1) * t, y1 + (y2 - y1) * t); });
      }
      f.emplace_back([](ImGuiIO& io) { io.AddMouseButtonEvent(0, false); });
    } else if (cmd == "wheel" && w.size() == 4) {
      float x = num(w[1]), y = num(w[2]), d = num(w[3]);
      f.emplace_back([x, y](ImGuiIO& io) { mouse_at(io, x, y); });
      f.emplace_back([d](ImGuiIO& io) { io.AddMouseWheelEvent(0, d); });
    } else if (cmd == "rdrag" && w.size() == 5) {
      float x1 = num(w[1]), y1 = num(w[2]), x2 = num(w[3]), y2 = num(w[4]);
      f.emplace_back([x1, y1](ImGuiIO& io) { mouse_at(io, x1, y1); });
      f.emplace_back([](ImGuiIO& io) { io.AddMouseButtonEvent(1, true); });
      for (int i = 1; i <= 10; ++i) {
        float t = static_cast<float>(i) / 10.0f;
        f.emplace_back([=](ImGuiIO& io) { mouse_at(io, x1 + (x2 - x1) * t, y1 + (y2 - y1) * t); });
      }
      f.emplace_back([](ImGuiIO& io) { io.AddMouseButtonEvent(1, false); });
    } else if (cmd == "win" && w.size() == 2) {  // the mouse actions that follow go to this window of the desktop
      int n = std::atoi(w[1].c_str());
      f.emplace_back([n](ImGuiIO&) { g_window = n; });
    } else if (cmd == "wclose" && w.size() == 2) {  // the window manager closes this window of the desktop
      int n = std::atoi(w[1].c_str());
      f.emplace_back([n](ImGuiIO&) {
        if (ImGuiViewport* vp = desktop_window(n); vp != ImGui::GetMainViewport()) vp->PlatformRequestClose = true;
      });
    } else if (cmd == "press" && w.size() == 3) {  // the left button goes down here and stays down
      float x = num(w[1]), y = num(w[2]);
      f.emplace_back([x, y](ImGuiIO& io) { mouse_at(io, x, y); });
      f.emplace_back([](ImGuiIO& io) { io.AddMouseButtonEvent(0, true); });
    } else if (cmd == "release" && w.size() == 1) {
      f.emplace_back([](ImGuiIO& io) { io.AddMouseButtonEvent(0, false); });
    } else if (cmd == "wsize" && w.size() == 4) {  // the window manager gives this window of the desktop a new size
      int n = std::atoi(w[1].c_str());
      int ww = std::atoi(w[2].c_str()), wh = std::atoi(w[3].c_str());
      f.emplace_back([n, ww, wh](ImGuiIO&) {
        if (auto* gw = static_cast<GLFWwindow*>(desktop_window(n)->PlatformHandle); gw != nullptr) glfwSetWindowSize(gw, ww, wh);
      });
    } else if (cmd == "windows" && w.size() == 1) {  // the windows of the desktop now, on stderr
      f.emplace_back([](ImGuiIO&) {
        std::string line = "windows:";
        for (ImGuiViewport* vp : ImGui::GetPlatformIO().Viewports) {
          line += fmt::format(" [{:.0f},{:.0f} {:.0f}x{:.0f}]", vp->Pos.x, vp->Pos.y, vp->Size.x, vp->Size.y);
        }
        // The popups and tooltips open now, and the window of the desktop each is drawn in.
        const auto& vps = ImGui::GetPlatformIO().Viewports;
        for (ImGuiWindow* pw : GImGui->Windows) {
          if (!pw->Active || (pw->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) == 0 || pw->Viewport == nullptr) continue;
          auto at = std::find(vps.begin(), vps.end(), pw->Viewport) - vps.begin();
          line += fmt::format(" | {} in {}{} at {:.0f},{:.0f} {:.0f}x{:.0f}", pw->Name, at, pw->ViewportOwned ? " (its own)" : "", pw->Pos.x, pw->Pos.y,
                              pw->Size.x, pw->Size.y);
        }
        std::fprintf(stderr, "%s\n", line.c_str());
      });
    } else if (cmd == "wait" && w.size() == 2) {
      for (int i = 0; i < std::atoi(w[1].c_str()); ++i) f.emplace_back([](ImGuiIO&) {});
    } else if (cmd == "key" && w.size() == 2 && key_named(w[1])) {  // "enter", "f5", "ctrl+k", "ctrl+shift+f"
      const KeyPress k = *key_named(w[1]);
      f.emplace_back([k](ImGuiIO& io) {
        if (k.ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
        if (k.ctrl) io.AddKeyEvent(ImGuiKey_LeftCtrl, true);
        if (k.shift) io.AddKeyEvent(ImGuiMod_Shift, true);
        if (k.shift) io.AddKeyEvent(ImGuiKey_LeftShift, true);
        if (k.alt) io.AddKeyEvent(ImGuiMod_Alt, true);
        if (k.alt) io.AddKeyEvent(ImGuiKey_LeftAlt, true);
      });
      f.emplace_back([k](ImGuiIO& io) { io.AddKeyEvent(k.key, true); });
      f.emplace_back([k](ImGuiIO& io) { io.AddKeyEvent(k.key, false); });
      f.emplace_back([k](ImGuiIO& io) {
        if (k.alt) io.AddKeyEvent(ImGuiKey_LeftAlt, false);
        if (k.alt) io.AddKeyEvent(ImGuiMod_Alt, false);
        if (k.shift) io.AddKeyEvent(ImGuiKey_LeftShift, false);
        if (k.shift) io.AddKeyEvent(ImGuiMod_Shift, false);
        if (k.ctrl) io.AddKeyEvent(ImGuiKey_LeftCtrl, false);
        if (k.ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
      });
    } else if (cmd == "drop" && w.size() >= 2) {  // a file dropped on the window (ADR 0041)
      std::string path(base::trim(std::string_view(raw).substr(raw.find("drop") + 4)));
      f.emplace_back([path](ImGuiIO&) { push_dropped({path}); });
    } else if (cmd == "type" && w.size() >= 2) {
      std::string typed(base::trim(std::string_view(raw).substr(raw.find("type") + 4)));
      f.emplace_back([typed](ImGuiIO& io) { io.AddInputCharactersUTF8(typed.c_str()); });
    } else {
      return fail("cannot parse script action '" + std::string(base::trim(raw)) + "'");
    }
  }
  return s;
}

void InputScript::step(ImGuiIO& io) {
  if (!done()) frames_[next_++](io);
}

}  // namespace kk::gui
