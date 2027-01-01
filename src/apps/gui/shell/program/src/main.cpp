// karkas-gui (14): Dear ImGui (docking) + GLFW + OpenGL 3.3 + imgui-node-editor.
//   karkas-gui [--project <dir>] [--beside <dir>]... [--scope <block>] [--select <block>] [--all-levels]
//              [--lang en|ru] [--block-scale F] [--settings] [--project-settings] [--chat] [--script "..."] [--drag x1,y1,x2,y2]
//              [--frames N --screenshot out.png] [--size WxH] [--scale F]   (headless checks; --scale: the display's
//                scale, so the picture is the same on every screen)
//              [--show] [--max-seconds S] [--record out.rgb|-]   (a demo: the window shown, the scripted
//                pointer drawn; --record writes every frame of the script as raw RGB, the clock of the
//                interface going 1/25 s per frame, for ffmpeg -f rawvideo -r 25)
// Without a project (started outside one) the window opens the tabs it had, and the start page when it had none (docs/adr/0111).
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <spdlog/spdlog.h>

#include <GL/gl.h>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "frame_clock.hpp"
#include "headless.hpp"
#include "kk/base/paths.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/aside.hpp"
#include "kk/gui/corners.hpp"
#include "kk/gui/drop.hpp"
#include "kk/gui/image_decode.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/keys.hpp"
#include "kk/gui/project_tabs.hpp"
#include "kk/gui/script.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/start_page.hpp"
#include "kk/gui/state.hpp"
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
// The main window and the tiles that are windows of their own.
void hide_windows(GLFWwindow* main) {
  for (const auto* vp : ImGui::GetPlatformIO().Viewports) {
    if (auto* w = static_cast<GLFWwindow*>(vp->PlatformHandle); w != nullptr && w != main) glfwHideWindow(w);
  }
  glfwHideWindow(main);
}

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

  // The exit code. `root`: the project the program was started for.
  int run(const std::optional<fs::path>& root) {
    layout_.load();
    cursors_.load(io_);
    if (persist_) {
      for (const auto& r : settings_.open_projects) {
        if (kk::gui::is_project_dir(r)) add(r);
      }
    }
    for (const auto& r : o_.beside) add(r);
    shown_ = open_.size();
    if (root) shown_ = add(*root);
    else if (persist_ && !settings_.open_project.empty() && kk::gui::is_project_dir(settings_.open_project)) shown_ = add(settings_.open_project);
    while (!quit_ && glfwWindowShouldClose(window_) == 0) {
      if (shown_ >= open_.size()) {
        start_page();
        continue;
      }
      if (!wake_up(open_[shown_])) {
        if (o_.frames > 0) return 1;
        close(shown_);
        shown_ = open_.size();
        continue;
      }
      project(open_[shown_]);
      recorder_.close();
      if (!recorder_.on()) clock_.stop_recording();
    }
    if (o_.frames == 0) layout_.save(io_, true);  // changes of the last seconds (ImGui saves a few seconds after a change)
    return 0;
  }

 private:
  // A tab (docs/adr/0111). It sleeps until it is shown for the first time: then its project is read.
  struct Opened {
    fs::path root;
    kk::gui::Seen seen;
    std::string from;  // the tab it was opened in
    std::unique_ptr<kk::gui::Worker> worker;
    std::unique_ptr<kk::gui::Ui> ui;  // needs the worker

    [[nodiscard]] std::string id() const { return root.string() + "#" + seen.block + "#" + seen.library; }
  };

  // The tab of a project: the one that is there already, or a new one at the end.
  std::size_t add(const fs::path& root, const kk::gui::Seen& seen = {}, const std::string& from = {}) {
    std::error_code ec;
    auto real = fs::weakly_canonical(root, ec);
    if (ec) real = root;
    const auto it = std::ranges::find_if(open_, [&](const Opened& o) { return o.root == real && o.seen == seen; });
    if (it != open_.end()) return static_cast<std::size_t>(it - open_.begin());
    return kk::gui::put_tab(open_, Opened{.root = real, .seen = seen, .from = from, .worker = nullptr, .ui = nullptr}, from);
  }

  void close(std::size_t at) {
    open_[at].ui.reset();  // it uses the worker, so it goes first
    open_[at].worker.reset();
    open_.erase(open_.begin() + static_cast<std::ptrdiff_t>(at));
    // The one beside it comes to the front; the start page stays the start page.
    if (shown_ > at || (shown_ == at && shown_ == open_.size() && shown_ > 0)) --shown_;
    remember();
  }

  // For the next start of the program.
  void remember() {
    if (!persist_) return;
    auto was = std::pair(settings_.open_projects, settings_.open_project);
    settings_.open_projects.clear();
    for (const auto& o : open_) {
      if (o.seen.whole()) settings_.open_projects.push_back(o.root.string());
    }
    settings_.open_project = shown_ < open_.size() && open_[shown_].seen.whole() ? open_[shown_].root.string() : "";
    if (was != std::pair(settings_.open_projects, settings_.open_project)) kk::gui::save_settings(settings_);
  }

  // The project of a tab is read and gets its window. False when it cannot be.
  bool wake_up(Opened& o) {
    if (o.ui) return true;
    const auto cfg = kk::project::load_config(o.root);
    if (!cfg) {
      std::cerr << "karkas-gui: " << cfg.error().str() << "\n";
      return false;
    }
    if (o.seen.whole()) kk::gui::add_recent(settings_, o.root);
    if (persist_) kk::gui::save_settings(settings_);
    o.worker = std::make_unique<kk::gui::Worker>(o.root, *cfg, kk::gui::wake);
    o.ui = std::make_unique<kk::gui::Ui>(*o.worker, settings_, persist_, o.root, kk::gui::wake, o.seen);
    if (std::exchange(settings_.layout, kk::gui::kLayoutVersion) < kk::gui::kLayoutVersion && o_.layout_file.empty()) {
      settings_.side_frac = std::max(settings_.side_frac, 0.17f);
      o.ui->reset_layout();
      if (persist_) kk::gui::save_settings(settings_);
    }
    if (std::exchange(first_project_, false)) apply_command_line(*o.ui);
    return true;
  }

  static std::string name_of(const Opened& o) { return !o.seen.library.empty() ? o.seen.library : !o.seen.block.empty() ? o.seen.block : o.root.filename().string(); }

  // The strip of tabs and what was asked for there. True: another tab than the one that is drawn has to be shown.
  bool tabs() {
    std::vector<kk::gui::ProjectTab> all;
    for (const auto& o : open_) {
      const auto what = !o.seen.library.empty() ? kk::gui::Icon::Library : !o.seen.block.empty() ? kk::gui::Icon::Cube : kk::gui::Icon::Folder;
      all.push_back({.id = o.id(), .name = name_of(o), .tip = o.root.string(), .icon = what, .busy = o.ui && o.ui->busy()});
    }
    const auto act = strip_.draw(all, shown_);
    if (!act) return false;
    const auto before = shown_;
    if (act->kind == kk::gui::TabAct::Show) shown_ = act->at;
    if (act->kind == kk::gui::TabAct::Another) shown_ = open_.size();
    if (act->kind == kk::gui::TabAct::Close) to_close_ = act->at;  // after the frame that still draws it
    return shown_ != before || to_close_.has_value();
  }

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

  // The start page over the whole window (ADR 0071), until a project is chosen or a tab.
  void start_page() {
    glfwSetWindowTitle(window_, "Karkas");
    remember();
    kk::gui::set_notes_kinds(false);
    kk::gui::StartPage start(
        settings_,
        [&] {
          kk::gui::set_lang(settings_.lang);
          io_.FontGlobalScale = settings_.ui_scale;
          if (persist_) kk::gui::save_settings(settings_);
        },
        kk::gui::wake);
    int picker_frames = 0;
    bool leave = false;
    while (!leave && glfwWindowShouldClose(window_) == 0) {
      const bool playing = o_.frames > 0 && picker_frames >= o_.frames;
      begin_frame(playing);
      leave = tabs();
      for (auto& o : open_) {
        if (o.ui) o.ui->behind();
      }
      if (auto chosen = start.draw(); chosen && !leave) {
        shown_ = add(*chosen);
        leave = true;
      }
      recorder_.draw_pointer(io_);
      end_frame(playing);
      close_asked();
      // Headless check of the welcome screen: capture once the script is done.
      if (o_.frames > 0 && ++picker_frames >= o_.frames && script_.done() && !leave) {
        if (!o_.screenshot.empty()) kk::gui::screenshot_to(window_, o_.screenshot);
        quit_ = true;
        break;
      }
      clock_.show();
      clock_.wait(start.busy());
    }
  }

  void close_asked() {
    if (const auto at = std::exchange(to_close_, std::nullopt)) close(*at);
  }

  // What the project in front asked the window for. True when another tab is shown now.
  bool asks(const Opened& o) {
    const auto id = o.id(), from = o.from;  // the vector of the tabs may grow
    const auto seen = o.seen;
    kk::gui::Ui& ui = *o.ui;
    const auto mine = shown_;
    const std::size_t n = open_.size();
    using Tab = kk::gui::State::Ask::Tab;
    switch (ui.take_tab_request()) {
      case Tab::Stay: break;
      case Tab::Next: shown_ = (shown_ + 1) % n; break;
      case Tab::Previous: shown_ = (shown_ + n - 1) % n; break;
      case Tab::Close: strip_.close(id); break;
    }
    if (auto root = ui.take_open_request()) shown_ = root->empty() ? n : add(*root);
    const bool take = ui.take_library_request();
    if (const auto other = ui.take_seen_request()) {
      shown_ = add(other->root, other->seen, id);
    } else if (take) {  // into the project it was looked at from, or the first one that is open
      auto to = std::ranges::find(open_, from, &Opened::id);
      if (to == open_.end()) to = std::ranges::find_if(open_, [](const Opened& x) { return x.seen.library.empty() && x.ui; });
      if (to != open_.end() && to->ui) {
        to->ui->take_from_library(seen.library, seen.variant);
        shown_ = static_cast<std::size_t>(to - open_.begin());
      }
    }
    return shown_ != mine;
  }

  // The project of a tab, until another one is shown or the program ends.
  void project(const Opened& tab) {
    const auto id = tab.id();  // the vector of the tabs may grow
    const auto me = [&]() -> Opened& { return *std::ranges::find(open_, id, &Opened::id); };
    kk::gui::Worker& worker = *tab.worker;
    kk::gui::Ui& ui = *tab.ui;
    glfwSetWindowTitle(window_, ("Karkas — " + name_of(tab)).c_str());
    remember();
    ui.to_front();
    int frame = 0;
    kk::gui::HeadlessCheck check(o_.frames, o_.max_seconds, !script_.empty() && !script_.done());
    const bool profile = std::getenv("KARKAS_GUI_PROFILE") != nullptr;
    FrameProfile prof;
    while (glfwWindowShouldClose(window_) == 0) {
      auto model = worker.model();
      auto t0 = std::chrono::steady_clock::now();
      begin_frame(check.scripting());
      const ImVec2 letter = kk::gui::theme::schema_letter();
      ui.request().char_w = letter.x;
      ui.request().line_h = letter.y;
      bool leave = false;
      for (auto& o : open_) {
        if (o.ui && o.ui.get() != &ui) o.ui->behind();
      }
      bool animate = ui.draw(model, [&] { leave = tabs(); });
      recorder_.draw_pointer(io_);
      double draw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      if (ui.quit_requested()) glfwSetWindowShouldClose(window_, GLFW_TRUE);
      worker.set_request(ui.request());
      end_frame(check.recording());  // the script and the model following it
      layout_.save(io_, false);
      if (profile) prof.add(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), draw_ms);
      ++frame;
      if (!to_close_) leave = asks(me()) || leave;
      if (to_close_) {
        const bool mine = open_[*to_close_].id() == id;
        if (mine) ui.to_back();
        close_asked();
        if (mine) return;
      }
      if (leave && open_.size() > 0 && (shown_ >= open_.size() || open_[shown_].id() != id)) {
        ui.to_back();
        return;
      }
      if (o_.frames > 0) {
        const bool have = model && model->snap && model->req.scope == ui.request().scope;
        const bool synced = model && model->req == ui.request();
        if (check.step(frame, have, synced, script_.done())) {
          if (!o_.screenshot.empty()) kk::gui::screenshot_to(window_, o_.screenshot);
          layout_.save(io_, true);
          if (std::getenv("KARKAS_GUI_LIST_WINDOWS") != nullptr) kk::gui::list_windows(window_, o_.screenshot);
          quit_ = true;
          return;
        }
      }
      clock_.show();
      clock_.wait(animate);
    }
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
  bool first_project_ = true;  // the command line's --scope, --select, ... are for the first project only
  std::vector<Opened> open_;
  std::size_t shown_ = 0;  // open_.size() = the start page
  std::optional<std::size_t> to_close_;
  kk::gui::ProjectTabs strip_;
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
  int code = 0;
  {
    Program program(*opts, *script, window, settings, cursors, own_pace);
    code = program.run(root);
    hide_windows(window);  // the tabs, and what still works beside them, need a moment to end
  }
  if (!kk::gui::program_aside().finish(std::chrono::seconds(3))) {  // it only reads; a client that was asked to end has two of them before it is made to
    std::cout.flush();
    std::_Exit(code);  // nothing is taken away from under it, and the program does not stay
  }
  kk::gui::anim::shutdown();
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  cursors.destroy();
  ImGui::DestroyContext();
  glfwDestroyWindow(window);
  glfwTerminate();
  return code;
}
