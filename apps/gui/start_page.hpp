#pragma once
// The first window of karkas-gui (docs/adr/0071): the projects opened before with their state, and the ways to
// start — a new project, a folder, notes. The settings of the interface and the reference are one click away.
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "picker.hpp"
#include "settings.hpp"

namespace kk::gui {

class StartPage {
 public:
  // `changed`: a setting was changed here (apply and save it); `wake`: draw again, from another thread.
  StartPage(GuiSettings& settings, std::function<void()> changed, std::function<void()> wake);
  ~StartPage();
  StartPage(const StartPage&) = delete;
  StartPage& operator=(const StartPage&) = delete;
  // Draws one frame over the whole window; returns the project chosen, once.
  std::optional<std::filesystem::path> draw();
  // A project is being made: something turns on the screen.
  [[nodiscard]] bool busy() const { return picker_ && picker_->busy(); }

 private:
  enum class Page { Code, Notes, Settings, Guide };
  // What a row says of a project; read on a thread of its own (a big project takes a moment).
  struct Facts {
    bool done = false;
    std::size_t blocks = 0, errors = 0, warnings = 0;
    std::string error;  // project.ksl or a card does not load
  };
  struct Shared {
    std::mutex mu;
    bool stop = false;
    std::map<std::string, Facts> facts;
  };
  struct Project {
    std::string root, name, shown;  // shown: the path with ~ for the home folder
    bool notes = false;
    std::int64_t opened = 0;
  };
  void load();  // the list, and the thread that reads the facts
  void nav(float w, float h);
  std::optional<std::filesystem::path> projects(float w);
  bool card(const char* id, int icon, const char* title, const char* key, float w, float h);
  std::optional<std::filesystem::path> row(const Project& p, float w, bool chosen);
  void forget(const std::string& root);

  GuiSettings& settings_;
  std::function<void()> changed_, wake_;
  std::vector<Project> list_;
  std::shared_ptr<Shared> shared_;
  Page page_ = Page::Code;
  std::string filter_;
  bool focus_filter_ = false;
  int at_ = -1;  // the row the arrow keys are on
  std::unique_ptr<ProjectPicker> picker_;
  bool picker_open_ = false;
};

}  // namespace kk::gui
