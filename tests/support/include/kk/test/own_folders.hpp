#pragma once
// A project that calls the folders of its blocks otherwise (the line "dirs" of project.ksl), and what a text says of them.
#include <doctest/doctest.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <regex>
#include <string>
#include <vector>

#include "kk/test/support.hpp"

namespace kk::test {

inline constexpr const char* kOwnFolders = "dirs    blocks=src api=include impl=code tests=checks mocks=fakes\n";

// Gives a project with the usual names the ones of kOwnFolders. Its rules are the words of its human, quoted as they are:
// they say those names too.
inline void give_own_folders(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  write(root / "project.ksl", std::regex_replace(read(root / "project.ksl"), std::regex("\\bapi/ headers"), "include/ headers") + kOwnFolders);
  fs::rename(root / "blocks", root / "src");
  std::vector<fs::path> dirs;
  for (const auto& e : fs::recursive_directory_iterator(root / "src")) {
    if (e.is_directory()) dirs.push_back(e.path());
  }
  std::ranges::sort(dirs, std::ranges::greater{}, [](const fs::path& p) { return p.string().size(); });  // the inner ones first
  for (const auto& d : dirs) {
    if (!fs::exists(d.parent_path() / "block.ksl")) continue;
    const auto name = d.filename();
    const char* own = name == "api" ? "include" : name == "impl" ? "code" : name == "tests" ? "checks" : name == "mocks" ? "fakes" : nullptr;
    if (own != nullptr) fs::rename(d, d.parent_path() / own);
  }
}

// The usual names of the folders of a block that a text says, each with what stands around it; "" when it says none.
inline std::string usual_folders(const std::string& text) {
  std::string out;
  for (const std::string name : {"blocks/", "api/", "impl/", "mocks/", "tests/"}) {
    for (auto at = text.find(name); at != std::string::npos; at = text.find(name, at + 1)) {
      const auto before = at == 0 ? ' ' : text[at - 1];
      if (std::isalnum(static_cast<unsigned char>(before)) != 0 || before == '_' || before == '-' || before == '.') continue;
      if (text.compare(at, 17, "tests/integration") == 0) continue;  // called so in every project
      const auto from = at < 50 ? 0 : at - 50;
      out += "..." + text.substr(from, 110) + "...\n";
    }
  }
  return out;
}

}  // namespace kk::test
