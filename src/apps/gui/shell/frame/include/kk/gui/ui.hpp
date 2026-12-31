#pragma once
// The window of karkas-gui (14.4), laid out like an IDE: activity bar, side bar, editor with the schema of the level and the
// opened files, inspector, bottom panel, status bar, chat, settings; plus the edit dialogs (14.6). Ui puts the parts together
// and draws a frame; what the parts share is State (docs/adr/0094).
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "kk/gui/ai_link.hpp"
#include "kk/gui/ai_pages.hpp"
#include "kk/gui/bottom_panel.hpp"
#include "kk/gui/canvas.hpp"
#include "kk/gui/chat_panel.hpp"
#include "kk/gui/design.hpp"
#include "kk/gui/dialogs.hpp"
#include "kk/gui/editor_panel.hpp"
#include "kk/gui/header.hpp"
#include "kk/gui/inspector.hpp"
#include "kk/gui/library_account.hpp"
#include "kk/gui/library_panel.hpp"
#include "kk/gui/marks.hpp"
#include "kk/gui/note_book.hpp"
#include "kk/gui/run_panel.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/settings_window.hpp"
#include "kk/gui/side_bar.hpp"
#include "kk/gui/sketch_layer.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/task_panel.hpp"
#include "kk/gui/terminal_panel.hpp"
#include "kk/gui/tiles.hpp"
#include "kk/gui/toolbar.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

class Ui {
 public:
  // `persist`: save settings changes to ~/.config/karkas/gui.json; `wake` redraws the window from another thread.
  Ui(Worker& w, GuiSettings& settings, bool persist, std::filesystem::path root, std::function<void()> wake = {}, Seen seen = {});

  // Draws one frame from the latest model; returns true while animations need frames.
  // `under_menu` draws a bar of the program there: the tabs of the projects.
  bool draw(const std::shared_ptr<const Model>& model, const std::function<void()>& under_menu = {});

  Request& request() { return s_.req; }
  [[nodiscard]] bool quit_requested() const { return s_.ask.quit; }
  // A project chosen in "Open project" (it opens in a tab of its own); empty when none.
  std::optional<std::filesystem::path> take_open_request() { return std::exchange(s_.ask.project, std::nullopt); }
  // The same for a block of this project or of the library, and for the tabs themselves (docs/adr/0111).
  std::optional<State::Ask::Another> take_seen_request() { return std::exchange(s_.ask.tab, std::nullopt); }
  State::Ask::Tab take_tab_request() { return std::exchange(s_.ask.project_tab, State::Ask::Tab::Stay); }
  bool take_library_request() { return std::exchange(s_.ask.take, false); }
  void take_from_library(const std::string& node, const std::string& variant);  // at the level that is shown

  // One of several projects of the window. It comes to the front, goes back behind another one, and goes on with its work there.
  void to_front();
  void to_back();
  void behind();  // instead of draw(), in every frame
  [[nodiscard]] bool busy() const;  // an agent, a message of the chat or the program is at work

  // What the command line asks for (headless checks).
  void open_settings(bool project) { s_.open_settings(project); }
  void open_prototype() { design_.set(true); }
  void open_chat();
  void reset_layout() { s_.ask.reset_layout = true; }

 private:
  void draw_without_model(const std::string& message);  // the project is being read, or could not be
  void show_chosen_change(const Model& m);
  void show_work(const Model& m);
  void draw_status_bar(const Model* m);
  void draw_look_bar(const Model* m);
  void draw_loading(const Area& area);
  void order_windows();  // the schema at the back, the dockspace over it, floating windows on top

  // In the order of what they need: a part gets the ones above it.
  State s_;
  AiLink ai_{s_};
  NoteBook book_{s_};
  Marks marks_{s_};
  Design design_{s_};
  Tiles tiles_{s_};
  SketchLayer layer_{s_, design_};
  Canvas canvas_{s_, book_, marks_, design_, layer_};
  Toolbar toolbar_{s_, ai_, design_, layer_, canvas_};
  ChatPanel chat_{s_, ai_, design_, tiles_};
  TaskPanel task_{s_, ai_, tiles_, find_karkas_cli()};
  RunPanel run_{s_, ai_, tiles_};
  TerminalPanel terminal_{s_};
  BottomPanel bottom_{s_, ai_, tiles_, run_, terminal_};
  Inspector inspector_{s_, book_, marks_, tiles_};
  LibraryAccount account_{s_, [this] { return ai_.cfg().shop.library; }, find_karkas_cli()};
  LibraryPanel library_{s_, account_, [this] { return ai_.status().ready ? std::string() : ai_.status().text; }, find_karkas_cli()};
  SideBar side_{s_, book_, tiles_, library_};
  EditorPanel editor_{s_, book_, canvas_, toolbar_, chat_, task_, library_};
  AiPages ai_pages_{s_, ai_};
  SettingsWindow settings_window_{s_, ai_, ai_pages_, account_};
  Dialogs dialogs_{s_, book_, marks_};
  Header header_{s_, ai_, book_, design_, tiles_, canvas_, toolbar_, run_, terminal_, editor_};

  double loading_since_ = -1;  // no model of the project yet: the cube of the logo turns
};

}  // namespace kk::gui
