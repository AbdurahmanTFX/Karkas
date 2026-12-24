#include "headless.hpp"

#include <fmt/format.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h>

#include <GL/gl.h>
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <vector>

#include "kk/gui/png.hpp"

namespace kk::gui {

void screenshot_to(GLFWwindow* window, const std::string& path) {
  int w = 0;
  int h = 0;
  glfwGetFramebufferSize(window, &w, &h);
  std::vector<std::uint8_t> px(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
  std::vector<std::uint8_t> flipped(px.size());
  auto row = static_cast<std::size_t>(w) * 4;
  for (std::size_t y = 0; y < static_cast<std::size_t>(h); ++y) {
    std::copy_n(px.begin() + static_cast<long>((static_cast<std::size_t>(h) - 1 - y) * row), row,
                flipped.begin() + static_cast<long>(y * row));
  }
  write_png(path, w, h, flipped);
}

Recorder::Recorder(const std::string& target, bool show, int frames) : show_(show), frames_(frames) {
  if (!target.empty()) out_ = target == "-" ? stdout : std::fopen(target.c_str(), "wb");
}

void Recorder::draw_pointer(const ImGuiIO& io) const {
  if ((!show_ && out_ == nullptr) || frames_ <= 0) return;
  const ImVec2 m = io.MousePos;
  if (m.x <= -1e5f) return;
  auto* fg = ImGui::GetForegroundDrawList(ImGui::GetMainViewport());
  const float s = 1.4f;
  ImVec2 pts[7] = {{m.x, m.y},
                   {m.x, m.y + 17 * s},
                   {m.x + 4.2f * s, m.y + 13 * s},
                   {m.x + 7.2f * s, m.y + 19.5f * s},
                   {m.x + 9.6f * s, m.y + 18.4f * s},
                   {m.x + 6.8f * s, m.y + 12.2f * s},
                   {m.x + 12 * s, m.y + 12 * s}};
  fg->AddConcavePolyFilled(pts, 7, IM_COL32(255, 255, 255, 255));
  fg->AddPolyline(pts, 7, IM_COL32(20, 20, 20, 255), ImDrawFlags_Closed, 1.5f);
  if (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
    fg->AddCircle(m, 14, IM_COL32(120, 170, 255, 220), 0, 3.0f);
  }
}

void Recorder::frame(GLFWwindow* window) {
  if (out_ == nullptr || frames_ <= 0) return;
  int fw = 0;
  int fh = 0;
  glfwGetFramebufferSize(window, &fw, &fh);
  std::vector<std::uint8_t> px(static_cast<std::size_t>(fw) * static_cast<std::size_t>(fh) * 3);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, fw, fh, GL_RGB, GL_UNSIGNED_BYTE, px.data());
  const auto row = static_cast<std::size_t>(fw) * 3;
  for (int y = fh - 1; y >= 0; --y) std::fwrite(px.data() + static_cast<std::size_t>(y) * row, 1, row, out_);
}

void Recorder::close() {
  if (out_ != nullptr && out_ != stdout) {
    std::fclose(out_);
    out_ = nullptr;
  }
}

bool HeadlessCheck::step(int frame, bool have, bool synced, bool script_done) {
  if (!have) ready_since_ = -1;
  else if (ready_since_ < 0) ready_since_ = frame;
  bool ready = have && frame - ready_since_ >= 6;
  if (phase_ == 0 && ready && frame >= frames_) phase_ = has_script_ ? 1 : 3;
  if (phase_ == 1 && script_done) phase_ = 2;
  if (phase_ == 2) {
    settle_frames_ = synced ? settle_frames_ + 1 : 0;
    if (settle_frames_ >= 8) phase_ = 3;
  }
  return phase_ == 3 || std::chrono::steady_clock::now() - start_ > std::chrono::seconds(max_seconds_);
}

void list_windows(GLFWwindow* main_window, const std::string& screenshot) {
  int n = 0;
  for (ImGuiViewport* v : ImGui::GetPlatformIO().Viewports) {
    auto* vp = static_cast<ImGuiViewportP*>(v);
    // The picture of each other window too (its last frame drawn again): <screenshot>-wN.png.
    if (auto* gw = static_cast<GLFWwindow*>(vp->PlatformHandle); !screenshot.empty() && gw != nullptr && gw != main_window && vp->DrawData != nullptr) {
      glfwMakeContextCurrent(gw);
      int fw = 0;
      int fh = 0;
      glfwGetFramebufferSize(gw, &fw, &fh);
      glViewport(0, 0, fw, fh);
      glClearColor(0, 0, 0, 1);
      glClear(GL_COLOR_BUFFER_BIT);
      ImGui_ImplOpenGL3_RenderDrawData(vp->DrawData);
      screenshot_to(gw, fmt::format("{}-w{}.png", screenshot, ++n));
      glfwMakeContextCurrent(main_window);
    }
    std::cerr << "window " << (vp->Window != nullptr ? vp->Window->Name : "(main)") << " at " << vp->Pos.x << "," << vp->Pos.y << " size "
              << vp->Size.x << "x" << vp->Size.y << ((vp->Flags & ImGuiViewportFlags_NoDecoration) ? "" : " decorated") << "\n";
  }
  for (ImGuiWindow* w : GImGui->Windows) {
    if (w->WasActive && w->DockIsActive && w->DockNode != nullptr) std::cerr << "docked " << w->Name << " in " << w->DockNode->ID << "\n";
  }
}

}  // namespace kk::gui
