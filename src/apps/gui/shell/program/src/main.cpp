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
#include <fmt/format.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h>
#include <spdlog/spdlog.h>

#include <GL/gl.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/corners.hpp"
#include "kk/gui/cursors.hpp"
#include "kk/gui/drop.hpp"
#include "kk/gui/image_decode.hpp"
#include "kk/gui/keys.hpp"
#include "kk/gui/pace.hpp"
#include "kk/gui/png.hpp"
#include "kk/gui/script.hpp"
#include "kk/gui/start_page.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/ui.hpp"
#include "kk/gui/viewports.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/project/project_files.hpp"

namespace fs = std::filesystem;

namespace kk::gui {
std::vector<std::span<const unsigned char>> app_icon_pngs();  // generated: packaging/icons (ADR 0046)
}  // namespace kk::gui

namespace {

void usage() {
  std::cerr << "usage: karkas-gui [--project <dir>] [--scope <block>] [--select <block>] [--all-levels]\n"
               "                  [--lang en|ru] [--block-scale F] [--settings] [--project-settings] [--chat] [--script \"...\"]\n"
               "                  [--drag x1,y1,x2,y2] [--layout file.ini] [--prototype]\n"
               "                  [--frames N] [--screenshot out.png] [--size WxH] [--show] [--max-seconds S]\n"
               "                  [--record out.rgb|-] [--scale F]\n"
               "                  [--version]\n";
}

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
  kk::gui::write_png(path, w, h, flipped);
}

std::atomic<bool> g_news{false};  // a worker has something to show (wake)

void wake() {
  g_news = true;
  glfwPostEmptyEvent();
}

// Something to show since the last frame: input, a new size, a window to close, a result of a worker.
bool news(GLFWwindow* window) {
  static int last_w = 0;
  static int last_h = 0;
  int w = 0;
  int h = 0;
  glfwGetFramebufferSize(window, &w, &h);
  bool any = g_news.exchange(false) || w != last_w || h != last_h || glfwWindowShouldClose(window) != 0 ||
             ImGui::GetCurrentContext()->InputEventsQueue.Size > 0;
  last_w = w;
  last_h = h;
  any = kk::gui::viewports::take_desktop_sizes() || any;
  for (const ImGuiViewport* vp : ImGui::GetPlatformIO().Viewports) any = any || vp->PlatformRequestClose || vp->PlatformRequestMove || vp->PlatformRequestResize;
  return any;
}

// The rate of the fastest display, 0 when none says it.
double display_rate() {
  int n = 0;
  GLFWmonitor** monitors = glfwGetMonitors(&n);
  int hz = 0;
  for (int i = 0; i < n; ++i) {
    if (const GLFWvidmode* mode = glfwGetVideoMode(monitors[i]); mode != nullptr) hz = std::max(hz, mode->refreshRate);
  }
  return hz;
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

}  // namespace

