#include "feature_flags.hpp"

#include <cstdint>

namespace feature_flags {

namespace {

// Where a user stands from 0 to 1 for this flag: FNV-1a, its bits mixed once more so that ann1 and ann2 stand apart.
double place(const std::string& flag, const std::string& user) {
  std::uint32_t h = 2166136261u;
  for (const char c : flag + "/" + user) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
  h = (h ^ (h >> 16)) * 2246822507u;
  h = (h ^ (h >> 13)) * 3266489909u;
  return (h ^ (h >> 16)) / 4294967296.0;
}

}  // namespace

void FeatureFlags::set(const std::string& flag, double share) { shares_[flag] = share; }

bool FeatureFlags::enabled(const std::string& flag, const std::string& user) const {
  const auto it = shares_.find(flag);
  return it != shares_.end() && place(flag, user) < it->second;
}

}  // namespace feature_flags
