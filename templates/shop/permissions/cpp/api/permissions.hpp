#pragma once
// Says who may do what: a role may do what was granted to it and to the roles it includes. No locks.
//
// A user is a role too: include("ann", "editor").
#include <map>
#include <set>
#include <string>

namespace permissions {

class Permissions {
 public:
  void grant(const std::string& role, const std::string& action);  // "notes.edit", "notes.*" for all under notes, "*" for all
  bool revoke(const std::string& role, const std::string& action);
  bool include(const std::string& role, const std::string& other);  // false: `other` includes `role` already
  bool exclude(const std::string& role, const std::string& other);  // false: it was not included, at most a role that is included includes it
  bool can(const std::string& role, const std::string& action) const;

 private:
  bool reaches(const std::string& from, const std::string& to) const;

  std::map<std::string, std::set<std::string>> granted_, included_;
};

}  // namespace permissions
