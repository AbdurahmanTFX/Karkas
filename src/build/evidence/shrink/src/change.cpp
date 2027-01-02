// What git says changed, cut into the pieces that can be made or left out one by one.
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/shrink.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kMostText = std::size_t{256} << 20;

Result<std::string> git(const fs::path& root, std::vector<std::string> args) {
  base::RunOptions o;
  o.argv = {"git", "-c", "core.quotePath=false"};
  o.argv.insert(o.argv.end(), args.begin(), args.end());
  o.cwd = root;
  o.timeout = std::chrono::seconds(120);
  o.max_output = kMostText;
  o.errors_apart = true;  // what git says to its user is no part of the answer
  auto r = base::run(o);
  if (!r) return std::unexpected(r.error());
  if (!r->ok()) return fail("git", "git " + args[0] + ": " + base::truncate_utf8(base::trim(r->complaint()), 300));
  return std::move(r->output);
}

// "a/src/x.cpp"; "/dev/null"
std::string path_of(std::string_view s) {
  s = base::trim(s);
  if (s == "/dev/null") return {};
  if (s.starts_with("a/") || s.starts_with("b/")) s.remove_prefix(2);
  return std::string(s);
}

std::string lines_of(int removed, int added) {
  std::string out;
  if (removed > 0) out += " -" + std::to_string(removed);
  if (added > 0) out += " +" + std::to_string(added);
  return out;
}

// Reads a patch that has every file as a whole: the texts before and after, and each run of changed lines as a piece.
class Patch {
 public:
  explicit Patch(Change& c) : c_(c) {}

  void read(std::string_view text) {
    while (!text.empty()) {
      const auto end = text.find('\n');
      line(text.substr(0, end));
      text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    end_of_file();
  }

 private:
  void line(std::string_view s) {
    if (s.starts_with("diff --git ")) {
      end_of_file();
      // "diff --git a/x b/x": without renames both are the same
      const auto both = s.substr(11);
      name_ = path_of(both.substr(0, both.size() / 2));
      is_open_ = true;
    } else if (!is_open_) {
      return;
    } else if (!body_ && s.starts_with("new file mode")) {
      came_ = true;
    } else if (!body_ && s.starts_with("deleted file mode")) {
      went_ = true;
    } else if (!body_ && s.starts_with("Binary files ")) {
      whole_ = true;
    } else if (s.starts_with("@@ ")) {
      body_ = true;
    } else if (body_ && s.starts_with('\\')) {  // the line above has no end
      for (auto* t : last_) {
        if (t != nullptr && t->ends_with('\n')) t->pop_back();
      }
    } else if (body_) {  // git may leave out the blank of an empty line
      code(s.empty() ? ' ' : s[0], s.substr(std::min<std::size_t>(1, s.size())));
    }
  }

  void code(char sign, std::string_view s) {
    last_[0] = last_[1] = last_[2] = nullptr;
    if (sign == ' ') {
      end_of_piece();
      ++old_, ++new_;
      last_[0] = &before_, last_[1] = &after_;
    } else {
      if (!piece_) {
        piece_ = Piece{};
        piece_->before = old_;
        piece_->from = new_;
      }
      if (sign == '-') {
        ++piece_->removed, ++old_;
        last_[0] = &before_;
      } else {
        ++added_, ++new_;
        last_[0] = &after_, last_[1] = &piece_->text;
      }
    }
    for (auto* t : last_) {
      if (t != nullptr) t->append(s).push_back('\n');
    }
  }

  void end_of_piece() {
    if (!piece_) return;
    auto& p = *piece_;
    p.file = name_;
    p.to = p.from + added_ - 1;
    if (added_ == 0) p.from = p.to = std::max(1, p.from - 1);
    p.shown = name_ + ":" + std::to_string(p.from) + lines_of(p.removed, added_);
    c_.pieces.push_back(std::move(p));
    piece_.reset();
    added_ = 0;
  }

  void end_of_file() {
    end_of_piece();
    if (is_open_) {
      Change::File f;
      if (!came_) f.before = before_;
      if (!went_) f.after = after_;
      f.whole = whole_ || came_ || went_;
      if (f.whole) std::erase_if(c_.pieces, [&](const Piece& p) { return p.file == name_; });
      // A file whose rights alone changed says nothing here.
      if (f.whole || f.before != f.after) c_.files.emplace(name_, std::move(f));
    }
    before_.clear(), after_.clear();
    is_open_ = body_ = came_ = went_ = whole_ = false;
    old_ = new_ = 1;
    for (auto*& t : last_) t = nullptr;
  }

  Change& c_;
  std::string name_, before_, after_;
  bool is_open_ = false, body_ = false, came_ = false, went_ = false, whole_ = false;
  int old_ = 1, new_ = 1, added_ = 0;
  std::optional<Piece> piece_;
  std::string* last_[3] = {nullptr, nullptr, nullptr};  // who got the last line
};

}  // namespace

