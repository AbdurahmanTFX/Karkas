#pragma once
// What a headless check and a recorded demo add to the window (ADR 0074): the picture of a frame, the frames as raw
// video, the pointer of the script drawn, and when a check is done.
#include <GLFW/glfw3.h>
#include <imgui.h>

#include <chrono>
#include <cstdio>
#include <string>

namespace kk::gui {

// The picture of the window's last frame as PNG.
void screenshot_to(GLFWwindow* window, const std::string& path);

// A recorded demo: every frame of the script as raw RGB, from the top row down, to a file or "-" (stdout).
class Recorder {
 public:
  Recorder(const std::string& target, bool show, int frames);
  ~Recorder() { close(); }
  Recorder(const Recorder&) = delete;
  Recorder& operator=(const Recorder&) = delete;

  [[nodiscard]] bool on() const { return out_ != nullptr; }
  // The scripted mouse has no cursor of the system: an arrow where it is (a shown check or a recording).
  void draw_pointer(const ImGuiIO& io) const;
  // The frame just rendered, when recording.
  void frame(GLFWwindow* window);
  // The file is closed; stdout stays open.
  void close();

 private:
  std::FILE* out_ = nullptr;
  const bool show_;
  const int frames_;
};

// A headless check of a project: the model of the requested level has been on screen for a few frames (positions applied,
// then "fit to view"), then the script runs, then the model follows it, then the picture.
class HeadlessCheck {
 public:
  HeadlessCheck(int frames, int max_seconds, bool has_script)
      : frames_(frames), max_seconds_(max_seconds), has_script_(has_script), start_(std::chrono::steady_clock::now()) {}

  [[nodiscard]] bool scripting() const { return phase_ == 1; }
  [[nodiscard]] bool recording() const { return phase_ == 1 || phase_ == 2; }
  // After frame `frame`: `have` the model of the level asked for is there, `synced` it answers the last request,
  // `script_done` the script ran out. True when the check is done (or out of time).
  bool step(int frame, bool have, bool synced, bool script_done);

 private:
  const int frames_;
  const int max_seconds_;
  const bool has_script_;
  const std::chrono::steady_clock::time_point start_;
  int ready_since_ = -1;
  int phase_ = 0;  // 0 wait for the level, 1 run the script, 2 let the model follow, 3 done
  int settle_frames_ = 0;
};

// Headless check of the tiles (ADR 0032), KARKAS_GUI_LIST_WINDOWS: the windows of the desktop and the tiles docked on
// stderr, and the picture of each other window (<screenshot>-wN.png).
void list_windows(GLFWwindow* main_window, const std::string& screenshot);

}  // namespace kk::gui
