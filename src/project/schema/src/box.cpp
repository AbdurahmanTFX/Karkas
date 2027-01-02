#include "kk/project/box.hpp"

#include <algorithm>
#include <filesystem>
#include <fmt/format.h>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/page.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::project {

namespace fs = std::filesystem;

namespace {

// What git says of the files of a project, asked when somebody wants to know.
class Git {
 public:
  explicit Git(const fs::path& root) : root_(root) {}

  // `rel`: "dist/" of a folder, "config.h" of a file. False too when there is no git here.
  bool leaves_out(const std::string& rel) { return left_out().contains(rel); }
  // Whether somebody gave git a file below this folder; nothing: there is no git here.
  std::optional<bool> has(const std::string& folder) {
    (void)left_out();
    if (!there_) return std::nullopt;
    if (!kept_) {
      kept_ = list({"--cached"});
      std::ranges::sort(*kept_);
    }
    const auto at = std::ranges::lower_bound(*kept_, folder);
    return at != kept_->end() && at->starts_with(folder);
  }

 private:
  const std::set<std::string>& left_out() {
    if (out_) return *out_;
    const auto all = list({"--others", "--ignored", "--exclude-standard", "--directory"});
    out_.emplace(all.begin(), all.end());
    if (out_->contains("./")) {  // the project lies in a folder a repository around it leaves out: that one knows nothing of it
      there_ = false;
      out_->clear();
    }
    return *out_;
  }
  std::vector<std::string> list(std::vector<std::string> what) {
    base::RunOptions o{.argv = {"git", "ls-files", "-z"}, .cwd = root_};
    o.argv.insert(o.argv.end(), what.begin(), what.end());
    o.max_output = std::size_t{64} << 20;
    o.errors_apart = true;  // what git says to its user is no part of the answer
    const auto r = base::run(o);
    there_ = r && r->ok();
    return there_ ? base::split(r->output, '\0') : std::vector<std::string>();
  }

  const fs::path& root_;
  bool there_ = false;
  std::optional<std::set<std::string>> out_;
  std::optional<std::vector<std::string>> kept_;
};

// The folders of the boxes, each file told to the box that has it, each folder and file left out with its reason ("" = nobody asks for it).
struct Walk {
  const Schema& s;
  std::function<void(Block&, std::string)> file = {};
  std::function<void(const fs::path&, std::string, std::string_view)> left = {};
  Git git{s.root};

  std::optional<std::string_view> passed(const fs::path& p, const std::string& rel) {
    static const std::set<std::string> kTests = {"test", "tests", "testing"};
    std::error_code ec;
    if (fs::exists(p / "block.ksl", ec)) return "";
    const auto build = is_build_dir(p);
    if (is_no_code_dir(p) && !build) {
      if (kTests.contains(base::to_lower(p.filename().string()))) return "tests are in no block";
      return fs::exists(p / "project.ksl", ec) ? "a project of its own" : "";
    }
    if (git.leaves_out(rel)) return "git leaves it out";
    if (!build) return std::nullopt;
    const auto kept = git.has(rel);
    if (kept && *kept) return fs::exists(p / "project.ksl", ec) ? std::optional<std::string_view>("a project of its own") : std::nullopt;
    return kept ? "the name of a build folder, and git has no file of it" : "the name of a build folder";
  }

  void go(const std::map<std::string, Block*>& box_of) {
    for (const auto& [folder, box] : box_of) {
      std::error_code ec;
      for (auto it = fs::recursive_directory_iterator(s.root / folder, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator();
           it.increment(ec)) {
        if (ec) break;
        const auto& p = it->path();
        if (it->is_symlink(ec)) continue;
        auto rel = base::rel_str(s.root, p);
        if (it->is_directory(ec)) {
          rel += "/";
          const auto why = box_of.contains(rel) ? std::optional<std::string_view>("") : passed(p, rel);
          if (!why) continue;
          it.disable_recursion_pending();
          if (left && !why->empty()) left(p, std::move(rel), *why);
        } else if (it->is_regular_file(ec) && (is_code_file(p) || is_page_file(p))) {
          const std::string_view why = is_test_source(p) ? "tests are in no block" : git.leaves_out(rel) ? "git leaves it out" : "";
          if (!why.empty() && left) left(p, std::move(rel), why);
          if (why.empty() && file) file(*box, std::move(rel));
        }
      }
    }
  }
};

std::map<std::string, Block*> folders_of_boxes(std::vector<Block>& blocks) {
  std::map<std::string, Block*> out;  // folder -> the box that says it first
  for (auto& b : blocks) {
    if (b.box == Box::None) continue;
    for (const auto& folder : b.folders()) out.emplace(folder, &b);
  }
  return out;
}

bool has_code(const fs::path& p) {
  std::error_code ec;
  if (!fs::is_directory(p, ec)) return true;
  for (auto it = fs::recursive_directory_iterator(p, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (it->is_regular_file(ec) && is_code_file(it->path())) return true;
  }
  return false;
}

}  // namespace

void fill_boxes(Schema& s) {
  std::set<std::string> named;
  for (auto& b : s.blocks) {
    b.inside.clear();
    for (const auto& f : b.file_list()) named.insert(f);
  }
  const auto boxes = folders_of_boxes(s.blocks);
  if (boxes.empty()) return;
  Walk w{.s = s, .file = [&](Block& box, std::string rel) {
           if (!named.contains(rel)) box.inside.push_back(std::move(rel));
         }};
  w.go(boxes);
  for (auto& b : s.blocks) std::ranges::sort(b.inside);
}

std::vector<LeftOut> left_out_of_boxes(const Schema& s) {
  auto blocks = s.blocks;
  std::set<std::string> named;
  for (const auto& b : blocks) {
    for (const auto& f : b.file_list()) named.insert(f);
  }
  std::vector<LeftOut> out;
  Walk w{.s = s, .left = [&](const fs::path& p, std::string rel, std::string_view why) {
           if (!named.contains(rel) && has_code(p)) out.push_back({std::move(rel), std::string(why)});
         }};
  w.go(folders_of_boxes(blocks));
  std::ranges::sort(out, {}, &LeftOut::path);
  return out;
}

std::string why_outside(const Schema& s, std::string_view path) {
  for (const auto& l : left_out_of_boxes(s)) {
    if (path == l.path) return l.why;
    if (l.path.ends_with('/') && (path.starts_with(l.path) || path == std::string_view(l.path).substr(0, l.path.size() - 1))) return fmt::format("{} is left out: {}", l.path, l.why);
  }
  return {};
}

}  // namespace kk::project
