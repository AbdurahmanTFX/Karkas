#include "kk/project/schema.hpp"

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <system_error>

#include "kk/base/paths.hpp"
#include "kk/project/model.hpp"
#include "kk/project/page.hpp"
#include "kk/project/project_files.hpp"

namespace kk::project {

namespace fs = std::filesystem;

void fill_boxes(Schema& s) {
  std::map<std::string, Block*> box_of;  // folder -> the box that says it first
  std::set<std::string> named;
  for (auto& b : s.blocks) {
    b.inside.clear();
    for (const auto& f : b.file_list()) named.insert(f);
    if (b.box == Box::None) continue;
    for (const auto& folder : b.folders()) box_of.emplace(folder, &b);
  }
  for (const auto& [folder, box] : box_of) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(s.root / folder, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator();
         it.increment(ec)) {
      if (ec) break;
      const auto& p = it->path();
      if (it->is_symlink(ec)) continue;
      if (it->is_directory(ec)) {
        if (box_of.contains(base::rel_str(s.root, p) + "/") || is_no_code_dir(p) || fs::exists(p / "block.ksl", ec)) it.disable_recursion_pending();
      } else if (it->is_regular_file(ec) && (is_code_file(p) || is_page_file(p)) && !is_test_source(p)) {
        if (auto rel = base::rel_str(s.root, p); !named.contains(rel)) box->inside.push_back(std::move(rel));
      }
    }
  }
  for (auto& b : s.blocks) std::ranges::sort(b.inside);
}

}  // namespace kk::project
