#pragma once
// The text behind the units, read when somebody asks for it.
#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/guarantees/assembly.hpp"

namespace kk::guarantees {

class Source {
 public:
  explicit Source(const Assembly& a) : a_(a) {}

  [[nodiscard]] const std::vector<std::string>& lines(const std::string& path);
  // The first line of the comment that stands directly above line `from`; `from` when there is none.
  [[nodiscard]] int comment_above(const std::string& path, int from);

  [[nodiscard]] std::string code(const std::vector<std::size_t>& units);
  [[nodiscard]] std::string signature(std::size_t unit);
  [[nodiscard]] std::string comment(std::size_t unit);

 private:
  [[nodiscard]] std::string words_of_comment(const std::string& path, const analysis::CodeSpan& at);
  const Assembly& a_;
  std::map<std::string, std::vector<std::string>> files_;
};

}  // namespace kk::guarantees
