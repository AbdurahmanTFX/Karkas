// The view of the schema that Karkas moves by itself. The editor draws into memory, without a window.
#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_node_editor.h>

#include <cmath>
#include <functional>

#include "kk/gui/canvas_fit.hpp"
#include "kk/gui/theme.hpp"

using namespace kk;
using doctest::Approx;
namespace ed = ax::NodeEditor;

namespace {

// A canvas 800 wide with one block on it.
class Schema {
 public:
  Schema() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(800, 600);
    gui::theme::load_fonts(1.0f, "");
    ImGui::GetStyle().WindowPadding = ImVec2(0, 0);
    ImGui::GetStyle().WindowBorderSize = 0;
    ed::Config cfg;
    cfg.SettingsName = nullptr;
    editor_ = ed::CreateEditor(&cfg);
  }
  ~Schema() {
    ed::DestroyEditor(editor_);
    ImGui::DestroyContext();
  }

  void draw(float text, int frames = 8) {
    for (int i = 0; i < frames; ++i) {
      ImGui::GetIO().DeltaTime = 0.02f;
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(0, 0));
      ImGui::SetNextWindowSize(ImVec2(800, height));
      ImGui::Begin("all", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
      ed::SetCurrentEditor(editor_);
      if (before) before(editor_);
      ed::Begin("schema");
      ed::BeginNode(1);
      ImGui::Dummy(ImVec2(300, 100));
      ed::EndNode();
      zoom = ed::GetCurrentZoom();
      middle = ed::ScreenToCanvas(ImVec2(400, height / 2));
      if (fit && i == 2) gui::fit_canvas(editor_, ImVec2(0, 0), ImVec2(800, height), ImVec2(200, 0), ImVec2(800, height), 1.0f);
      text_.follow(editor_, text);
      ed::End();
      ed::SetCurrentEditor(nullptr);
      ImGui::End();
      ImGui::EndFrame();
      height = 600 - 40 * (text - 1);  // the panels around it have their new sizes in the next frame
    }
    fit = false;
  }

  bool fit = true;
  std::function<void(ed::EditorContext*)> before;  // of a frame of the editor
  float height = 600;
  // How large the last frame showed the schema, and what of it in the middle.
  float zoom = 0;
  ImVec2 middle{0, 0};

 private:
  ed::EditorContext* editor_ = nullptr;
  gui::TextZoom text_;
};

}  // namespace

TEST_CASE("canvas: a larger text of the window shows the schema larger, its middle stays (T-0001)") {
  Schema s;
  s.draw(1.0f);
  CHECK(s.zoom == Approx(1.0f).epsilon(0.01));
  const ImVec2 before = s.middle;
  s.draw(1.5f);
  CHECK(s.zoom == Approx(1.5f * 580 / 600).epsilon(0.01));  // the canvas is a bit lower now, and the editor shows as much of the height
  CHECK(std::fabs(s.middle.x - before.x) < 2.0f);  // the editor has moved twice, each time by whole pixels
  CHECK(std::fabs(s.middle.y - before.y) < 2.0f);
  for (float text = 1.45f; text > 1.0f; text -= 0.05f) s.draw(text, 1);  // the slider of the settings, dragged
  s.draw(1.0f);
  CHECK(s.zoom == Approx(1.0f).epsilon(0.01));
}

TEST_CASE("canvas: a level is fitted in the first frame that shows it") {
  Schema s;
  s.draw(1.0f);
  // Another level: its block stands far from the one that was on the screen.
  s.before = [](ed::EditorContext* editor) {
    ed::SetNodePosition(1, ImVec2(5000, 3000));
    gui::fit_canvas(editor, ImVec2(5000, 3000), ImVec2(5300, 3100), ImVec2(0, 0), ImVec2(800, 600), ImVec2(200, 0), ImVec2(800, 600), 1.0f);
  };
  s.draw(1.0f, 1);
  CHECK(s.zoom == Approx(1.0f).epsilon(0.01));
  CHECK(std::fabs(s.middle.x - 5050) < 2.0f);  // the middle of the block is in the middle of the free part, 100 to the right
  CHECK(std::fabs(s.middle.y - 3050) < 2.0f);
  // Fitted again to the block as it was drawn: nothing moves.
  s.before = nullptr;
  s.fit = true;
  s.draw(1.0f, 4);
  CHECK(s.zoom == Approx(1.0f).epsilon(0.01));
  CHECK(std::fabs(s.middle.x - 5050) < 12.0f);
  CHECK(std::fabs(s.middle.y - 3050) < 12.0f);
}
