// karkas-gui (14): Dear ImGui (docking) + GLFW + OpenGL 3.3 + imgui-node-editor.
//   karkas-gui [--project <dir>] [--scope <block>] [--select <block>] [--all-levels]
//              [--lang en|ru] [--block-scale F] [--settings] [--project-settings] [--chat] [--script "..."] [--drag x1,y1,x2,y2]
//              [--frames N --screenshot out.png] [--size WxH] [--scale F]   (headless checks; --scale: the display's
//                scale, so the picture is the same on every screen)
//              [--show] [--max-seconds S] [--record out.rgb|-]   (a demo: the window shown, the scripted
//                pointer drawn; --record writes every frame of the script as raw RGB, the clock of the
//                interface going 1/25 s per frame, for ffmpeg -f rawvideo -r 25)
// Without a project (started outside one) the window opens with "Open project".
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <spdlog/spdlog.h>

#include <GL/gl.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "frame_clock.hpp"
#include "headless.hpp"
#include "kk/base/paths.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/corners.hpp"
#include "kk/gui/drop.hpp"
#include "kk/gui/image_decode.hpp"
#include "kk/gui/keys.hpp"
#include "kk/gui/script.hpp"
#include "kk/gui/start_page.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/ui.hpp"
#include "kk/gui/viewports.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/project/project_files.hpp"
#include "options.hpp"
#include "theme_cursors.hpp"

namespace fs = std::filesystem;

namespace kk::gui {
std::vector<std::span<const unsigned char>> app_icon_pngs();  // generated: packaging/icons (ADR 0046)
}  // namespace kk::gui

namespace {

using kk::gui::Options;

void render(GLFWwindow* window) {
  ImGui::Render();
  kk::gui::anim::windows();
  int w = 0;
  int h = 0;
  glfwGetFramebufferSize(window, &w, &h);
  glViewport(0, 0, w, h);
  const ImVec4 bg = kk::gui::theme::col(kk::gui::theme::kEditorBg);
  glClearColor(bg.x, bg.y, bg.z, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

// The application icon (ADR 0046) on X11 and Windows; on Wayland the desktop takes it from the .desktop
// file named after the application id ("karkas"), and GLFW cannot set one.
void set_window_icon(GLFWwindow* window) {
  if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND) return;
  std::vector<kk::gui::Pixels> pixels;
  for (auto png : kk::gui::app_icon_pngs()) {
    auto px = kk::gui::decode_image(std::vector<std::uint8_t>(png.begin(), png.end()), 256);
    if (px.error.empty() && px.w > 0) pixels.push_back(std::move(px));
  }
  std::vector<GLFWimage> images;
  for (auto& px : pixels) images.push_back(GLFWimage{px.w, px.h, px.rgba.data()});
  if (!images.empty()) glfwSetWindowIcon(window, static_cast<int>(images.size()), images.data());
}

// The main window: OpenGL 3.3, hidden in a headless check, its icon, files dropped on it. nullptr when there is none.
GLFWwindow* open_window(const Options& o) {
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
  glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
  if (o.frames > 0 && !o.show) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
  // The windows of the tiles sent out (ADR 0032) carry the same application id: one group in
  // the task bar, and window rules of the desktop can name them ("karkas").
  glfwWindowHintString(GLFW_WAYLAND_APP_ID, "karkas");
  glfwWindowHintString(GLFW_X11_CLASS_NAME, "karkas");
  glfwWindowHintString(GLFW_X11_INSTANCE_NAME, "karkas");
  GLFWwindow* window = glfwCreateWindow(o.win_w, o.win_h, "Karkas", nullptr, nullptr);
  if (window == nullptr) return nullptr;
  glfwMakeContextCurrent(window);
  set_window_icon(window);
  // Files dropped on the window: images and files for the note being edited (ADR 0041).
  glfwSetDropCallback(window, [](GLFWwindow*, int count, const char** paths) {
    kk::gui::push_dropped(std::vector<std::string>(paths, paths + count));
  });
  return window;
}

// The ImGui context over the window: the tiles (ui_shell.cpp, ADR 0021, 0032), the display's scale, the theme and fonts,
// and the settings of ~/.config/karkas/gui.json, with the command line's values for this run only.
kk::gui::GuiSettings init_imgui(GLFWwindow* window, const Options& o, const std::string& font_cfg) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  io.ConfigWindowsResizeFromEdges = true;
  io.ConfigWindowsMoveFromTitleBarOnly = true;  // a drag inside a window selects text or pans, never moves it
  io.IniFilename = nullptr;  // the dock layout is kept in ~/.config/karkas/gui_layout.ini (DockLayout)
  float xs = 1.0f;
  float ys = 1.0f;
  glfwGetWindowContentScale(window, &xs, &ys);
  float scale = std::max(1.0f, o.forced_scale > 0 ? o.forced_scale : xs);
  // IDE look (theme.hpp): dark theme, UI/heading/monospace fonts with Cyrillic, icon glyphs.
  kk::gui::theme::apply(scale);
  kk::gui::theme::load_fonts(scale, font_cfg);
  auto settings = kk::gui::load_settings();
  if (!o.lang.empty()) settings.lang = kk::gui::lang_from_code(o.lang);
  if (o.block_scale > 0) settings.block_scale = std::clamp(o.block_scale, kk::gui::kMinBlockScale, kk::gui::kMaxBlockScale);
  kk::gui::set_lang(settings.lang);
  kk::gui::theme::use(settings.palette, settings.light, false);
  kk::gui::keys::load(settings.keys);
  io.FontGlobalScale = settings.ui_scale;
  // Narrower than this the panels have no room even for their tool bars' icons (ADR 0043).
  {
    float k = std::max(1.0f, settings.ui_scale);
    glfwSetWindowSizeLimits(window, static_cast<int>(600 * k), static_cast<int>(420 * k), GLFW_DONT_CARE, GLFW_DONT_CARE);
  }
  ImGui_ImplGlfw_InitForOpenGL(window, true);
  ImGui_ImplOpenGL3_Init("#version 330");
  kk::gui::viewports::init(window, true);
  return settings;
}

// The dock layout of the tiles from the last run; headless checks always start from the default layout and never write
// it. --layout FILE: this file instead (also in headless checks, which otherwise use neither).
class DockLayout {
 public:
  explicit DockLayout(fs::path file) : file_(std::move(file)) {}