int main(int argc, char** argv) {
  std::string project, scope, select, screenshot, lang, layout_file;
  int win_w = 1600;
  int win_h = 950;
  float block_scale = 0;
  bool all_levels = false;
  bool open_settings = false;
  bool open_project_settings = false;
  bool open_chat = false;
  bool open_proto = false;
  std::string script_text;  // headless checks: scripted input (script.hpp)
  int frames = 0;
  bool show = false;     // the check's window shown, the scripted pointer drawn (a recorded demo)
  int max_seconds = 30;  // a check ends after this at the latest
  float forced_scale = 0;  // a check's own display scale, so its picture is the same on every screen (ADR 0074)
  std::string record;    // raw RGB frames of the script: a file, or "-" for stdout (a recorded demo)
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--project" || a == "-C") project = next();
    else if (a == "--scope") scope = next();
    else if (a == "--select") select = next();
    else if (a == "--all-levels") all_levels = true;
    else if (a == "--lang") lang = next();
    else if (a == "--block-scale") block_scale = std::strtof(next().c_str(), nullptr);
    else if (a == "--settings") open_settings = true;
    else if (a == "--project-settings") open_project_settings = true;
    else if (a == "--chat") open_chat = true;
    else if (a == "--prototype") open_proto = true;
    else if (a == "--layout") layout_file = next();
    else if (a == "--script") script_text += next() + ";";
    else if (a == "--drag") script_text += "drag " + kk::base::replace_all(next(), ",", " ") + ";";
    else if (a == "--frames") frames = std::atoi(next().c_str());
    else if (a == "--screenshot") screenshot = next();
    else if (a == "--show") show = true;
    else if (a == "--record") record = next();
    else if (a == "--scale") forced_scale = std::clamp(std::strtof(next().c_str(), nullptr), 0.0f, 4.0f);
    else if (a == "--max-seconds") max_seconds = std::max(1, std::atoi(next().c_str()));
    else if (a == "--size") {  // the window's size at the start (a narrow window in a headless check)
      auto v = next();
      auto x = v.find('x');
      if (x != std::string::npos) {
        win_w = std::max(320, std::atoi(v.substr(0, x).c_str()));
        win_h = std::max(240, std::atoi(v.substr(x + 1).c_str()));
      }
    }
    else if (a == "--version") {
      std::cout << "karkas-gui " << KARKAS_VERSION << "\n";
      return 0;
    } else {
      usage();
      return 2;
    }
  }
  std::optional<fs::path> root;
  if (auto r = kk::project::find_project_root(project.empty() ? fs::current_path() : fs::path(project))) {
    root = *r;
  } else if (!project.empty()) {
    std::cerr << "karkas-gui: " << r.error().message << "\n";
    return 1;
  }
  std::string script_error;
  auto script = kk::gui::InputScript::parse(script_text, &script_error);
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
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
  glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
  if (frames > 0 && !show) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
  // The windows of the tiles sent out (ADR 0032) carry the same application id: one group in
  // the task bar, and window rules of the desktop can name them ("karkas").
  glfwWindowHintString(GLFW_WAYLAND_APP_ID, "karkas");
  glfwWindowHintString(GLFW_X11_CLASS_NAME, "karkas");
  glfwWindowHintString(GLFW_X11_INSTANCE_NAME, "karkas");
  GLFWwindow* window = glfwCreateWindow(win_w, win_h, "Karkas", nullptr, nullptr);
  if (window == nullptr) {
    std::cerr << "karkas-gui: cannot create an OpenGL 3.3 window\n";
    glfwTerminate();
    return 1;
  }
  glfwMakeContextCurrent(window);
  set_window_icon(window);
  // Files dropped on the window: images and files for the note being edited (ADR 0041).
  glfwSetDropCallback(window, [](GLFWwindow*, int count, const char** paths) {
    kk::gui::push_dropped(std::vector<std::string>(paths, paths + count));
  });
  // On Wayland the program keeps the time between frames itself: a swap that waits for the display stands still, with
  // every window of the program, while this one is on a workspace that is not shown (docs/adr/0089).
  const bool own_pace = glfwGetPlatform() == GLFW_PLATFORM_WAYLAND;
  glfwSwapInterval(own_pace ? 0 : 1);
  kk::gui::FramePace pace(own_pace ? display_rate() : 0);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  // Tiles over the schema (ui_shell.cpp, ADR 0021, 0032): docking, windows of the desktop.
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  io.ConfigWindowsResizeFromEdges = true;
  io.ConfigWindowsMoveFromTitleBarOnly = true;  // a drag inside a window selects text or pans, never moves it
  io.IniFilename = nullptr;  // the dock layout is kept in ~/.config/karkas/gui_layout.ini (below)
  float xs = 1.0f;
  float ys = 1.0f;
  glfwGetWindowContentScale(window, &xs, &ys);
  float scale = std::max(1.0f, forced_scale > 0 ? forced_scale : xs);
  // IDE look (theme.hpp): dark theme, UI/heading/monospace fonts with Cyrillic, icon glyphs.
  kk::gui::theme::apply(scale);
  kk::gui::theme::load_fonts(scale, font_cfg);
  // Settings (~/.config/karkas/gui.json). Command-line values override them for this run
  // only; headless runs (--frames) never write the file.
  auto settings = kk::gui::load_settings();
  bool persist = frames == 0;
  if (!lang.empty()) settings.lang = kk::gui::lang_from_code(lang);
  if (block_scale > 0) settings.block_scale = std::clamp(block_scale, kk::gui::kMinBlockScale, kk::gui::kMaxBlockScale);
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
  // The dock layout of the tiles from the last run; headless checks always start from the
  // default layout and never write it.
  // --layout FILE: this file instead (also in headless checks, which otherwise use neither).
  fs::path layout = !layout_file.empty() ? fs::path(layout_file) : persist ? kk::gui::layout_path() : fs::path();
  if (!layout.empty()) {
    if (auto ini = kk::base::read_file(layout)) {
      auto clean = kk::gui::clean_layout_ini(*ini);
      ImGui::LoadIniSettingsFromMemory(clean.data(), clean.size());
    }
  }
  auto save_layout = [&](bool now) {
    if (!io.WantSaveIniSettings && !now) return;
    io.WantSaveIniSettings = false;
    if (layout.empty()) return;
    std::size_t n = 0;
    const char* text = ImGui::SaveIniSettingsToMemory(&n);
    (void)kk::base::write_file(layout, kk::gui::clean_layout_ini(std::string_view(text, n)));
  };
  // Mouse cursors of the desktop's theme (cursors.hpp): the GLFW ones are the old X11 set when
  // the cursor library cannot resolve the theme (its hand points to the upper right).
  struct ThemeCursors {
    GLFWcursor* c[ImGuiMouseCursor_COUNT] = {};
    ImGuiMouseCursor last = -2;
    int windows = 1;
    bool any = false;
  } cursors;
  {
    int size = 24;
    if (const char* s = std::getenv("XCURSOR_SIZE"); s != nullptr && std::atoi(s) > 0) size = std::clamp(std::atoi(s), 8, 256);
    auto make = [&](ImGuiMouseCursor i, std::vector<std::string> names, int standard) {
      if (auto img = kk::gui::load_theme_cursor(names, size)) {
        GLFWimage gi{img->width, img->height, img->rgba.data()};
        cursors.c[i] = glfwCreateCursor(&gi, img->xhot, img->yhot);
        cursors.any = cursors.any || cursors.c[i] != nullptr;
      }
      if (cursors.c[i] == nullptr && standard != 0) cursors.c[i] = glfwCreateStandardCursor(standard);
    };
    make(ImGuiMouseCursor_Arrow, {"default", "left_ptr", "arrow"}, GLFW_ARROW_CURSOR);
    make(ImGuiMouseCursor_TextInput, {"text", "xterm", "ibeam"}, GLFW_IBEAM_CURSOR);
    make(ImGuiMouseCursor_ResizeAll, {"all-scroll", "move", "fleur", "size_all"}, GLFW_RESIZE_ALL_CURSOR);
    make(ImGuiMouseCursor_ResizeNS, {"ns-resize", "row-resize", "sb_v_double_arrow", "size_ver", "v_double_arrow"}, GLFW_RESIZE_NS_CURSOR);
    make(ImGuiMouseCursor_ResizeEW, {"ew-resize", "col-resize", "sb_h_double_arrow", "size_hor", "h_double_arrow"}, GLFW_RESIZE_EW_CURSOR);
    make(ImGuiMouseCursor_ResizeNESW, {"nesw-resize", "fd_double_arrow", "size_bdiag"}, GLFW_RESIZE_NESW_CURSOR);
    make(ImGuiMouseCursor_ResizeNWSE, {"nwse-resize", "bd_double_arrow", "size_fdiag"}, GLFW_RESIZE_NWSE_CURSOR);
    make(ImGuiMouseCursor_Hand, {"pointer", "hand2", "pointing_hand", "hand1", "hand"}, GLFW_POINTING_HAND_CURSOR);
    make(ImGuiMouseCursor_Wait, {"wait", "watch"}, 0);
    make(ImGuiMouseCursor_Progress, {"progress", "left_ptr_watch", "half-busy"}, 0);
    // Over a button that is off: the arrow with a small sign at its side. The theme's "not-allowed" is a disc with
    // its middle at the mouse: it covers the whole icon of a tool, and the arrow is gone.
    make(ImGuiMouseCursor_NotAllowed, {"no-drop", "not-allowed", "crossed_circle", "forbidden"}, GLFW_NOT_ALLOWED_CURSOR);
    // The theme's cursors replace the backend's (which would set its own every frame).
    if (cursors.any) io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
  }
  auto apply_cursor = [&] {
    if (!cursors.any) return;
    ImGuiMouseCursor cur = ImGui::GetMouseCursor();
    if (io.MouseDrawCursor || cur == ImGuiMouseCursor_None) {
      if (cursors.last != -1) glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_HIDDEN);
      cursors.last = -1;
      return;
    }
    int windows = ImGui::GetPlatformIO().Viewports.Size;
    if (cur == cursors.last && windows == cursors.windows) return;
    if (cursors.last == -1) glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    GLFWcursor* c = cur >= 0 && cur < ImGuiMouseCursor_COUNT ? cursors.c[cur] : nullptr;
    // Every window of the desktop (the tiles sent out) shows the same cursor.
    kk::gui::viewports::set_cursor_everywhere(c != nullptr ? c : cursors.c[ImGuiMouseCursor_Arrow]);
    glfwSetCursor(window, c != nullptr ? c : cursors.c[ImGuiMouseCursor_Arrow]);
    cursors.last = cur;
    cursors.windows = windows;
  };

  // Redraw on events only (14.8): near 0% CPU while idle; ~30 fps while agents work (pulsing blocks), the
  // display's rate while something moves (anim.hpp, ADR 0071). One extra frame after every event lets ImGui settle hovers/popups.
  int settle = 3;
  std::FILE* rec = nullptr;
  if (!record.empty()) rec = record == "-" ? stdout : std::fopen(record.c_str(), "wb");
  double shown_at = 0;      // when the last frame went out
  double lively_until = 0;  // own_pace: frames go on for a moment after news
  auto wait = [&](bool animate) {
    if (rec != nullptr) {
      glfwPollEvents();  // frame by frame, as fast as they are drawn: the clock is the frame count
    } else if (frames > 0) {
      glfwWaitEventsTimeout(0.05);
    } else if (kk::gui::anim::running()) {
      // Something moves: the next frame at the display's rate, which the swap or show_frame keeps.
      if (own_pace) glfwPollEvents();
      else glfwWaitEventsTimeout(0.004);
      settle = 2;
    } else if (animate) {
      glfwWaitEventsTimeout(0.033);
    } else if (settle > 0) {
      --settle;
      glfwPollEvents();
    } else if (own_pace) {
      for (bool draw = false; !draw;) {
        // For a moment after news a tooltip may come up with its delay; a text field has a caret that blinks.
        const double from = glfwGetTime();
        const double most = from < lively_until ? 0.033 : io.WantTextInput ? 0.2 : 0;
        if (most > 0) glfwWaitEventsTimeout(most);
        else glfwWaitEvents();
        const double now = glfwGetTime();
        const bool fresh = news(window);
        if (fresh) lively_until = now + 0.7;
        draw = kk::gui::worth_a_frame(fresh, now - shown_at);
        settle = draw ? 2 : 0;
        draw = draw || (most > 0 && now - from >= most * 0.9);
      }
    } else {
      glfwWaitEvents();
      settle = 2;
    }
  };

  auto show_frame = [&] {
    glfwSwapBuffers(window);
    if (!own_pace || frames > 0) return;
    if (const double s = pace.after_frame(glfwGetTime()); s > 0) std::this_thread::sleep_for(std::chrono::duration<double>(s));
    shown_at = glfwGetTime();
  };

  // A recorded demo: the scripted mouse has no cursor of the system, so an arrow where it is.
  auto draw_pointer = [&] {
    if ((!show && rec == nullptr) || frames <= 0) return;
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
  };
  // ... and every frame as raw RGB, from the top row down.
  auto record_frame = [&] {
    if (rec == nullptr || frames <= 0) return;
    int fw = 0;
    int fh = 0;
    glfwGetFramebufferSize(window, &fw, &fh);
    std::vector<std::uint8_t> px(static_cast<std::size_t>(fw) * static_cast<std::size_t>(fh) * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, fw, fh, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    const auto row = static_cast<std::size_t>(fw) * 3;
    for (int y = fh - 1; y >= 0; --y) std::fwrite(px.data() + static_cast<std::size_t>(y) * row, 1, row, rec);
  };

  bool quit = false;
  bool first_project = true;  // command-line --scope/--select/... apply to the first project only
  while (!quit && glfwWindowShouldClose(window) == 0) {
    if (!root) {
      // No project yet: the start page over the whole window (ADR 0071).
      glfwSetWindowTitle(window, "Karkas");
      kk::gui::StartPage start(
          settings,
          [&] {
            kk::gui::set_lang(settings.lang);
            io.FontGlobalScale = settings.ui_scale;
            if (persist) kk::gui::save_settings(settings);
          },
          wake);
      int picker_frames = 0;
      while (!root && glfwWindowShouldClose(window) == 0) {
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        if (rec != nullptr) io.DeltaTime = 1.0f / 25.0f;
        kk::gui::viewports::before_new_frame();
        const bool playing = frames > 0 && picker_frames >= frames;
        if (playing) script->step(io);
        ImGui::NewFrame();
        kk::gui::anim::begin_frame(settings.animations);
        kk::gui::theme::begin_frame();
        kk::gui::viewports::keep_floating_inside();
        kk::gui::corners::begin_frame(!kk::gui::viewports::enabled() || kk::gui::viewports::virtual_positions());
        if (auto chosen = start.draw()) root = *chosen;
        draw_pointer();
        kk::gui::keys::end_frame();
        render(window);
        if (playing) record_frame();
        kk::gui::viewports::render_other_windows(window);
        apply_cursor();
        // Headless check of the welcome screen: capture once the script is done.
        if (frames > 0 && ++picker_frames >= frames && script->done() && !root) {
          if (!screenshot.empty()) screenshot_to(window, screenshot);
          quit = true;
          break;
        }
        show_frame();
        wait(start.busy());
      }
      continue;
    }
    auto cfg = kk::project::load_config(*root);
    if (!cfg) {
      std::cerr << "karkas-gui: " << cfg.error().str() << "\n";
      if (frames > 0) return 1;
      root.reset();
      continue;
    }
    kk::gui::add_recent(settings, *root);
    if (persist) kk::gui::save_settings(settings);
    glfwSetWindowTitle(window, ("Karkas — " + root->filename().string()).c_str());
    std::optional<fs::path> next_project;
    {
      kk::gui::Worker worker(*root, *cfg, wake);
      kk::gui::Ui ui(worker, settings, persist, *root, wake);
      if (std::exchange(settings.layout, kk::gui::kLayoutVersion) < kk::gui::kLayoutVersion && layout_file.empty()) {
        settings.side_frac = std::max(settings.side_frac, 0.17f);
        ui.reset_layout();
        if (persist) kk::gui::save_settings(settings);
      }
      if (first_project) {
        if (open_settings) ui.open_settings(false);
        if (open_project_settings) ui.open_settings(true);
        if (open_chat) ui.open_chat();
        ui.request().scope = scope == "root" ? "" : scope;
        // Nothing selected: the block of the level shown (the project at the top).
        ui.request().selected = select.empty() ? ui.request().scope : select;
        ui.request().all_levels = all_levels;
        if (open_proto) ui.open_prototype();
      }
      int frame = 0;
      int ready_since = -1;
      int phase = 0;  // headless: 0 wait for the level, 1 run the script, 2 let the model follow, 3 done
      int settle_frames = 0;
      auto start = std::chrono::steady_clock::now();
      // KARKAS_GUI_PROFILE=1: CPU time of a frame (UI + render submit), every 60 frames.
      const bool profile = std::getenv("KARKAS_GUI_PROFILE") != nullptr;
      double prof_sum = 0;
      double prof_max = 0;
      double prof_draw = 0;
      int prof_n = 0;
      while (glfwWindowShouldClose(window) == 0) {
        auto model = worker.model();
        auto t0 = std::chrono::steady_clock::now();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        if (rec != nullptr) io.DeltaTime = 1.0f / 25.0f;  // a recorded frame is 1/25 s of the video
        kk::gui::viewports::before_new_frame();
        if (phase == 1) script->step(io);
        ImGui::NewFrame();
        kk::gui::anim::begin_frame(settings.animations);
        kk::gui::theme::begin_frame();
        kk::gui::viewports::keep_floating_inside();
        kk::gui::corners::begin_frame(!kk::gui::viewports::enabled() || kk::gui::viewports::virtual_positions());
        ui.request().char_w = ImGui::CalcTextSize("abcdefghijklmnopqrstuvwxyz").x / 26.0f;
        ui.request().line_h = ImGui::GetTextLineHeightWithSpacing();
        bool animate = ui.draw(model);
        draw_pointer();
        double draw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (ui.quit_requested()) glfwSetWindowShouldClose(window, GLFW_TRUE);
        worker.set_request(ui.request());
        kk::gui::keys::end_frame();
        render(window);
        if (phase == 1 || phase == 2) record_frame();  // the script and the model following it
        kk::gui::viewports::render_other_windows(window);
        apply_cursor();
        save_layout(false);
        if (profile) {
          double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
          prof_sum += ms;
          prof_max = std::max(prof_max, ms);
          prof_draw += draw_ms;
          if (++prof_n == 60) {
            std::cerr << "karkas-gui: frame cpu avg " << prof_sum / prof_n << " ms (ui " << prof_draw / prof_n << " ms), max " << prof_max
                      << " ms\n";
            prof_sum = prof_max = prof_draw = 0;
            prof_n = 0;
          }
        }
        ++frame;
        if (auto req = ui.take_open_request(); req && *req != *root) {
          next_project = *req;
          break;
        }
        if (frames > 0) {
          // Headless check: the model of the requested level has been on screen for a few
          // frames (positions applied, then "fit to view"), then the script, then capture.
          bool have = model && model->snap && model->req.scope == ui.request().scope;
          if (!have) ready_since = -1;
          else if (ready_since < 0) ready_since = frame;
          bool ready = have && frame - ready_since >= 6;
          if (phase == 0 && ready && frame >= frames) phase = script->empty() ? 3 : 1;
          if (phase == 1 && script->done()) phase = 2;
          if (phase == 2) {
            bool synced = model && model->req == ui.request();
            settle_frames = synced ? settle_frames + 1 : 0;
            if (settle_frames >= 8) phase = 3;
          }
          if (phase == 3 || std::chrono::steady_clock::now() - start > std::chrono::seconds(max_seconds)) {
            if (!screenshot.empty()) screenshot_to(window, screenshot);
            save_layout(true);
            // Headless check of the tiles (ADR 0032): the windows of the desktop and the tiles docked.
            if (std::getenv("KARKAS_GUI_LIST_WINDOWS") != nullptr) {
              int n = 0;
              for (ImGuiViewport* v : ImGui::GetPlatformIO().Viewports) {
                auto* vp = static_cast<ImGuiViewportP*>(v);
                // The picture of each other window too (its last frame drawn again): <screenshot>-wN.png.
                if (auto* gw = static_cast<GLFWwindow*>(vp->PlatformHandle); !screenshot.empty() && gw != nullptr && gw != window && vp->DrawData != nullptr) {
                  glfwMakeContextCurrent(gw);
                  int fw = 0;
                  int fh = 0;
                  glfwGetFramebufferSize(gw, &fw, &fh);
                  glViewport(0, 0, fw, fh);
                  glClearColor(0, 0, 0, 1);
                  glClear(GL_COLOR_BUFFER_BIT);
                  ImGui_ImplOpenGL3_RenderDrawData(vp->DrawData);
                  screenshot_to(gw, fmt::format("{}-w{}.png", screenshot, ++n));
                  glfwMakeContextCurrent(window);
                }
                std::cerr << "window " << (vp->Window != nullptr ? vp->Window->Name : "(main)") << " at " << vp->Pos.x << "," << vp->Pos.y
                          << " size " << vp->Size.x << "x" << vp->Size.y << ((vp->Flags & ImGuiViewportFlags_NoDecoration) ? "" : " decorated")
                          << "\n";
              }
              for (ImGuiWindow* w : GImGui->Windows) {
                if (w->WasActive && w->DockIsActive && w->DockNode != nullptr) std::cerr << "docked " << w->Name << " in " << w->DockNode->ID << "\n";
              }
            }
            quit = true;
            break;
          }
        }
        show_frame();
        wait(animate);
      }
    }
    first_project = false;
    if (rec != nullptr && rec != stdout) {
      std::fclose(rec);
      rec = nullptr;
    }
    if (next_project) {
      root = *next_project;
      if (root->empty()) root.reset();  // the start page
    } else {
      quit = true;
    }
  }
  if (frames == 0) save_layout(true);  // changes of the last seconds (ImGui saves a few seconds after a change)
  kk::gui::anim::shutdown();
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  for (auto* c : cursors.c) {
    if (c != nullptr) glfwDestroyCursor(c);
  }
  ImGui::DestroyContext();
  glfwDestroyWindow(window);
  glfwTerminate();
  return 0;
}
