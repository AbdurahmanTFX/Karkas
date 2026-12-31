#include "kk/build/look.hpp"

#include <fmt/format.h>
#include <stb_image.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <regex>
#include <sstream>
#include <string_view>
#include <thread>

#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/run.hpp"
#include "kk/build/screenshot.hpp"
#include "screen.hpp"

namespace kk::build {

namespace {

using Clock = std::chrono::steady_clock;
constexpr std::uint32_t kGround = 0xffffff;  // of the screen nobody sees (Xvfb -wr)
constexpr std::size_t kLastLines = 20;
constexpr int kLooks = 6;  // at one window

// A screen nobody sees, for as long as this lives.
class Screen {
 public:
  explicit Screen(const fs::path& program) : folder_(base::private_folder("karkas-look")) {
    base::RunOptions o;
    // White, so that a black window that nobody drew into stands out.
    o.argv = {program.string(), "-displayfd", "1", "-wr", "-noreset", "-screen", "0", "1280x800x24", "-nolisten", "tcp", "-fbdir", folder_.string()};
    o.cwd = folder_;
    o.timeout = std::chrono::milliseconds(0);
    o.max_output = 64u << 10;
    o.stop = [this] { return over_.load(); };
    o.stop_time = std::chrono::milliseconds(1000);
    o.on_output = [this](std::string_view said) {
      std::lock_guard lk(m_);
      said_ += said;
      changed_.notify_all();
    };
    server_ = std::jthread([this, o = std::move(o)] {
      (void)base::run(o);
      std::lock_guard lk(m_);
      gone_ = true;
      changed_.notify_all();
    });
    std::unique_lock lk(m_);
    changed_.wait_for(lk, std::chrono::seconds(10), [this] { return gone_ || !number().empty(); });
    if (const auto n = number(); !gone_ && !n.empty()) display_ = ":" + n;
  }
  ~Screen() {
    over_ = true;
    if (server_.joinable()) server_.join();
    std::error_code ec;
    fs::remove_all(folder_, ec);
  }
  Screen(const Screen&) = delete;
  Screen& operator=(const Screen&) = delete;

  [[nodiscard]] const std::string& display() const { return display_; }  // "" = it did not come up
  [[nodiscard]] std::optional<Seen> now() const {
    const auto bytes = base::read_file(folder_ / "Xvfb_screen0");
    const auto picture = bytes ? read_xwd(*bytes) : Result<Picture>(fail("look", "no picture"));
    return picture ? std::optional(seen_on(*picture, kGround)) : std::nullopt;
  }

 private:
  // The line with nothing but a number, once it is whole: with other X servers running Xvfb complains of them first.
  [[nodiscard]] std::string number() const {
    std::istringstream lines(said_.substr(0, said_.rfind('\n') + 1));
    for (std::string line; std::getline(lines, line);) {
      if (!line.empty() && std::ranges::all_of(line, [](unsigned char c) { return std::isdigit(c) != 0; })) return line;
    }
    return {};
  }

  fs::path folder_;
  std::atomic<bool> over_ = false;
  std::mutex m_;
  std::condition_variable changed_;
  std::string said_, display_;
  bool gone_ = false;
  std::jthread server_;
};

std::string last_lines(const std::string& text) {
  auto lines = base::split(text, '\n');
  if (lines.size() > kLastLines) lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(kLastLines));
  return base::join(lines, "\n");
}

Look of_page(const project::Schema& schema, const project::Config& cfg) {
  Look out;
  auto page = cfg;
  page.design_command.clear();  // the page itself, not what a command makes of it
  const auto target = shot_target(schema, page);
  if (!target.ok()) {
    out.why = target.why_none;
    return out;
  }
  const auto folder = base::private_folder("karkas-look");
  const auto shot = take_screenshot(target, kDesktopShot, folder / "page.png");
  const auto bytes = shot ? base::read_file(*shot) : Result<std::string>(std::unexpected(shot.error()));
  std::error_code ec;
  fs::remove_all(folder, ec);
  if (!bytes) {
    out.why = "the page could not be looked at: " + bytes.error().message;
    return out;
  }
  out.started = true;
  int w = 0, h = 0, n = 0;
  const std::unique_ptr<stbi_uc, void (*)(void*)> px(
      stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes->data()), static_cast<int>(bytes->size()), &w, &h, &n, 3), stbi_image_free);
  if (!px) {
    out.why = "the picture of the page cannot be read";
    return out;
  }
  Picture p{w, h, {}};
  const auto count = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
  p.pixels.reserve(count);
  for (std::size_t i = 0; i < count; ++i) p.pixels.push_back(std::uint32_t{px.get()[3 * i]} << 16 | std::uint32_t{px.get()[3 * i + 1]} << 8 | px.get()[3 * i + 2]);
  out.window = seen_on(p, std::nullopt);
  return out;
}

}  // namespace

