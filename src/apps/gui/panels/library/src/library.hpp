#pragma once
// What the pages of the library share (library_panel.hpp).
#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "answer.hpp"
#include "choices.hpp"
#include "description.hpp"
#include "kk/gui/errand.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/library_account.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/gui/wrap_input.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/online.hpp"
#include "kk/shop/wanted.hpp"

namespace kk::gui {

class Library {
 public:
  Library(State& s, LibraryAccount& account, std::function<std::string()> ai_lacks, std::filesystem::path cli);
  void draw_list(const Model& m, bool update_here);
  void draw_page(const Model& m);
  void draw_update();
  void take_dropped(const Model& m);  // a row of the list let go over the schema (node_page.cpp)

 private:
  // --- what is looked for, and what was found (library.cpp) ---
  bool ready(const Model& m);  // the library was read, and what is looked for is up to date
  void look_up(const Model& m);
  void hear();  // the answer of a model, once it is there
  [[nodiscard]] std::vector<const agents::Advice*> advised() const;  // of that answer, the blocks the library here has
  void ask();
  void hand_over();  // the description to the chat of the user's AI
  void open(const std::string& node, const std::string& base = {});  // "": the block that is needed
  void search(bool update_here);
  // The library opens to whoever is signed in there; without an address there is nobody to sign in to (docs/adr/0110).
  [[nodiscard]] bool closed() { return account_.offered() && !account_.who(); }
  void way_in();                                      // what stands there until then
  void bring_first();                                 // no block comes with the program: the first look brings them (docs/adr/0116)
  void nothing_there();                               // and what is said while there are none
  void filters(const Model& m);
  void shelves();                                     // all blocks, or those somebody saved
  [[nodiscard]] bool saved(const std::string& node) const;
  void save(const std::string& node, bool on);        // kept with the settings of the window, for every project
  void news(const Model& m);
  void list(const Model& m);
  void needed_row();
  void row(const Model& m, const shop::Node& n, const shop::Hit* hit, const agents::Advice* advice);
  void mark(const std::string& node, ImVec2 a, ImVec2 b);  // saved or not: a small button on the row between these corners
  void gone_row(const std::string& node);
  bool row_button(const char* id, float height, bool chosen);  // the ground of a row
  void page(const Model& m);
  void as_it_is_there(const Model& m);  // a block the project has is shown in the variant it has there
  [[nodiscard]] std::pair<std::string, std::vector<std::string>> chosen(const Model& m) const;  // the language and the bases that are shown

  // --- the block that is needed (needed_page.cpp) ---
  void needed_page(const Model& m);
  void card(float width);
  void line(std::vector<std::string>& lines, std::size_t i, bool function, float width);
  void has_it(std::size_t i, bool function, float width);  // who gives line i, at the right end of its row
  void examples();
  void answer(const Model& m);
  void combinations(const Model& m);

  // --- a ready block (node_page.cpp) ---
  void node_page(const Model& m, const shop::Node& n);
  void title(const Model& m, const shop::Node& n);
  void variants(const Model& m, const shop::Node& n);
  void taking(const Model& m, const shop::Node& n);
  void in_project(const Model& m, const shop::Node& n);  // that it is there, in which variant, and where
  void waits(const Model& m, const shop::Node& n, const Waiting& w);
  [[nodiscard]] std::string level(const Model& m) const;  // the group whose level the schema shows; "" = the top
  void carry(const Model& m, const shop::Node& n);  // a row of the list dragged to the schema
  void look_button(const Model& m, const shop::Node& n);
  // The way of a block of one's own to the library of all: what it lacks, whose it is, the button (publishing.cpp, docs/adr/0113).
  void publishing(const shop::Node& n);
  bool ready_to_send(const shop::Node& n);
  void took(const Model& m, const std::string& page);  // what the last take asked for on this page came to
  void about(const Model& m, const shop::Node& n);
  void block(const shop::Node& n);  // drawn as a block of the schema
  void code(const Model& m, const shop::Node& n);
  void small_rows(const std::vector<const shop::Node*>& nodes);

  shop::TakeOptions how(const Model& m, const std::vector<std::string>& nodes, const std::vector<std::string>& bases) const;
  void take(const std::vector<std::string>& nodes, const shop::TakeOptions& how, const Model& m);
  [[nodiscard]] bool busy(const Model& m) const { return waiting_ != 0 && m.took.count < waiting_; }  // the worker is at the last take
  [[nodiscard]] bool may_take(const Model& m) const { return !busy(m) && (!m.shop.imported || anyway_); }
  [[nodiscard]] Languages languages_of(const std::vector<std::string>& nodes) const;
  [[nodiscard]] std::string language_of(const Model& m, const std::vector<std::string>& nodes) const;  // the one that is shown

  State& s_;
  LibraryAccount& account_;
  std::function<std::string()> ai_lacks_;

  std::shared_ptr<const shop::Catalogue> seen_;  // what is worked out below belongs to it
  Description needed_;
  ui::WrapInput words_;
  bool typing_ = false;         // in a line of the description
  std::optional<std::pair<bool, std::size_t>> next_line_;  // Enter leads to it: is it a function, the how manieth
  shop::Wanted wanted_;         // needed_, as it was looked up
  std::vector<shop::Hit> hits_;  // the best first
  shop::Choice together_;
  bool only_taken_ = false;     // only what the project has
  int shelf_ = 0;               // all, or the saved ones
  bool only_saved_ = false;     // the second

  Errand update_;               // brings what is new from the internet
  bool brought_first_ = false;  // asked for once, also when it fails
  std::uint64_t updated_ = 0;   // the update brought_ is of
  std::optional<shop::Updated> brought_;
  std::string not_updated_;     // why

  Errand errand_;
  std::uint64_t heard_ = 0;  // the errand answer_ is of
  shop::Wanted asked_;       // what it was asked
  std::optional<Answer> answer_;
  std::string no_ai_;  // somebody asked, but this keeps the AI from answering

  std::string chosen_;       // "": the page of the block that is needed
  int tab_ = 0;              // of the page of a block
  std::string language_;     // chosen by hand since the filter was
  std::vector<std::string> bases_;
  std::pair<std::string, std::optional<AsTaken>> there_of_;  // the page, and what the project has of it
  std::string language_there_;                               // the language it has there, until another one is chosen
  std::pair<std::string, std::vector<std::string>> began_;   // that, or what the page showed first
  std::string wished_;                                      // the base somebody came to the page for
  std::pair<const shop::Node*, std::string> functions_of_;  // the node and the variant functions_ are of
  std::vector<std::string> functions_;
  std::string made_with_;
  std::string file_, file_of_, file_text_;  // the code that is shown

  std::pair<const shop::Node*, std::vector<std::string>> lacks_;  // what the block it is of still lacks
  bool agreed_ = false;                       // the person may give this code away, under the MIT license
  bool handing_ = false;                      // the last thing the account was asked for was asked for here
  std::uint64_t packed_ = 0;                  // the block of the project that became one's own last, as the worker counts them

  bool anyway_ = false;                       // a person says so: into a project with imported code
  std::uint64_t waiting_ = 0;                 // for this many takes
  std::optional<State::Ask::Drop> dropped_;   // the last take is of this one
  std::optional<std::string> took_on_;        // the page the last one was asked for on, until another variant is chosen there
};

}  // namespace kk::gui
