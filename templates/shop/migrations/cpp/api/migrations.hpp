#pragma once
// Brings stored data of an older version to today's one, step by step.
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace migrations {

using Data = std::string;  // put the type of your project here
// Step n makes data of version n + 1 out of data of version n; nothing when it cannot.
using Step = std::function<std::optional<Data>(const Data&)>;
using Save = std::function<bool(int version, const Data& data)>;  // false: it could not

struct Result {
  bool done = false;  // the data is of today's version
  int version = 0;    // of `data`: the last good one
  Data data;
};

class Migrations {
 public:
  explicit Migrations(std::vector<Step> steps);
  int today() const;  // the version the steps lead to
  Result run(int version, Data data, const Save& save) const;

 private:
  std::vector<Step> steps_;
};

}  // namespace migrations