Result<Change> change_since(const fs::path& root, const std::string& rev) {
  if (rev.empty() || rev.starts_with('-')) return fail("git", "a revision, not '" + rev + "'");
  const auto commit = git(root, {"rev-parse", "--verify", "--quiet", "--end-of-options", rev + "^{commit}"});
  if (!commit) return fail("git", "git knows no revision '" + rev + "' here");
  const std::string id(base::trim(*commit));
  const auto patch = git(root, {"diff", "--no-color", "--no-ext-diff", "--no-textconv", "--no-renames", "--relative", "--src-prefix=a/", "--dst-prefix=b/", "-U1000000", id, "--"});
  if (!patch) return std::unexpected(patch.error());
  const auto fresh = git(root, {"ls-files", "-z", "--others", "--exclude-standard"});
  if (!fresh) return std::unexpected(fresh.error());

  Change c;
  Patch(c).read(*patch);
  std::error_code ec;
  for (const auto& f : base::split(*fresh, '\0')) {
    if (!fs::is_regular_file(root / f, ec)) continue;
    c.files[f] = {std::nullopt, std::string(), true};
  }
  // What the program keeps for itself is in no copy; a link to a folder and a module of git are no text.
  std::erase_if(c.files, [&](const auto& f) { return f.first.starts_with(".karkas/") || (f.second.after && fs::is_directory(root / f.first, ec)); });
  std::erase_if(c.pieces, [&](const Piece& p) { return !c.files.contains(p.file); });
  for (auto& [name, f] : c.files) {
    if (!f.whole) continue;
    if (f.after) {
      auto text = base::read_file(root / name);
      if (!text) return std::unexpected(text.error());
      f.after = std::move(*text);
    }
    if (f.before) {
      auto text = git(root, {"show", "--no-textconv", id + ":./" + name});
      if (!text) return std::unexpected(text.error());
      f.before = std::move(*text);
    }
    Piece p;
    p.file = name;
    p.shown = name + (!f.before ? ": new" : !f.after ? ": gone" : ": another one");
    c.pieces.push_back(std::move(p));
  }
  std::ranges::stable_sort(c.pieces, {}, [](const Piece& p) { return std::pair(p.file, p.from); });
  return c;
}

std::optional<std::string> text_with(const Change& c, const std::string& file, const std::vector<std::size_t>& pieces) {
  const auto at = c.files.find(file);
  if (at == c.files.end()) return std::nullopt;
  const auto& f = at->second;
  std::vector<const Piece*> mine;
  for (const auto i : pieces) {
    if (c.pieces[i].file == file) mine.push_back(&c.pieces[i]);
  }
  if (f.whole) return mine.empty() ? f.before : f.after;
  std::ranges::sort(mine, {}, &Piece::before);
  std::string out;
  std::string_view rest = *f.before;
  int line = 1;
  auto next = [&]() -> std::string_view {
    const auto end = rest.find('\n');
    const auto s = rest.substr(0, end == std::string_view::npos ? rest.size() : end + 1);
    rest.remove_prefix(s.size());
    ++line;
    return s;
  };
  for (const auto* p : mine) {
    while (line < p->before && !rest.empty()) out += next();
    for (int i = 0; i < p->removed && !rest.empty(); ++i) (void)next();
    out += p->text;
  }
  out += rest;
  return out;
}

}  // namespace kk::build
