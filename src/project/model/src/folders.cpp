#include "kk/project/folders.hpp"

#include "kk/project/model.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace kk::project {

namespace {

// "my_impl/", "v2.api/": the name is only the end of another one.
bool ends_a_name(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '-' || c == '.'; }

}  // namespace

std::string in_own_folders(std::string_view text, const Dirs& dirs) {
  const std::array<std::pair<std::string_view, std::string>, 5> names = {{{"blocks/", dirs.blocks == "." ? std::string() : dirs.blocks + "/"},
                                                                          {"api/", dirs.api + "/"},
                                                                          {"impl/", dirs.impl + "/"},
                                                                          {"tests/", dirs.tests + "/"},
                                                                          {"mocks/", dirs.mocks + "/"}}};
  std::string out;
  out.reserve(text.size());
  while (!text.empty()) {
    const auto name = std::ranges::find_if(names, [&](const auto& n) { return text.starts_with(n.first); });
    if (name == names.end() || (!out.empty() && ends_a_name(out.back())) || text.starts_with("tests/integration")) {
      out += text.front();
      text.remove_prefix(1);
      continue;
    }
    out += name->second;
    text.remove_prefix(name->first.size());
  }
  return out;
}

}  // namespace kk::project
