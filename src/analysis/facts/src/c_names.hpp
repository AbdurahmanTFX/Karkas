#pragma once
// C may name a variable class, new or try, and the grammar is that of C++, which keeps these words for itself.
#include <functional>
#include <map>
#include <string>
#include <string_view>

#include "kk/analysis/analyzer.hpp"

namespace kk::analysis {

// Such a name gets another last letter before the parser looks, in its own place, and its own again in what was found.
class CNames {
 public:
  // `file`: its name, which may say what it is written in; `lang`: "c" or "cpp" where that is known for sure.
  explicit CNames(std::string& code, std::string_view file = {}, std::string_view lang = {});
  [[nodiscard]] FileFacts restored(FileFacts facts) const;

 private:
  void restore(std::string& text) const;
  std::map<std::string, std::string, std::less<>> was_;  // what stands in the code for the time -> the name
};

}  // namespace kk::analysis