std::optional<Seen> all_told(const std::vector<Seen>& looks) {
  if (looks.empty()) return std::nullopt;
  const std::vector<Seen> later(looks.begin() + static_cast<std::ptrdiff_t>(looks.size() / 2), looks.end());
  if (std::ranges::contains(later, Seen::Something)) return Seen::Something;
  return std::ranges::all_of(later, [&](Seen s) { return s == later.front(); }) ? std::optional(later.front()) : std::nullopt;
}

bool crashed_with(int exit_code) {
#ifdef _WIN32
  return static_cast<std::uint32_t>(exit_code) >= 0xC0000000u && static_cast<std::uint32_t>(exit_code) != 0xC000013Au;  // Ctrl+C
#else
  return exit_code == 132 || exit_code == 134 || exit_code == 135 || exit_code == 136 || exit_code == 139;  // ILL, ABRT, BUS, FPE, SEGV
#endif
}

bool died_of_an_error(std::string_view output) {
  static const std::regex dead(R"(Traceback \(most recent call last\):|(^|\n)(thread '[^'\n]*'( \(\d+\))? panicked at |panic: |fatal error: |Node\.js v\d+\.\d+\.\d+\s*(\n|$)|Exception in thread "|[^\n]*:\d+:in [^\n]*\(\w*(Error|Exception)\)))");
  return std::regex_search(output.begin(), output.end(), dead);
}

Look look_at(const project::Schema& schema, const project::Config& cfg) {
  Look out;
  if (!cfg.done_start) {
    out.why = "[done] start = false";
    return out;
  }
  auto target = run_target(schema, cfg);
  if (!target.ok()) {  // its own build made it: started as it is, karkas.toml is nothing a check writes into
    auto with = cfg;
    with.run_command = sole_program(schema, cfg);
    if (!with.run_command.empty()) target = run_target(schema, with);
  }
  if (!target.ok()) {
    out.why = target.error;
    return out;
  }
  if (!target.page.empty()) return of_page(schema, cfg);

  const auto wait = std::chrono::milliseconds(1000 * std::clamp(cfg.done_wait_s, 1, 60));
  std::unique_ptr<Screen> screen;
#ifdef _WIN32
  out.why = "windows are not looked at on Windows";
#else
  if (const auto xvfb = base::find_installed("Xvfb"); xvfb.empty()) {
    out.why = "no Xvfb on this computer";
  } else {
    screen = std::make_unique<Screen>(xvfb);
    if (screen->display().empty()) {
      out.why = "Xvfb did not start";
      screen.reset();
    }
  }
#endif
  std::vector<Seen> looks;
  base::RunOptions o;
  o.argv = target.argv;
  o.cwd = schema.root;
  o.timeout = wait + std::chrono::seconds(15);
  o.max_output = 1u << 20;
  o.no_core = true;
  o.stop_time = std::chrono::milliseconds(1000);
  if (screen) {
    // The desktop of the person is not found without XDG_RUNTIME_DIR; nothing is heard of the program either.
    o.env = {{"DISPLAY", screen->display()}, {"SDL_VIDEODRIVER", "x11"}, {"SDL_VIDEO_DRIVER", "x11"}, {"GDK_BACKEND", "x11"}, {"QT_QPA_PLATFORM", "xcb"},
             {"SDL_AUDIODRIVER", "dummy"}, {"SDL_AUDIO_DRIVER", "dummy"}, {"ALSOFT_DRIVERS", "null"}, {"PULSE_SERVER", "none"}};
  } else {
    o.env = display_environment();
  }
  const auto began = Clock::now();
  o.stop = [&] {
    const auto passed = Clock::now() - began;
    if (screen && passed >= wait * (static_cast<int>(looks.size()) + 1) / kLooks && std::ssize(looks) < kLooks) {
      if (const auto seen = screen->now()) looks.push_back(*seen);
    }
    return passed >= wait;
  };
  const auto r = base::run(o);
  if (!r) {
    out.why = "the program could not be started: " + r.error().message;
    return out;
  }
  out.started = true;
  out.ended = !r->stopped && !r->timed_out;
  out.exit_code = r->exit_code;
  out.crashed = out.ended && (crashed_with(r->exit_code) || (r->exit_code != 0 && died_of_an_error(r->output)));
  out.output = last_lines(r->output);
  const auto said = [&](std::initializer_list<std::string_view> words) {
    return std::ranges::any_of(words, [low = base::to_lower(r->output)](std::string_view w) { return base::contains(low, w); });
  };
  if (out.crashed && said({"eoferror", "eof when reading", "no line found"})) {
    out.crashed = false;
    out.why = "it asks for something, and nobody is here to answer";
    return out;
  }
  if (!screen) {
    if (out.crashed && said({"display", "x server", "video device", "video driver"})) {
      out.crashed = false;
      out.why = "there is no screen for it, and it needs one";
    }
    return out;
  }
  out.window = all_told(looks);
  if (!out.window) out.why = looks.empty() ? "it ended before anybody could look" : "its window came too late to be judged";
  return out;
}

}  // namespace kk::build
