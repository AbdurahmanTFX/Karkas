// What leaves the project: the page for the library (export_dialog.hpp, docs/adr/0115).
#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <filesystem>
#include <string>

#include "kk/gui/export_dialog.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/test/screen.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

std::filesystem::path written(const std::filesystem::path& root, int blocks) {
  test::write(root / "project.ksl", "@project p\nlang    python\n");
  for (int i = 0; i < blocks; ++i) {
    const auto id = "part" + std::to_string(i);
    test::write(root / "blocks" / id / "block.ksl", "@block " + id + "\npurpose does a part of it\nkind    leaf\nthread  any\n");
    test::write(root / "blocks" / id / (id + ".py"), "def part():\n    return 1\n");
  }
  return root;
}

}  // namespace

TEST_CASE("sending: every block is seen at once, the list does not scroll in a dialog that scrolls itself") {
  for (const int blocks : {1, 6, 14, 90}) {
    CAPTURE(blocks);
    test::Screen screen{ImVec2(1300, 800)};
    test::TempDir d{"sending"};
    gui::set_lang(gui::Lang::En);
    gui::GuiSettings settings;
    gui::Worker worker(written(d / "p", blocks), project::Config{}, [] {});
    gui::State s(worker, settings, false, d / "p", [] {});
    gui::ExportDialog dialog(s);
    dialog.open_sending("");
    for (int i = 0; i < 8; ++i) (void)screen.frame(1300, [&] { dialog.draw(); });
    const ImGuiWindow *window = nullptr, *list = nullptr;
    for (const auto* w : ImGui::GetCurrentContext()->Windows) {
      if (!w->Active) continue;
      const std::string name = w->Name;
      if (name.find("###leaves") != std::string::npos) (name.find("/blocks_") != std::string::npos ? list : window) = w;
    }
    REQUIRE(window != nullptr);
    REQUIRE(list != nullptr);
    CHECK(window->ScrollMax.y == 0.0f);  // its button is seen, however many there are
    CHECK((list->ScrollMax.y == 0.0f) == (blocks < 90));
    CHECK(list->Size.y >= ImGui::GetFrameHeight() * static_cast<float>(std::min(blocks, 10)));
  }
}
