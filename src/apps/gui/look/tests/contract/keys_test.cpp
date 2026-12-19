// The keys of commands: chosen by the human, one command for each, kept in gui.json (ADR 0071).
#include <doctest/doctest.h>
#include <imgui.h>

#include <initializer_list>
#include <set>
#include <string>

#include "kk/gui/i18n.hpp"
#include "kk/gui/keys.hpp"
#include "kk/base/paths.hpp"
#include "kk/test/support.hpp"
#include "kk/gui/settings.hpp"

namespace keys = kk::gui::keys;
using keys::Action;

namespace {

ImGuiKeyChord ctrl(ImGuiKey k) { return static_cast<ImGuiKeyChord>(ImGuiMod_Ctrl) | k; }

struct Screen {
  std::string text;
  bool write = false;  // a text field with the keyboard
  Screen() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(800, 600);
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    keys::load({});
  }
  ~Screen() {
    keys::load({});
    ImGui::DestroyContext();
  }
  // A frame; what it says of `a`.
  bool frame(Action a, bool listen = false) {
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    const bool r = keys::pressed(a);
    if (listen) keys::listen();
    ImGui::Begin("w");
    if (write) {
      ImGui::SetKeyboardFocusHere();
      ImGui::InputText("##t", text.data(), 1, ImGuiInputTextFlags_ReadOnly);
    }
    ImGui::End();
    keys::end_frame();
    ImGui::Render();
    return r;
  }
  bool press(Action a, ImGuiKeyChord c, bool listen = false) {
    auto& io = ImGui::GetIO();
    const int mods = c & ImGuiMod_Mask_;
    const auto key = static_cast<ImGuiKey>(c & ~ImGuiMod_Mask_);
    for (auto m : {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt}) {
      if ((mods & m) != 0) io.AddKeyEvent(m, true);
    }
    (void)frame(a, listen);
    io.AddKeyEvent(key, true);
    const bool r = frame(a, listen);
    io.AddKeyEvent(key, false);
    (void)frame(a, listen);
    for (auto m : {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt}) io.AddKeyEvent(m, false);
    (void)frame(a, listen);
    return r;
  }
};

}  // namespace

TEST_CASE("every command has an id and a name in both languages, and no two have the same first keys") {
  std::set<std::string> ids;
  std::set<ImGuiKeyChord> first;
  int at = 0;
  for (const auto& k : keys::all()) {
    CAPTURE(k.id);
    CHECK(static_cast<int>(k.action) == at++);
    CHECK(ids.insert(k.id).second);
    CHECK(keys::find(k.id) == k.action);
    kk::gui::set_lang(kk::gui::Lang::Ru);
    CHECK(std::string(kk::gui::tr(k.name)) != k.name);
    kk::gui::set_lang(kk::gui::Lang::En);
    if (k.first != 0) {
      CHECK(first.insert(k.first).second);
      CHECK_FALSE(keys::reserved(k.first));
    }
  }
  CHECK(at == static_cast<int>(Action::Count));
  CHECK_FALSE(keys::find("nothing").has_value());
}

TEST_CASE("keys given to one command are taken from the other, and come back") {
  keys::load({});
  CHECK(keys::changes().empty());
  CHECK(keys::set(Action::Arrange, ctrl(ImGuiKey_L)) == Action::Lock);
  CHECK(keys::of(Action::Lock) == 0);
  CHECK(keys::changes() == std::map<std::string, std::string>{{"arrange", "Ctrl+L"}, {"lock", ""}});
  CHECK(keys::set(Action::Settings, 0) == std::nullopt);
  CHECK(keys::set(Action::Up, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Comma) == std::nullopt);
  CHECK(keys::text(keys::of(Action::Up)) == "Ctrl+Shift+,");
  const auto saved = keys::changes();
  keys::load({});
  CHECK(keys::of(Action::Lock) == ctrl(ImGuiKey_L));
  keys::load(saved);
  CHECK(keys::changes() == saved);
  CHECK(keys::of(Action::Arrange) == ctrl(ImGuiKey_L));
  keys::load({});
}

TEST_CASE("a file edited by hand breaks nothing") {
  keys::load({{"arrange", "Ctrl+L"}, {"fit", "Ctrl+Nonsense"}, {"nobody", "F3"}, {"tests", "Enter"}, {"undo", "Ctrl+Z"}});
  CHECK(keys::of(Action::Arrange) == ctrl(ImGuiKey_L));
  CHECK(keys::of(Action::Lock) == 0);  // it has no keys of its own now
  CHECK(keys::of(Action::Fit) == 0);
  CHECK(keys::of(Action::Tests) == 0);  // Enter belongs to the texts
  CHECK(keys::of(Action::Undo) == ctrl(ImGuiKey_Z));
  // Two commands that changed places.
  keys::load({{"new", "Ctrl+O"}, {"open", "Ctrl+N"}});
  CHECK(keys::of(Action::NewProject) == ctrl(ImGuiKey_O));
  CHECK(keys::of(Action::OpenFolder) == ctrl(ImGuiKey_N));
  keys::load({});
}

TEST_CASE("keys of texts are not given to commands") {
  for (ImGuiKeyChord c : {static_cast<ImGuiKeyChord>(ImGuiKey_Enter), static_cast<ImGuiKeyChord>(ImGuiKey_Escape), ctrl(ImGuiKey_C), ctrl(ImGuiKey_V), ctrl(ImGuiKey_Tab)}) {
    CHECK(keys::reserved(c));
  }
  CHECK_FALSE(keys::reserved(ImGuiKey_G));
  CHECK_FALSE(keys::reserved(ctrl(ImGuiKey_Z)));
  CHECK_FALSE(keys::reserved(static_cast<ImGuiKeyChord>(ImGuiMod_Alt) | ImGuiKey_UpArrow));
}

TEST_CASE("a command hears its keys, but a letter only while nobody writes") {
  Screen s;
  CHECK(s.press(Action::Lock, ctrl(ImGuiKey_L)));
  CHECK_FALSE(s.press(Action::Lock, ImGuiKey_L));
  (void)keys::set(Action::Arrange, ImGuiKey_G);
  CHECK(s.press(Action::Arrange, ImGuiKey_G));
  s.write = true;
  for (int i = 0; i < 3; ++i) (void)s.frame(Action::Arrange);
  CHECK_FALSE(s.press(Action::Arrange, ImGuiKey_G));
  CHECK(s.press(Action::Lock, ctrl(ImGuiKey_L)));
  CHECK(s.press(Action::SchemaOnly, ImGuiKey_F11));
}

TEST_CASE("while keys are being chosen no command hears them") {
  Screen s;
  CHECK_FALSE(s.press(Action::Lock, ctrl(ImGuiKey_L), true));
  (void)s.frame(Action::Lock);
  CHECK(s.press(Action::Lock, ctrl(ImGuiKey_L)));
}

TEST_CASE("chosen keys are kept in the settings") {
  kk::test::TempDir dir;
  setenv("XDG_CONFIG_HOME", dir.path().string().c_str(), 1);
  kk::gui::GuiSettings s;
  s.keys = {{"arrange", "Ctrl+L"}, {"lock", ""}};
  REQUIRE(kk::gui::save_settings(s));
  CHECK(kk::gui::load_settings().keys == s.keys);
  REQUIRE(kk::base::write_file(kk::gui::settings_path(), R"({"keys":{"lock":5,"fit":"F3"}})"));
  CHECK(kk::gui::load_settings().keys == std::map<std::string, std::string>{{"fit", "F3"}});
  unsetenv("XDG_CONFIG_HOME");
}