  void load() const {
    if (file_.empty()) return;
    if (auto ini = kk::base::read_file(file_)) {
      auto clean = kk::gui::clean_layout_ini(*ini);
      ImGui::LoadIniSettingsFromMemory(clean.data(), clean.size());
    }
  }
  // When ImGui asks for it, or `now`.
  void save(ImGuiIO& io, bool now) const {
    if (!io.WantSaveIniSettings && !now) return;
    io.WantSaveIniSettings = false;
    if (file_.empty()) return;
    std::size_t n = 0;
    const char* text = ImGui::SaveIniSettingsToMemory(&n);
    (void)kk::base::write_file(file_, kk::gui::clean_layout_ini(std::string_view(text, n)));
  }

 private:
  fs::path file_;
};

// KARKAS_GUI_PROFILE=1: CPU time of a frame (UI + render submit), every 60 frames.
class FrameProfile {
 public:
  void add(double ms, double draw_ms) {
    sum_ += ms;
    max_ = std::max(max_, ms);
    draw_ += draw_ms;
    if (++n_ == 60) {
      std::cerr << "karkas-gui: frame cpu avg " << sum_ / n_ << " ms (ui " << draw_ / n_ << " ms), max " << max_ << " ms\n";
      sum_ = max_ = draw_ = 0;
      n_ = 0;
    }
  }

 private:
  double sum_ = 0;
  double max_ = 0;
  double draw_ = 0;
  int n_ = 0;
};

// The window's life: the start page until a project is chosen, the project, and the next one it opens.
class Program {
 public:
  Program(const Options& o, kk::gui::InputScript& script, GLFWwindow* window, kk::gui::GuiSettings& settings, kk::gui::ThemeCursors& cursors,
          bool own_pace)
      : o_(o),
        script_(script),
        window_(window),
        io_(ImGui::GetIO()),
        settings_(settings),
        cursors_(cursors),
        persist_(o.frames == 0),  // headless runs (--frames) never write the settings or the layout
        layout_(!o.layout_file.empty() ? fs::path(o.layout_file) : persist_ ? kk::gui::layout_path() : fs::path()),
        clock_(window, io_, own_pace, o.frames > 0, !o.record.empty()),
        recorder_(o.record, o.show, o.frames) {}

