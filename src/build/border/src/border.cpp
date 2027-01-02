#include "kk/build/border.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fmt/format.h>
#include <map>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/base/hash.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr std::size_t kMostOutput = 1500;

// Outside of the project, beside its snapshots: what is written there is no work of anybody.
fs::path old_folder(const fs::path& root) {
  const auto store = edit::snapshot_folder(root);
  return store.parent_path().parent_path() / "old" / store.filename();
}

fs::path tests_of(const std::string& block) { return fs::path("tests") / "border" / block; }

// The text of every file below, with its path; "" when there is none.
std::string print_of(const fs::path& root, const std::vector<std::string>& files) {
  std::vector<std::pair<std::string, std::string>> items;
  for (const auto& f : files) items.emplace_back(f, base::xxh3_hex(base::read_file(root / f).value_or("")));
  return items.empty() ? std::string() : base::combine_hashes(std::move(items));
}

std::vector<std::string> files_below(const fs::path& root, const fs::path& folder) {
  std::vector<std::string> out;
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(root / folder, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (it->is_directory(ec) && it->path().filename() == "__pycache__") it.disable_recursion_pending();
    else if (it->is_regular_file(ec)) out.push_back(base::rel_str(root, it->path()));
  }
  std::ranges::sort(out);
  return out;
}

std::string print_of_test(const fs::path& root, const project::Block& b) { return base::xxh3_hex(b.border->command + "\n" + print_of(root, files_below(root, tests_of(b.id)))); }

json read_json(const fs::path& file) {
  const auto text = base::read_file(file);
  auto j = text ? json::parse(*text, nullptr, false) : json::object();
  return j.is_object() ? j : json::object();
}

