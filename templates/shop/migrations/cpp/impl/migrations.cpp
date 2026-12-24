#include "migrations.hpp"

#include <utility>

namespace migrations {

Migrations::Migrations(std::vector<Step> steps) : steps_(std::move(steps)) {}

int Migrations::today() const { return static_cast<int>(steps_.size()); }

Result Migrations::run(int version, Data data, const Save& save) const {
  Result r{false, version, std::move(data)};
  if (version < 0) return r;
  while (r.version < today()) {
    auto next = steps_[static_cast<std::size_t>(r.version)](r.data);
    if (!next || !save(r.version + 1, *next)) return r;
    r.data = std::move(*next);
    ++r.version;
  }
  r.done = r.version == today();
  return r;
}

}  // namespace migrations
