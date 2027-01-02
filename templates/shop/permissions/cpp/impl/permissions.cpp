#include "permissions.hpp"

#include <algorithm>

namespace permissions {

void Permissions::grant(const std::string& role, const std::string& action) { granted_[role].insert(action); }

bool Permissions::revoke(const std::string& role, const std::string& action) {
  const auto it = granted_.find(role);
  return it != granted_.end() && it->second.erase(action) > 0;
}

bool Permissions::include(const std::string& role, const std::string& other) {
  if (reaches(other, role)) return false;
  included_[role].insert(other);
  return true;
}

bool Permissions::exclude(const std::string& role, const std::string& other) {
  const auto it = included_.find(role);
  return it != included_.end() && it->second.erase(other) > 0;
}

bool Permissions::can(const std::string& role, const std::string& action) const {
  if (const auto it = granted_.find(role); it != granted_.end()) {
    if (it->second.contains(action) || it->second.contains("*")) return true;
    for (auto dot = action.find('.'); dot != std::string::npos; dot = action.find('.', dot + 1)) {
      if (it->second.contains(action.substr(0, dot) + ".*")) return true;
    }
  }
  const auto it = included_.find(role);
  return it != included_.end() && std::any_of(it->second.begin(), it->second.end(), [&](const auto& other) { return can(other, action); });
}

bool Permissions::reaches(const std::string& from, const std::string& to) const {
  if (from == to) return true;
  const auto it = included_.find(from);
  return it != included_.end() && std::any_of(it->second.begin(), it->second.end(), [&](const auto& next) { return reaches(next, to); });
}

}  // namespace permissions