// "" for anything that is no text: these files lie where anybody may write.
std::string text_in(const json& j, const std::string& key) {
  const auto it = j.is_object() ? j.find(key) : j.end();
  return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

json entry_of(const fs::path& file, const std::string& block) {
  const auto all = read_json(file);
  const auto it = all.find(block);
  return it != all.end() && it->is_object() ? *it : json::object();
}

VoidResult keep_entry(const fs::path& file, const std::string& block, const json& entry) {
  auto all = read_json(file);
  all[block] = entry;
  return base::write_file(file, all.dump(1, ' ', false, json::error_handler_t::replace) + "\n");
}

// Another behaviour as it was seen: of which code, by which test, with what in the project beside it, and what the test said.
json behaviour_of(const fs::path& root, const project::Block& b, const std::string& output) {
  static const std::regex time(R"(\d+([.,]\d+)?\s*(ms|s|sec|secs|seconds)\b)"), address("0x[0-9a-fA-F]+");
  return {{"code", print_of(root, b.file_list())},
          {"test", print_of_test(root, b)},
          {"program", edit::fingerprint(root).value_or("")},
          {"said", std::regex_replace(std::regex_replace(output, time, "T"), address, "0x")}};
}

// A person accepted this code. What the test says is another matter once something the code uses was changed; when the test itself passes
// now, it was changed to what was accepted.
bool covers(const json& accepted, const json& now, bool passes) {
  const auto same = [&](const char* key) { return !text_in(now, key).empty() && text_in(accepted, key) == text_in(now, key); };
  return same("code") && (passes || (same("test") && (same("program") || same("said"))));
}

// The code of a snapshot, laid out once and kept until another one is asked for.
Result<fs::path> code_before(const fs::path& root, const std::string& since) {
  const auto folder = old_folder(root);
  const auto dir = folder / since;
  std::error_code ec;
  const auto lead = [&] {
    for (const char* installed : {"node_modules", ".venv", "venv"}) {  // in no snapshot, and a command may need them
      std::error_code none;
      if (fs::is_directory(root / installed, none) && !fs::exists(dir / installed, none)) fs::create_directory_symlink(root / installed, dir / installed, none);
    }
  };
  if (fs::exists(folder / (since + ".json"), ec)) {
    lead();
    return dir;
  }
  for (const auto& old : fs::directory_iterator(folder, ec)) {
    if (old.path().filename() != "accepted.json" && old.path().filename() != "seen.json") {
      std::error_code each;
      fs::remove_all(old.path(), each);
    }
  }
  if (auto out = edit::write_out(root, since, dir); !out) return std::unexpected(out.error());
  lead();
  if (auto kept = base::write_file(folder / (since + ".json"), "{}\n"); !kept) return std::unexpected(kept.error());
  return dir;
}

VoidResult lay_tests(const fs::path& root, const fs::path& old, const std::string& block) {
  std::error_code ec;
  fs::remove_all(old / tests_of(block), ec);
  for (const auto& f : files_below(root, tests_of(block))) {
    fs::create_directories((old / f).parent_path(), ec);
    if (!fs::copy_file(root / f, old / f, fs::copy_options::overwrite_existing, ec)) return fail("border", fmt::format("{} cannot be copied to {}: {}", f, old.string(), ec.message()));
  }
  return {};
}

struct Ran {
  bool ok = false;
  std::string output;
  bool late = false;  // it was not done in time
};

Result<Ran> run_there(const fs::path& where, std::string command, std::chrono::milliseconds patience) {
  const auto out = base::private_folder("karkas-border");
  if (out.empty()) return fail("border", "the folder for temporary files cannot be written");
  command = base::replace_all(command, "{out}", out.generic_string());
  auto r = base::run({.argv = base::shell_argv(command), .cwd = where, .timeout = patience, .no_core = true});
  std::error_code ec;
  fs::remove_all(out, ec);
  if (!r) return std::unexpected(r.error());
  auto said = base::replace_all(std::string(base::trim(r->output)), out.generic_string(), "{out}");
  if (said.size() > kMostOutput) said = "..." + said.substr(said.size() - kMostOutput);
  if (r->timed_out) said = fmt::format("it was not done after {} s{}{}", std::max<std::int64_t>(patience.count() / 1000, 1), said.empty() ? "" : ": ", said);
  else if (!r->ok() && said.empty()) said = fmt::format("exit code {}", r->exit_code);
  return Ran{r->ok(), std::move(said), r->timed_out};
}

// The files of the piece in the old code hold nothing any language can read, for as long as this lives. Not taken away: a build would go on
// with what it made of them before, and a newer file it reads again.
class Broken {
 public:
  Broken(const fs::path& old, const std::set<std::string>& files) : aside_(old.parent_path() / "aside") {
    std::error_code ec;
    const auto inside = fs::canonical(old, ec).generic_string() + "/";
    fs::create_directories(aside_, ec);
    for (const auto& f : files) {
      const auto at = old / f;
      if (!fs::is_regular_file(fs::symlink_status(at, ec)) || !(fs::canonical(at.parent_path(), ec).generic_string() + "/").starts_with(inside)) continue;
      const auto kept = aside_ / std::to_string(files_.size());
      fs::rename(at, kept, ec);
      if (ec) continue;
      files_.emplace_back(at, kept);
      (void)base::write_file(at, ")]}>\n");
    }
  }
  ~Broken() {
    std::error_code ec;
    for (const auto& [at, kept] : files_) {
      fs::rename(kept, at, ec);
      fs::last_write_time(at, fs::file_time_type::clock::now(), ec);
    }
    fs::remove_all(aside_, ec);
  }
  Broken(const Broken&) = delete;
  Broken& operator=(const Broken&) = delete;

 private:
  fs::path aside_;
  std::vector<std::pair<fs::path, fs::path>> files_;
};

// The test of the piece in the code as it was: whether it passes there, and fails once the piece is broken.
Result<BorderState> ask_old(const fs::path& root, const fs::path& old, const fs::path& marker, const project::Block& b, std::chrono::milliseconds patience) {
  BorderState s{b.id};
  const auto began = std::chrono::steady_clock::now();
  const auto whole = run_there(old, b.border->command, patience);
  if (!whole) return std::unexpected(whole.error());
  if (!whole->ok) {
    s.output = whole->output;
    s.is = AtBorder::NoRun;
    if (whole->late) return s;
    const auto now = run_there(root, b.border->command, patience);
    if (!now) return std::unexpected(now.error());
    if (now->ok) s.is = AtBorder::BadTest;
    return s;
  }
  const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began);
  std::set<std::string> files;
  for (const auto& f : b.file_list()) files.insert(f);
  if (const auto before = project::load_schema(old)) {
    if (const auto* was = before->find(b.id)) {
      for (const auto& f : was->file_list()) files.insert(f);
    }
  }
  std::error_code ec;
  fs::remove(marker, ec);  // whoever ends this program now leaves broken files: without the marker the code is laid out anew
  const auto broken = [&] {
    const Broken without(old, files);
    return run_there(old, b.border->command, std::min(patience, 2 * took + std::chrono::seconds(5)));
  }();
  if (!broken) return std::unexpected(broken.error());
  s.is = broken->ok ? AtBorder::Blind : AtBorder::Same;
  return s;
}

}  // namespace

