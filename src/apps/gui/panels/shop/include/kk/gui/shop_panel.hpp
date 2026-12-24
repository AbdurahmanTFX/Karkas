#pragma once
// The page of the shop (docs/adr/0096): ready blocks by group or by words, what each of them guarantees, and the smallest choices that
// give what was ticked. What is taken here is a change of the schema; the page of the changes shows it, and it waits for its approval.
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "kk/gui/worker.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/lattice.hpp"

namespace kk::gui {

class State;

class ShopPanel {
 public:
  explicit ShopPanel(State& s) : s_(s) {}
  void draw(const Model& m);  // in the window that is open; Request::shop has to be set

 private:
  void read_anew(const Model& m);
  void show_the_change(const Model& m);  // the one a button here asked for
  void needed(const Model& m, const shop::Catalogue& c);
  void list(const Model& m, const shop::Catalogue& c);
  void row(const Model& m, const shop::Node& n);
  void details(const Model& m, const shop::Catalogue& c, const shop::Node& n);
  void take_row(const Model& m, const shop::Catalogue& c, const shop::Node& n);
  void guarantees(const shop::Node& n);
  void tick(const std::string& give, bool on);
  void take(const Model& m, const std::vector<std::string>& nodes);

  State& s_;
  std::shared_ptr<const shop::Catalogue> seen_;  // what is worked out below belongs to it
  std::string words_, words_found_;              // of the search, and those `found_` is for
  std::vector<std::string> found_;
  std::map<std::string, std::string> code_;      // a node -> its languages and what its tests notice there
  std::vector<std::string> needs_;               // "cache.G3": ticked
  shop::Choice choice_;                          // for them
  std::string chosen_;                           // the node whose details are open
  shop::TakeOptions how_;
  std::string level_;                            // of the scheme on the screen, when how_.into was last set by it
  bool call_ = true;                             // the selected block calls what is taken
  std::uint64_t waiting_ = 0;                    // for this many takes
  float list_h_ = 0;
};

}  // namespace kk::gui
