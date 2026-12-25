#pragma once
// The settings window (ADR 0082): the program's pages or the project's, one at a time.
#include <map>
#include <string>

#include "kk/gui/project_info.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

class AiLink;
class AiPages;
class LibraryAccount;
class State;

class SettingsWindow {
 public:
  SettingsWindow(State& s, AiLink& ai, AiPages& ai_pages, LibraryAccount& account) : s_(s), ai_(ai), ai_pages_(ai_pages), account_(account) {}

  void draw(const Model* m);

 private:
  // The project's own pages (ADR 0082): what it is, and how it is built, run and tested.
  void about_page(const Model* m);
  void build_page();
  // The account at the library in the internet (docs/adr/0110, account_page.cpp).
  void account_page();
  void sign_in_rows();
  void sent_rows();
  void signature_rows();
  void end_of_account();
  void save_command(const std::string& section, const std::string& key, const std::string& value);

  State& s_;
  AiLink& ai_;
  AiPages& ai_pages_;
  LibraryAccount& account_;
  ProjectInfo project_info_;                         // read when the project window opens and after a change of karkas.toml
  std::map<std::string, std::string> project_edit_;  // the command fields while they are typed in, by key
  std::string project_msg_;                          // the last save: its error, or what was written
  bool project_msg_failed_ = false;
  std::string author_, forget_;                      // typed on the page of the account: a name to have, the name that confirms its end
};

}  // namespace kk::gui
