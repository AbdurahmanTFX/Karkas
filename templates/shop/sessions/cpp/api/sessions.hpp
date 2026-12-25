#pragma once
// Remembers who is signed in by a random token, for a limited time. In memory, no locks.
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>

namespace sessions {

using User = std::string;               // put the type of your project here
using Clock = std::function<double()>;  // seconds
using Tokens = std::function<std::string()>;

double steady_seconds();
// 32 bytes of std::random_device as hex digits: the random source of the system with GCC, Clang and MSVC. For another library look
// it up, a token somebody can guess is a door left open.
std::string random_token();

class Sessions {
 public:
  // A session ends `idle` seconds after its last use and `longest` seconds after it was opened.
  Sessions(double idle, double longest, Clock clock = steady_seconds, Tokens tokens = random_token);

  std::string open(User user);                         // the token
  std::optional<User> find(const std::string& token);  // counts as a use
  bool close(const std::string& token);
  int close_all(const User& user);                     // how many there were
  std::size_t size() const;

 private:
  struct Session {
    User user;
    double opened, used;
  };
  bool ended(const Session& s) const;

  double idle_, longest_;
  Clock clock_;
  Tokens tokens_;
  std::unordered_map<std::string, Session> sessions_;
};

}  // namespace sessions
