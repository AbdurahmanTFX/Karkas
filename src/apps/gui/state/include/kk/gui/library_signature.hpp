#pragma once
// The last step before everybody gets a block: the owner of the library signs what moderators approved, with the key that lies on this
// computer alone (docs/adr/0117). It runs as `karkas shop release --json`; the window never reads the key, it only sees that it is there.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "kk/gui/errand.hpp"
#include "kk/shop/online.hpp"

namespace kk::gui {

class LibrarySignature {
 public:
  LibrarySignature(std::filesystem::path root, std::filesystem::path cli, std::function<void()> wake, std::filesystem::path key);

  [[nodiscard]] bool offered();  // the key is here; looked for once a second
  void look();                   // brings what was approved and tries it, signs nothing
  void sign();                   // the ticked ones, by their sums, and no other
  void stop() { errand_.stop(); }

  struct Now {
    bool runs = false, signs = false, looked = false;
    std::string block;               // tried at the moment
    std::string error;
    shop::Waiting waits;
    std::vector<std::string> done;   // signed just now: "ann/steps 1"
  };
  const Now& now();
  std::set<std::string> ticked;      // sums; a block whose tests hold is ticked when it comes

 private:
  void start(std::vector<std::string> args);

  std::filesystem::path key_;
  Errand errand_;
  std::uint64_t heard_ = 0;
  double looked_ = -1;
  bool there_ = false;
  std::vector<shop::Waiting::Block> asked_;  // a yes was said to these
  Now now_;
};

}  // namespace kk::gui
