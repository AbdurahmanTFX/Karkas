#pragma once
// Brings stored data of an older version to today's one, step by step.
#include <cstddef>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace migrations {

template <class Data>
struct Result {
  bool done;    // the data is of today's version
  int version;  // of `data`: the last good one
  Data data;
};

// Data: any type the stored data is held in while it changes: a text, a tree of JSON, an open database.
template <class Data>
class Migrations {
 public:
  // Step n makes data of version n + 1 out of data of version n; nothing when it cannot.
  using Step = std::function<std::optional<Data>(const Data&)>;
  using Save = std::function<bool(int version, const Data& data)>;  // false: it could not

  explicit Migrations(std::vector<Step> steps) : steps_(std::move(steps)) {}

  // The version the steps lead to.
  int today() const { return static_cast<int>(steps_.size()); }

  Result<Data> run(int version, Data data, const Save& save) const {
    Result<Data> r{false, version, std::move(data)};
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

 private:
  std::vector<Step> steps_;
};

}  // namespace migrations
