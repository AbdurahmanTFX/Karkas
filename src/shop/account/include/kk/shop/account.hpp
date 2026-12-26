#pragma once
// A person at the library in the internet (docs/adr/0110). Blocks are taken without an account; it is needed to hand one in. The program
// shows a short code, the person compares it on the page of the library, signs in there with GitHub or Google and says yes: neither a
// password nor the key of GitHub or Google comes near Karkas.
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::shop {

struct Account {
  std::string address;     // of the library that gave the key, and the only one it is sent to
  std::string key;
  std::string account;     // "github:7"
  std::string login;       // at GitHub, "" with Google
  std::string author;      // the name before the names of its blocks, "" = none chosen yet
  bool moderator = false;
  // How the person is called in a window.
  [[nodiscard]] const std::string& called() const { return !author.empty() ? author : !login.empty() ? login : account; }
  bool operator==(const Account&) const = default;
};

// <config home>/karkas/library-account.json, for its owner alone.
std::filesystem::path account_file();
std::optional<Account> load_account(const std::filesystem::path& file = account_file());
VoidResult save_account(const Account& a, const std::filesystem::path& file = account_file());
VoidResult forget_account(const std::filesystem::path& file = account_file());

struct Reply {
  int status = 0;
  std::string body;
};
// Asks an address: `body` "" = GET, else JSON that is sent; `key` "" = nobody is signed in.
using Call = std::function<Result<Reply>(const std::string& url, const std::string& body, const std::string& key)>;

struct Question {
  std::string code;        // the program's own, shown to nobody
  std::string shown;       // "BCDF-GHJK", the same in the window and on the page
  std::string page;        // where the person says yes
  int seconds = 600;
  int every = 3;           // it may be asked for so often
};
// `address`: "https://…", or this computer.
Result<Question> ask_to_sign_in(const Call& call, const std::string& address, std::string_view computer);
// Asks until the person said yes, or no, or the time is over. `waits(seconds)` is called between two questions; false: nobody waits any more.
Result<Account> sign_in(const Call& call, const Question& q, const std::string& address, const std::function<bool(int seconds)>& waits);
// Who that key belongs to now; an error with the code "signed_out" when the library does not know it any more.
Result<Account> who_is(const Call& call, const Account& a);
VoidResult sign_out(const Call& call, const Account& a, bool everywhere = false);
// `name`: called() written by the person, so that nobody does it by a slip. Published blocks stay.
VoidResult delete_account(const Call& call, const Account& a, const std::string& name);
VoidResult choose_author(const Call& call, const Account& a, const std::string& name);

// A block on its way through the library.
struct Sent {
  int id = 0;
  std::string name;        // "ann/steps"
  int version = 0;
  std::string status;      // waiting, approved, returned, refused, taken_back, published
  std::string remark;      // of the moderator
  bool operator==(const Sent&) const = default;
};
// `text`: bundle() of online.hpp.
Result<Sent> hand_in(const Call& call, const Account& a, const std::string& text);
Result<std::vector<Sent>> sent(const Call& call, const Account& a);  // the last ones first
VoidResult take_back(const Call& call, const Account& a, int id);

// What a window is told in one line: the account and what it sent. Never the key.
std::string to_json(const Account& a, const std::vector<Sent>& sent);
std::vector<Sent> sent_from(std::string_view json);

}  // namespace kk::shop
