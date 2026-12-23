#pragma once
// Switches a feature on for a share of the users, the same ones every time. No locks.
//
// Nothing about a user is stored: a number is computed from the flag and the user, the same one in the C++, Python and JavaScript of
// this block.
#include <map>
#include <string>

namespace feature_flags {

class FeatureFlags {
 public:
  void set(const std::string& flag, double share);  // 0: off, 1: on for everybody, 0.1: for a tenth of the users
  bool enabled(const std::string& flag, const std::string& user = "") const;

 private:
  std::map<std::string, double> shares_;
};

}  // namespace feature_flags
