#include "login.hpp"

#include <utility>

namespace login {

namespace {

std::string plain(const std::string& name) {
  const auto first = name.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return "";
  auto out = name.substr(first, name.find_last_not_of(" \t\r\n") - first + 1);
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return out;
}

}  // namespace

Login::Login(Needs needs) : needs_(std::move(needs)) {}

Answer Login::sign_in(const std::string& name, const std::string& password) const {
  const auto known_as = plain(name);
  if (const double wait = needs_.wait(known_as); wait > 0) return {std::nullopt, wait};
  const auto account = needs_.find_account(known_as);
  const bool right = needs_.check(password, account ? account->stored : needs_.nobody);  // also for nobody: the time tells nothing
  if (!account || !right) return {};
  return {needs_.open_session(account->user), 0};
}

}  // namespace login
