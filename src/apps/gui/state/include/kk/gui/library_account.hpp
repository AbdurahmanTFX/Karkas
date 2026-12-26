#pragma once
// Who is signed in to the library in the internet, for the panel of the library and the settings (docs/adr/0110). What is asked there runs
// as `karkas shop login | account | logout ... --json`; the window reads only the file that command keeps, and never shows its key.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "kk/gui/errand.hpp"
#include "kk/gui/library_signature.hpp"
#include "kk/shop/account.hpp"

namespace kk::gui {

class State;

// What became of a block that was handed in (Sent::status), in words.
const char* sent_text(const std::string& status);

class LibraryAccount {
 public:
  // `address`: of the library of the project, "" = switched off; `cli`: the karkas executable.
  LibraryAccount(State& s, std::function<std::string()> address, std::filesystem::path cli, std::filesystem::path file = shop::account_file());

  [[nodiscard]] bool offered() const { return !address_().empty(); }
  const std::optional<shop::Account>& who();  // looks at the file once a second: somebody may sign in in a terminal
  const std::vector<shop::Sent>& sent();      // the blocks of this person, asked for the first time they are looked at

  void sign_in();  // the page opens by itself as soon as there is a code
  void sign_out(bool everywhere);
  void forget(const std::string& name);  // the account is deleted
  void choose_author(const std::string& name);
  void take_back(int id);
  void hand_in(const std::string& node);
  void ask();  // what became of the blocks
  void stop();
  void open_page();

  struct Now {
    bool runs = false, signs_in = false;
    std::string code;   // to be compared with the one on the page
    std::string error;  // of the last one, "" = it went well
  };
  const Now& now();
  LibrarySignature& signature() { return signature_; }  // for the owner of the library; its key lies beside the account

 private:
  void start(std::vector<std::string> args);
  void hear();
  void look();

  State& s_;
  std::function<std::string()> address_;
  std::filesystem::path file_;
  Errand errand_;
  LibrarySignature signature_;
  std::uint64_t heard_ = 0;
  std::optional<shop::Account> who_;
  std::vector<shop::Sent> sent_;
  bool asked_ = false;      // what sent_ holds was asked for
  double looked_ = -1;      // when the file was read
  std::string page_;        // the page to say yes on
  Now now_;
};

}  // namespace kk::gui
