// karkas spec review: a change told by what it guarantees differently (docs/adr/0095). No model is asked.
#include <string>

#include "app.hpp"
#include "base_tree.hpp"
#include "kk/base/error.hpp"
#include "kk/build/coverage.hpp"
#include "kk/build/review.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/project/schema.hpp"
#include "spec.hpp"

namespace kk::cli {

build::Review review_between(const fs::path& root, const fs::path& before, const fs::path& after) {
  const auto map = build::load_tests(build::tests_file(root));
  const auto old_index = open_index(before);
  if (after != root) take_known_facts(before, after);
  const auto new_index = open_index(after);
  const auto was = open_book(*old_index), now = open_book(*new_index);
  return build::review_of(was->assembly(), now->assembly(), map ? *map : build::TestMap{}, after);
}

namespace {

// "a..b", "a...b" (since they parted), "a" against the files as they are.
struct Range {
  std::string base = "HEAD", head;
};

Result<Range> range_of(const fs::path& root, const std::string& text) {
  Range r;
  const auto dots = text.find("..");
  if (dots == std::string::npos) {
    if (!text.empty()) r.base = text;
    return r;
  }
  const bool parted = text.compare(dots, 3, "...") == 0;
  if (dots > 0) r.base = text.substr(0, dots);
  r.head = text.substr(dots + (parted ? 3 : 2));
  if (r.head.empty()) r.head = "HEAD";
  if (!parted) return r;
  if (r.base.starts_with('-') || r.head.starts_with('-')) return fail("review", "a range of commits, not an option: " + text);
  const auto since = git_out(root, {"merge-base", r.base, r.head});
  if (!since || since->empty()) return fail("review", "there is no commit both " + r.base + " and " + r.head + " come from");
  r.base = *since;
  return r;
}

// The commit in a folder of its own, with a project that can be read.
VoidResult checkout(const fs::path& root, const std::string& ref, BaseTree& out) {
  if (auto r = checkout_base(root, ref, out); !r) return r;
  if (!out.has_project()) return fail("review", ref + " has no Karkas project yet");
  if (const auto s = project::load_schema(out.root); !s) return fail("review", "the project at " + ref + ": " + s.error().str());
  return {};
}

// The folders of the commits are gone when it returns: what ends the program comes after it.
Result<std::string> review_text(const fs::path& root, const std::string& range, bool markdown) {
  const auto r = range_of(root, range);
  if (!r) return std::unexpected(r.error());
  if (r->head.empty()) (void)open_index(root);  // it is asked for below, and the commit takes what it knows
  BaseTree base, head;
  if (auto c = checkout(root, r->base, base); !c) return std::unexpected(c.error());
  if (!r->head.empty()) {
    if (auto c = checkout(root, r->head, head); !c) return std::unexpected(c.error());
  }
  const auto review = review_between(root, base.root, r->head.empty() ? root : head.root);
  return markdown ? build::to_markdown(review) : build::to_text(review);
}

}  // namespace

void add_review(CLI::App& spec, App& app) {
  static std::string range, format = "text";
  auto* cmd = spec.add_subcommand("review", "a change told by what it guarantees differently: what stands behind each line, who relied on it, which code says nothing");
  cmd->add_option("range", range, "<base>..<head>, <base>...<head> (since they parted), or <base> against the files as they are (default: HEAD, what is not committed)");
  cmd->add_option("--format", format, "text (default) or markdown (the description of a pull request)")->check(CLI::IsMember({"text", "markdown"}));
  cmd->callback([&app] {
    const auto root = app.root();
    setup_logging(app, root, false);
    out(review_text(root, range, format == "markdown"));
  });
}

}  // namespace kk::cli