  // The exit code.
  int run(std::optional<fs::path> root) {
    layout_.load();
    cursors_.load(io_);
    bool first_project = true;  // command-line --scope/--select/... apply to the first project only
    while (!quit_ && glfwWindowShouldClose(window_) == 0) {
      if (!root) {
        root = start_page();
        continue;
      }
      auto cfg = kk::project::load_config(*root);
      if (!cfg) {
        std::cerr << "karkas-gui: " << cfg.error().str() << "\n";
        if (o_.frames > 0) return 1;
        root.reset();
        continue;
      }
      auto next_project = project(*root, *cfg, first_project);
      first_project = false;
      recorder_.close();
      if (!recorder_.on()) clock_.stop_recording();
      if (next_project) {
        root = *next_project;
        if (root->empty()) root.reset();  // the start page
      } else {
        quit_ = true;
      }
    }
    if (o_.frames == 0) layout_.save(io_, true);  // changes of the last seconds (ImGui saves a few seconds after a change)
    return 0;
  }

 private:
  // The start of a frame: the backends, the script's input when it plays, the frame of ImGui and of the window's parts.
  void begin_frame(bool play_script) {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    if (recorder_.on()) io_.DeltaTime = 1.0f / 25.0f;  // a recorded frame is 1/25 s of the video
    kk::gui::viewports::before_new_frame();
    if (play_script) script_.step(io_);
    ImGui::NewFrame();
    kk::gui::anim::begin_frame(settings_.animations);
    kk::gui::theme::begin_frame();
    kk::gui::viewports::keep_floating_inside();
    kk::gui::corners::begin_frame(!kk::gui::viewports::enabled() || kk::gui::viewports::virtual_positions());
  }

  // The frame drawn: rendered, recorded when `record`, the other windows of the desktop, the cursor.
  void end_frame(bool record) {
    kk::gui::keys::end_frame();
    render(window_);
    if (record) recorder_.frame(window_);
    kk::gui::viewports::render_other_windows(window_);
    cursors_.apply(window_, io_);
  }

  // No project yet: the start page over the whole window (ADR 0071). The project chosen; none when the program ends.
  std::optional<fs::path> start_page() {
    glfwSetWindowTitle(window_, "Karkas");
    kk::gui::StartPage start(
        settings_,
        [&] {
          kk::gui::set_lang(settings_.lang);
          io_.FontGlobalScale = settings_.ui_scale;
          if (persist_) kk::gui::save_settings(settings_);
        },
        kk::gui::wake);
    std::optional<fs::path> root;
    int picker_frames = 0;
    while (!root && glfwWindowShouldClose(window_) == 0) {
      const bool playing = o_.frames > 0 && picker_frames >= o_.frames;
      begin_frame(playing);
      if (auto chosen = start.draw()) root = *chosen;
      recorder_.draw_pointer(io_);
      end_frame(playing);
      // Headless check of the welcome screen: capture once the script is done.
      if (o_.frames > 0 && ++picker_frames >= o_.frames && script_.done() && !root) {
        if (!o_.screenshot.empty()) kk::gui::screenshot_to(window_, o_.screenshot);
        quit_ = true;
        break;
      }
      clock_.show();
      clock_.wait(start.busy());
    }
    return root;
  }

  // The schema of a project and its tiles. The project to open next ("" for the start page), none when the program ends.
  std::optional<fs::path> project(const fs::path& root, const kk::project::Config& cfg, bool first) {
    kk::gui::add_recent(settings_, root);
    if (persist_) kk::gui::save_settings(settings_);
    glfwSetWindowTitle(window_, ("Karkas — " + root.filename().string()).c_str());
    kk::gui::Worker worker(root, cfg, kk::gui::wake);
    kk::gui::Ui ui(worker, settings_, persist_, root, kk::gui::wake);
    if (std::exchange(settings_.layout, kk::gui::kLayoutVersion) < kk::gui::kLayoutVersion && o_.layout_file.empty()) {
      settings_.side_frac = std::max(settings_.side_frac, 0.17f);
      ui.reset_layout();
      if (persist_) kk::gui::save_settings(settings_);
    }
    if (first) apply_command_line(ui);
    int frame = 0;
    kk::gui::HeadlessCheck check(o_.frames, o_.max_seconds, !script_.empty());
    const bool profile = std::getenv("KARKAS_GUI_PROFILE") != nullptr;
    FrameProfile prof;
    while (glfwWindowShouldClose(window_) == 0) {
      auto model = worker.model();
      auto t0 = std::chrono::steady_clock::now();
      begin_frame(check.scripting());
      ui.request().char_w = ImGui::CalcTextSize("abcdefghijklmnopqrstuvwxyz").x / 26.0f;
      ui.request().line_h = ImGui::GetTextLineHeightWithSpacing();
      bool animate = ui.draw(model);
      recorder_.draw_pointer(io_);
      double draw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      if (ui.quit_requested()) glfwSetWindowShouldClose(window_, GLFW_TRUE);
      worker.set_request(ui.request());
      end_frame(check.recording());  // the script and the model following it
      layout_.save(io_, false);
      if (profile) prof.add(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), draw_ms);
      ++frame;
      if (auto req = ui.take_open_request(); req && *req != root) return *req;
      if (o_.frames > 0) {
        const bool have = model && model->snap && model->req.scope == ui.request().scope;
        const bool synced = model && model->req == ui.request();
        if (check.step(frame, have, synced, script_.done())) {
          if (!o_.screenshot.empty()) kk::gui::screenshot_to(window_, o_.screenshot);
          layout_.save(io_, true);
          if (std::getenv("KARKAS_GUI_LIST_WINDOWS") != nullptr) kk::gui::list_windows(window_, o_.screenshot);
          quit_ = true;
          return std::nullopt;
        }
      }
      clock_.show();
      clock_.wait(animate);
    }
    return std::nullopt;
  }

