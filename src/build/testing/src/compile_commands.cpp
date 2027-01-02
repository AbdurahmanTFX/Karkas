#include "compile_commands.hpp"

#include <cstddef>
#include <utility>

#include "kk/base/paths.hpp"

namespace kk::build {

std::vector<std::string> syntax_only(const std::vector<std::string>& argv) {
  std::vector<std::string> out;
  for (std::size_t i = 0; i < argv.size(); ++i) {
    const auto& a = argv[i];
    if (a == "-o" || a == "-MF" || a == "-MT" || a == "-MQ") {
      ++i;
      continue;
    }
    if (a == "-c" || a == "-MD" || a == "-MMD" || (a.starts_with("-o") && a.size() > 2)) continue;
    out.push_back(a);
  }
  out.emplace_back("-fsyntax-only");
  return out;
}

std::vector<std::string> syntax_only_like(const CompileCommand& like, const fs::path& its_file, const fs::path& file, const std::vector<fs::path>& includes) {
  std::vector<std::string> out;
  for (auto& a : syntax_only(like.argv)) {
    const fs::path p(a);
    if (!a.starts_with("-") && base::normalize(p.is_relative() ? like.dir / p : p) == its_file) continue;
    out.push_back(std::move(a));
  }
  for (const auto& i : includes) out.push_back("-I" + i.string());
  out.push_back(file.string());
  return out;
}

}  // namespace kk::build
