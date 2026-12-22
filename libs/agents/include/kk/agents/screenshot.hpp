#pragma once
// Screenshots of the program for the designer (docs/adr/0093). A page project is opened by a headless browser of this
// computer (Chromium, Chrome, Edge, Brave or Firefox); any other program by [design] screenshot_command, which writes
// the picture itself. Nothing here needs a model.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/core/config.hpp"
#include "kk/core/error.hpp"
#include "kk/core/schema.hpp"

namespace kk::agents {

// The size of the window a screenshot shows and how long the program runs before it is taken.
struct ShotSize {
  int width = 1280;
  int height = 800;
  int wait_ms = 2000;
};
inline constexpr ShotSize kDesktopShot{.width = 1280, .height = 800, .wait_ms = 2000};
inline constexpr ShotSize kPhoneShot{.width = 390, .height = 844, .wait_ms = 2000};
// A size as asked, within what a screenshot may be: 200 to 2560 pixels a side, 0 to 15 s of waiting.
ShotSize clamp_shot(ShotSize s);

// What a screenshot shows: the page a browser opens, or the command that takes it.
struct ShotTarget {
  std::filesystem::path page;     // absolute
  std::string command;            // [design] screenshot_command
  std::filesystem::path browser;  // the browser of the page
  std::filesystem::path root;     // where the command runs: the project root
  std::string shown;              // what the designer is told it looks at
  std::string why_none;           // nothing to look at, and why
  [[nodiscard]] bool ok() const { return why_none.empty(); }
};

// [design] screenshot_command when it is set, else the page of a page project (run_target) with a browser.
ShotTarget shot_target(const core::Schema& schema, const core::Config& cfg);
// [design] browser when it is set (a name or a path), else the first browser found on this computer; "" = none.
std::filesystem::path find_browser(const core::Config& cfg);
// The command line of a headless screenshot of `page` (Firefox by the name of its program, else the flags of Chromium).
std::vector<std::string> browser_argv(const std::filesystem::path& browser, const std::filesystem::path& page,
                                      const std::filesystem::path& out, const std::filesystem::path& profile, ShotSize size);
// [design] screenshot_command with {out} (quoted), {width}, {height} and {wait_ms} filled in.
std::string shot_command(std::string_view tmpl, const std::filesystem::path& out, ShotSize size);
// "image/png" or "image/jpeg" by the first bytes of a file; "" for anything else.
std::string image_type(std::string_view bytes);
// Takes the screenshot into `out` (a PNG or JPEG of at most 5 MB), the command run from the target's root within 60 s,
// without the secrets of this environment.
kk::Result<std::filesystem::path> take_screenshot(const ShotTarget& target, ShotSize size, const std::filesystem::path& out);

}  // namespace kk::agents
