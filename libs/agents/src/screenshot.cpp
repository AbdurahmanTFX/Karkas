#include "kk/agents/screenshot.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>

#include "kk/agents/run.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/platform.hpp"
#include "kk/core/text.hpp"
#include "kk/runner/runner.hpp"

namespace kk::agents {

namespace fs = std::filesystem;

namespace {

constexpr std::uintmax_t kMaxShotBytes = 5u << 20;  // what the Claude API takes of one picture
constexpr auto kShotTimeout = std::chrono::seconds(60);

// The page as a browser opens it: file:///p/index.html, a space and the signs of a URL written out.
std::string file_url(const fs::path& page) {
  std::string path = page.generic_string();
  if (!path.starts_with('/')) path.insert(0, "/");  // C:/x → /C:/x
  std::string out = "file://";
  for (char c : path) {
    if (c == ' ' || c == '#' || c == '?' || c == '%') {
      out += fmt::format("%{:02X}", static_cast<unsigned char>(c));
    } else {
      out += c;
    }
  }
  return out;
}

std::string quoted(const std::string& s) {
#ifdef _WIN32
  return "\"" + s + "\"";
#else
  return "'" + core::replace_all(s, "'", "'\\''") + "'";
#endif
}

bool is_firefox(const fs::path& browser) { return core::contains(core::to_lower(browser.filename().string()), "firefox"); }

// The browsers looked for, the most common first.
std::vector<std::string> browser_candidates() {
#ifdef _WIN32
  std::vector<std::string> out;
  for (const char* var : {"PROGRAMFILES", "PROGRAMFILES(X86)", "LOCALAPPDATA"}) {
    const char* base = std::getenv(var);
    if (base == nullptr || *base == '\0') continue;
    for (const char* rel : {"Google/Chrome/Application/chrome.exe", "Microsoft/Edge/Application/msedge.exe",
                            "BraveSoftware/Brave-Browser/Application/brave.exe", "Chromium/Application/chrome.exe",
                            "Mozilla Firefox/firefox.exe"}) {
      out.push_back((fs::path(base) / rel).string());
    }
  }
  for (const char* name : {"chrome", "msedge", "chromium", "brave", "firefox"}) out.emplace_back(name);
  return out;
#elif defined(__APPLE__)
  return {"/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", "/Applications/Chromium.app/Contents/MacOS/Chromium",
          "/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge", "/Applications/Brave Browser.app/Contents/MacOS/Brave Browser",
          "/Applications/Firefox.app/Contents/MacOS/firefox", "chromium", "google-chrome", "firefox"};
#else
  return {"chromium", "chromium-browser", "google-chrome-stable", "google-chrome", "microsoft-edge-stable", "microsoft-edge",
          "brave-browser", "brave", "firefox"};
#endif
}

// What a program on the screen needs of this environment, which the runner leaves out with the secrets.
std::map<std::string, std::string> display_environment() {
  std::map<std::string, std::string> env;
  for (const char* name : {"DISPLAY", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "XAUTHORITY", "DBUS_SESSION_BUS_ADDRESS"}) {
    if (const char* v = std::getenv(name); v != nullptr && *v != '\0') env[name] = v;
  }
  return env;
}

}  // namespace

ShotSize clamp_shot(ShotSize s) {
  s.width = std::clamp(s.width, 200, 2560);
  s.height = std::clamp(s.height, 200, 2560);
  s.wait_ms = std::clamp(s.wait_ms, 0, 15000);
  return s;
}

fs::path find_browser(const core::Config& cfg) {
  std::error_code ec;
  if (!cfg.design_browser.empty()) {
    const fs::path p(cfg.design_browser);
    if (p.has_parent_path()) return fs::is_regular_file(p, ec) ? p : fs::path();
    return core::find_installed(cfg.design_browser);
  }
  for (const auto& c : browser_candidates()) {
    fs::path p(c);
    if (p.is_absolute()) {
      if (fs::is_regular_file(p, ec)) return p;
    } else if (auto found = core::find_installed(c); !found.empty()) {
      return found;
    }
  }
  return {};
}

ShotTarget shot_target(const core::Schema& schema, const core::Config& cfg) {
  ShotTarget t;
  t.root = schema.root;
  if (!core::trim(cfg.design_command).empty()) {
    t.command = cfg.design_command;
    t.shown = "the program, by [design] screenshot_command: " + cfg.design_command;
    return t;
  }
  const auto run = run_target(schema, cfg);
  if (run.page.empty()) {
    t.why_none = run.ok() && !run.argv.empty()
                     ? "the program is no page: [design] screenshot_command of karkas.toml names how its screenshot is taken"
                     : "no page to open (" + (run.error.empty() ? std::string("the project has none") : run.error) +
                           ") and no [design] screenshot_command";
    return t;
  }
  t.page = run.page;
  t.shown = core::rel_str(schema.root, run.page);
  t.browser = find_browser(cfg);
  if (t.browser.empty()) {
    t.why_none = cfg.design_browser.empty()
                     ? "no browser found on this computer to take a screenshot of the page (Chromium, Chrome, Edge, Brave or "
                       "Firefox; [design] browser of karkas.toml names one)"
                     : "[design] browser " + cfg.design_browser + " is not found";
  }
  return t;
}

std::vector<std::string> browser_argv(const fs::path& browser, const fs::path& page, const fs::path& out, const fs::path& profile,
                                      ShotSize size) {
  size = clamp_shot(size);
  const std::string window = fmt::format("--window-size={},{}", size.width, size.height);
  if (is_firefox(browser)) {
    // Firefox takes the picture when the page has loaded: it has no wait of its own.
    return {browser.string(), "--headless", "--no-remote", "--profile", profile.string(), window, "--screenshot", out.string(), file_url(page)};
  }
  return {browser.string(),
          "--headless=new",
          "--disable-gpu",
          "--hide-scrollbars",
          "--mute-audio",
          "--no-first-run",
          "--no-default-browser-check",
          "--disable-extensions",
          "--user-data-dir=" + profile.string(),
          window,
          fmt::format("--virtual-time-budget={}", size.wait_ms),
          "--screenshot=" + out.string(),
          file_url(page)};
}

std::string shot_command(std::string_view tmpl, const fs::path& out, ShotSize size) {
  size = clamp_shot(size);
  std::string s(tmpl);
  s = core::replace_all(std::move(s), "{out}", quoted(out.string()));
  s = core::replace_all(std::move(s), "{width}", std::to_string(size.width));
  s = core::replace_all(std::move(s), "{height}", std::to_string(size.height));
  return core::replace_all(std::move(s), "{wait_ms}", std::to_string(size.wait_ms));
}

std::string image_type(std::string_view bytes) {
  if (bytes.starts_with(std::string_view("\x89PNG\r\n\x1a\n", 8))) return "image/png";
  if (bytes.starts_with(std::string_view("\xff\xd8\xff", 3))) return "image/jpeg";
  return {};
}

kk::Result<fs::path> take_screenshot(const ShotTarget& target, ShotSize size, const fs::path& out) {
  if (!target.ok()) return kk::fail("screenshot", target.why_none);
  std::error_code ec;
  fs::create_directories(out.parent_path(), ec);
  fs::remove(out, ec);
  runner::RunOptions o;
  o.cwd = target.root;
  o.timeout = kShotTimeout;
  o.env = display_environment();
  o.max_output = 64u << 10;
  fs::path profile;
  if (!target.command.empty()) {
    const auto line = shot_command(target.command, out, size);
#ifdef _WIN32
    o.argv = {"cmd.exe", "/d", "/s", "/c", runner::cmd_exe_command(line)};
#else
    o.argv = {"/bin/sh", "-c", line};
#endif
  } else {
    // A profile of its own: the browser of the human stays as it is, and a running one does not take the page.
    static std::atomic<int> n{0};
    profile = fs::temp_directory_path(ec) / fmt::format("karkas-shot-{}-{}", core::current_pid(), ++n);
    fs::create_directories(profile, ec);
    o.argv = browser_argv(target.browser, target.page, out, profile, size);
  }
  auto r = runner::run(o);
  if (!profile.empty()) fs::remove_all(profile, ec);
  if (!r) return kk::fail("screenshot", r.error().message);
  const auto said = [&] { return core::truncate_utf8(core::trim(r->output), 400); };
  if (r->timed_out) return kk::fail("screenshot", fmt::format("no screenshot within {} s: {}", kShotTimeout.count(), said()));
  if (!fs::is_regular_file(out, ec)) {
    return kk::fail("screenshot", fmt::format("no picture was written (exit code {}): {}", r->exit_code, said()));
  }
  if (const auto bytes = fs::file_size(out, ec); bytes > kMaxShotBytes) {
    return kk::fail("screenshot", fmt::format("the screenshot has {} MB, more than the 5 a model takes", bytes >> 20));
  }
  if (image_type(core::read_file(out).value_or("")).empty()) {
    return kk::fail("screenshot", fmt::format("{} is not a PNG or JPEG (exit code {}): {}", out.filename().string(), r->exit_code, said()));
  }
  return out;
}

}  // namespace kk::agents
