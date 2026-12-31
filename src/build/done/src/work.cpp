#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <utility>

#include "kk/analysis/code_files.hpp"
#include "kk/build/done.hpp"

namespace kk::build {

namespace {

// The block a file belongs to; one that is gone by its folder, the deepest that holds it. "" = none.
class Owners {
 public:
  explicit Owners(const project::Schema& s) : s_(s) {
    for (const auto& f : analysis::collect_code_files(s)) of_[f.path] = f.block;
  }
  std::string of(const std::string& path) const {
    if (const auto it = of_.find(path); it != of_.end() && !it->second.empty()) return it->second;
    const project::Block* best = nullptr;
    for (const auto& b : s_.blocks) {
      if (path.starts_with(b.dir + "/") && (best == nullptr || b.dir.size() > best->dir.size())) best = &b;
    }
    return best == nullptr ? std::string() : best->id;
  }

 private:
  const project::Schema& s_;
  std::map<std::string, std::string> of_;
};

}  // namespace

Work work_now(const std::filesystem::path& root, const project::Schema& schema) {
  Work w;
  if (auto all = edit::snapshots(root)) w.snapshots = std::move(*all);
  w.since = work_began(root);
  if (const auto c = w.since.empty() ? Result<edit::Changed>() : edit::changed_since(root, w.since)) {
    const Owners owners(schema);
    std::set<std::string> touched;
    for (const auto* list : {&c->added, &c->edited, &c->removed}) {
      for (const auto& path : *list) {
        if (path.starts_with(".karkas/")) continue;  // the records of Karkas
        ++w.files;
        const auto block = owners.of(path);
        if (block.empty()) ++w.outside;
        else touched.insert(block);
      }
    }
    w.touched.assign(touched.begin(), touched.end());
  }
  w.done = last_done(root);
  if (w.done) {
    const auto now = edit::fingerprint(root);
    w.done_is_old = !now || *now != w.done->fingerprint;
  }
  return w;
}

}  // namespace kk::build