Result<std::vector<BorderState>> check_borders(const fs::path& root_in, const std::string& since, const std::vector<std::string>& blocks, std::chrono::milliseconds patience) {
  const auto root = base::normalize(root_in);
  const auto schema = project::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  std::vector<BorderState> out;
  for (const auto& id : blocks) {
    const auto* b = schema->find(id);
    if (b == nullptr || !b->border) continue;
    BorderState s{id};
    if (!b->border->why_none.empty()) {
      s.is = AtBorder::NotCovered;
      s.output = b->border->why_none;
    } else if (b->border->command.empty()) {
      s.is = AtBorder::NoTest;
    } else if (since.empty()) {
      s.is = AtBorder::NotCovered;
      s.output = "there is no snapshot of the code before this task";
    } else {
      const auto old = code_before(root, since);
      if (!old) return std::unexpected(old.error());
      const auto folder = old_folder(root);
      const auto known = folder / (since + ".json");
      const auto answers = read_json(known);
      const auto print = print_of_test(root, *b);
      s.is = AtBorder::Same;
      if (text_in(answers, id) != print) {  // only what passed there and tells the piece is kept: the reason of another answer may be gone the next time
        if (auto laid = lay_tests(root, *old, id); !laid) return std::unexpected(laid.error());
        auto asked = ask_old(root, *old, known, *b, patience);
        if (!asked) return std::unexpected(asked.error());
        s = std::move(*asked);
        auto kept = answers;
        if (s.is == AtBorder::Same) kept[id] = print;
        (void)base::write_file(known, kept.dump(1, ' ', false, json::error_handler_t::replace) + "\n");  // else it is asked again
      }
      if (s.is == AtBorder::Same) {
        const auto now = run_there(root, b->border->command, patience);
        if (!now) return std::unexpected(now.error());
        s.is = now->ok ? AtBorder::Same : AtBorder::Changed;
        s.output = now->output;
      }
      if (s.is == AtBorder::Changed || s.is == AtBorder::BadTest) {
        const auto seen = behaviour_of(root, *b, s.output);
        s.accepted = covers(entry_of(folder / "accepted.json", id), seen, s.is == AtBorder::BadTest);
        if (s.is == AtBorder::Changed) (void)keep_entry(folder / "seen.json", id, seen);
      }
    }
    out.push_back(std::move(s));
  }
  return out;
}

VoidResult accept_border(const fs::path& root_in, const std::string& block) {
  const auto root = base::normalize(root_in);
  const auto schema = project::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  const auto* b = schema->find(block);
  if (b == nullptr) return fail("border", fmt::format("there is no block {}", block));
  if (!b->border || b->border->command.empty()) return fail("border", fmt::format("{} has no test of its border, there is nothing to accept", block));
  const auto folder = old_folder(root);
  const auto seen = entry_of(folder / "seen.json", block);
  if (text_in(seen, "code").empty()) return fail("border", fmt::format("karkas done has seen no other behaviour of {} than before, there is nothing to accept", block));
  if (text_in(seen, "code") != print_of(root, b->file_list())) return fail("border", fmt::format("the code of {} is another one than karkas done has seen, let it look again", block));
  return keep_entry(folder / "accepted.json", block, seen);
}

}  // namespace kk::build
