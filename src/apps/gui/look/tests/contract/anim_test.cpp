// Motion of the interface: values arrive, and nothing asks for frames once they have (14.8, ADR 0071).
#include <doctest/doctest.h>
#include <imgui.h>

#include "kk/gui/anim.hpp"

namespace anim = kk::gui::anim;

namespace {

struct Frames {
  Frames() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(800, 600);
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
  }
  ~Frames() {
    anim::shutdown();
    ImGui::DestroyContext();
  }
  // One frame of 1/60 s; `body` draws it.
  template <class F>
  void frame(F body, bool on = true) {
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    anim::begin_frame(on);
    body();
    ImGui::Render();
    anim::windows();
  }
};

}  // namespace

TEST_CASE("a value glides to its target and then asks for no more frames") {
  Frames f;
  float v = -1;
  f.frame([&] { v = anim::to(7, 0.0f, 0.15f); });
  CHECK(v == 0.0f);  // the first time it is where it belongs
  CHECK_FALSE(anim::running());
  f.frame([&] { v = anim::to(7, 1.0f, 0.15f); });
  CHECK(v > 0.0f);
  CHECK(v < 1.0f);
  CHECK(anim::running());
  int frames = 0;
  while (anim::running() && frames < 200) {
    float last = v;
    f.frame([&] { v = anim::to(7, 1.0f, 0.15f); });
    CHECK(v >= last);
    ++frames;
  }
  CHECK(v == 1.0f);
  CHECK(frames < 30);  // about the time asked for, not an endless tail
}

TEST_CASE("asking twice in a frame moves a value once") {
  Frames f;
  f.frame([&] { anim::to(7, 0.0f); });
  float a = 0, b = 0;
  f.frame([&] {
    a = anim::to(7, 1.0f);
    b = anim::to(7, 1.0f);
  });
  CHECK(a == b);
}

TEST_CASE("without animations a value is at its target at once") {
  Frames f;
  float v = 0;
  f.frame([&] { v = anim::to(7, 0.0f); }, false);
  f.frame([&] { v = anim::to(7, 1.0f); }, false);
  CHECK(v == 1.0f);
  CHECK_FALSE(anim::running());
}

TEST_CASE("a popup fades in and out, its last picture is added and then gone") {
  Frames f;
  bool open = false;
  auto body = [&] {
    ImGui::Begin("w", nullptr, ImGuiWindowFlags_NoTitleBar);
    if (open && !ImGui::IsPopupOpen("p")) ImGui::OpenPopup("p");
    if (ImGui::BeginPopup("p")) {
      ImGui::TextUnformatted("one line");
      if (!open) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    ImGui::End();
  };
  auto settle = [&] {
    int n = 0;
    do {
      f.frame(body);
      ++n;
    } while (anim::running() && n < 200);
    return n;
  };
  for (int i = 0; i < 3; ++i) f.frame(body);
  const int lists = ImGui::GetDrawData()->CmdListsCount;
  open = true;
  f.frame(body);
  f.frame(body);
  CHECK(anim::running());
  CHECK(settle() < 30);
  CHECK(ImGui::GetDrawData()->CmdListsCount == lists + 1);
  open = false;
  f.frame(body);
  f.frame(body);
  CHECK(anim::running());
  CHECK(ImGui::GetDrawData()->CmdListsCount == lists + 1);  // the copy, fading
  CHECK(settle() < 30);
  f.frame(body);
  CHECK(ImGui::GetDrawData()->CmdListsCount == lists);
  CHECK_FALSE(anim::running());
}

TEST_CASE("steps: a rest, a step, a rest, always the same way") {
  const float turn = 0.7f, rest = 0.5f;
  CHECK(anim::steps(0, turn, rest) == 0.0f);
  CHECK(anim::steps(0.49, turn, rest) == 0.0f);
  CHECK(anim::steps(0.5 + 0.35, turn, rest) == doctest::Approx(0.5f));
  // Half a second at each quarter, and it never goes back.
  CHECK(anim::steps(1.21, turn, rest) == doctest::Approx(1.0f));
  CHECK(anim::steps(1.69, turn, rest) == doctest::Approx(1.0f));
  float last = 0;
  for (double t = 0; t < 4.79; t += 0.01) {
    const float now = anim::steps(t, turn, rest);
    CHECK(now >= last - 0.0001f);
    last = now;
  }
  // A full turn later the same place again.
  CHECK(anim::steps(4.8 + 0.85, turn, rest) == doctest::Approx(0.5f));
}
