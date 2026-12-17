#pragma once
// The dialogs of karkas-gui that choose a folder (docs/adr/0071): open one (a project, or a folder that becomes
// one), create a project in a new folder or of code there is already. A small folder browser of its own:
// nothing of the desktop is needed.
#include <filesystem>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "kk/core/error.hpp"

namespace kk::gui {

enum class PickerMode { Open, Create, Import };  // Import: a choice of Create, blocks of the code in a folder
// The workspace the picker serves (ADR 0038): the kind a new project gets.
enum class PickerKind { Code, Notes };

class ProjectPicker {
 public:
  ProjectPicker(const std::filesystem::path& start, PickerMode mode, PickerKind kind);
  // Draws the dialog over the window; returns the chosen project root once. `open` is cleared when it is closed.
  std::optional<std::filesystem::path> draw(bool* open);
  [[nodiscard]] bool busy() const { return making_.valid(); }

 private:
  struct Entry {
    std::string name;
    bool project = false;
  };
  // What a folder without a project holds; looked at on another thread (a home folder is big).
  struct Look {
    std::filesystem::path dir;
    std::mutex mu;
    bool done = false, code = false, notes = false;
  };
  void go(const std::filesystem::path& dir);
  void browser(float footer, std::optional<std::filesystem::path>* opened);
  void look_at(const std::filesystem::path& dir);
  void create(const std::filesystem::path& target, bool notes, bool import_code);

  std::filesystem::path dir_;
  std::vector<Entry> entries_;
  int selected_ = -1;
  bool show_hidden_ = false;
  bool here_is_project_ = false;
  std::string path_, name_, error_;
  PickerMode mode_;
  PickerKind kind_;
  bool appeared_ = false;
  bool focus_name_ = true;
  std::shared_ptr<Look> look_;
  // The project being made, on another thread: reading the code of a big one takes a while.
  std::future<kk::Result<std::filesystem::path>> making_;
};

}  // namespace kk::gui
