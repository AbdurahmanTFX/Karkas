#pragma once
// Opens a session for the right name and password and tells a stranger nothing.
//
// Names are kept in lower case. Capitals are known for ASCII only here: bring other names to one form before.
#include <functional>
#include <optional>
#include <string>

namespace login {

struct Account {
  std::string user;
  std::string stored;  // what the password is stored as
};

// What a sign-in needs from others. The blocks of the shop fit: passwords, sessions, rate_limiter.
struct Needs {
  std::function<std::optional<Account>(const std::string& name)> find_account;
  std::function<bool(const std::string& password, const std::string& stored)> check;
  std::function<std::string(const std::string& user)> open_session;  // the token
  std::function<double(const std::string& name)> wait;               // seconds until the next attempt, 0: go on
  std::string nobody;  // a stored password nobody knows, made as the others are: an unknown name takes as long as a known one
};

struct Answer {
  std::optional<std::string> token;  // nothing: refused
  double wait = 0;                   // more than 0: too many attempts, so many seconds to wait; 0: name or password is wrong
};

class Login {
 public:
  explicit Login(Needs needs);
  Answer sign_in(const std::string& name, const std::string& password) const;

 private:
  Needs needs_;
};

}  // namespace login