  // --settings, --chat, --scope, --select, ... for the first project.
  void apply_command_line(kk::gui::Ui& ui) const {
    if (o_.open_settings) ui.open_settings(false);
    if (o_.open_project_settings) ui.open_settings(true);
    if (o_.open_chat) ui.open_chat();
    ui.request().scope = o_.scope == "root" ? "" : o_.scope;
    // Nothing selected: the block of the level shown (the project at the top).
    ui.request().selected = o_.select.empty() ? ui.request().scope : o_.select;
    ui.request().all_levels = o_.all_levels;
    if (o_.open_proto) ui.open_prototype();
  }

  const Options& o_;
  kk::gui::InputScript& script_;
  GLFWwindow* window_;
  ImGuiIO& io_;
  kk::gui::GuiSettings& settings_;
  kk::gui::ThemeCursors& cursors_;
  const bool persist_;
  DockLayout layout_;
  kk::gui::FrameClock clock_;
  kk::gui::Recorder recorder_;
  bool quit_ = false;
};

}  // namespace

int main(int argc, char** argv) {
  auto opts = kk::gui::parse_options(std::vector<std::string>(argv + 1, argv + argc));
  if (!opts) {
    std::cerr << kk::gui::usage_text();
    return 2;
  }
  if (opts->version) {
    std::cout << "karkas-gui " << KARKAS_VERSION << "\n";
    return 0;
  }
  std::optional<fs::path> root;
  if (auto r = kk::project::find_project_root(opts->project.empty() ? fs::current_path() : fs::path(opts->project))) {
    root = *r;
  } else if (!opts->project.empty()) {
    std::cerr << "karkas-gui: " << r.error().message << "\n";
    return 1;
  }
  std::string script_error;
  auto script = kk::gui::InputScript::parse(opts->script_text, &script_error);
  if (!script) {
    std::cerr << "karkas-gui: " << script_error << "\n";
    return 2;
  }
  std::string font_cfg;
  if (root) {
    if (auto cfg = kk::project::load_config(*root)) font_cfg = cfg->font;
  }
  spdlog::set_level(spdlog::level::warn);
  if (glfwInit() == 0) {
    std::cerr << "karkas-gui: cannot initialize GLFW\n";
    return 1;
  }
  GLFWwindow* window = open_window(*opts);
  if (window == nullptr) {
    std::cerr << "karkas-gui: cannot create an OpenGL 3.3 window\n";
    glfwTerminate();
    return 1;
  }
  // On Wayland the program keeps the time between frames itself: a swap that waits for the display stands still, with
  // every window of the program, while this one is on a workspace that is not shown (docs/adr/0089).
  const bool own_pace = glfwGetPlatform() == GLFW_PLATFORM_WAYLAND;
  glfwSwapInterval(own_pace ? 0 : 1);
  auto settings = init_imgui(window, *opts, font_cfg);
  kk::gui::ThemeCursors cursors;
  int code = Program(*opts, *script, window, settings, cursors, own_pace).run(root);
  kk::gui::anim::shutdown();
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  cursors.destroy();
  ImGui::DestroyContext();
  glfwDestroyWindow(window);
  glfwTerminate();
  return code;
}
