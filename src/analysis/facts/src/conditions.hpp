#pragma once
// The conditions of #if, as far as they can be told from each other: which names have to be set and which must not be for a branch to be taken.
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kk::analysis {

// Names with what each has to be, by their number. What is no name (X > 5, __has_include(<a.h>)) counts as one.
using Setting = std::vector<std::pair<int, bool>>;
// A condition holds with each of these, and with nothing else; none: it never holds.
using Settings = std::vector<Setting>;

struct Condition {
  Settings holds, fails;
};

// What each name was taken for: -1 as long as nothing is said of it.
using Truth = std::vector<signed char>;
[[nodiscard]] bool fits(const Setting& s, const Truth& t);
[[nodiscard]] bool is_so(const Setting& s, const Truth& t);  // nothing more has to be said
void set(const Setting& s, Truth& t);                        // and what was said before is forgotten

// Both at once: each of `a` with each of `b` it does not contradict. The names of a setting stand in their order.
[[nodiscard]] Settings both(const Settings& a, const Settings& b);

// A line of the preprocessor without its comments.
[[nodiscard]] std::string without_comments(std::string_view line);

class Conditions {
 public:
  // `word`: if, ifdef, ifndef, elif, elifdef, elifndef; `rest`: what stands behind it. "defined(A)", "defined A" and "A" are one name.
  Condition read(std::string_view word, std::string_view rest);
  [[nodiscard]] std::size_t count() const { return names_.size(); }
  [[nodiscard]] std::optional<int> known(std::string_view name) const;

 private:
  class Line;
  Condition of(const Line& line, std::pair<std::size_t, std::size_t> part, std::size_t depth);
  Condition name(std::string_view text);

  std::map<std::string, int, std::less<>> names_;
};

}  // namespace kk::analysis
