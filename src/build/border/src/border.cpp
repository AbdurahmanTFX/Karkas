#include "kk/build/border.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fmt/format.h>
#include <map>
#include <nlohmann/json.hpp>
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

// What a person accepts: the code of the block with these tests.
std::string print_of_behaviour(const fs::path& root, const project::Block& b) { return base::xxh3_hex(print_of_test(root, b) + print_of(root, b.file_list())); }

json read_json(const fs::path& file) {
  const auto text = base::read_file(file);
  auto j = text ? json::parse(*text, nullptr, false) : json::object();
  return j.is_object() ? j : json::object();
}

// The code of a snapshot, laid out once and kept until another one is asked for.
Result<fs::path> code_before(const fs::path& root, const std::string& since) {
  const auto folder = old_folder(root);
  const auto dir = folder / since;
  std::error_code ec;
  if (fs::exists(folder / (since + ".json"), ec)) return dir;
  for (const auto& old : fs::directory_iterator(folder, ec)) {
    if (old.path().filename() != "accepted.json") {
      std::error_code each;
      fs::remove_all(old.path(), each);
    }
  }
  if (auto out = edit::write_out(root, since, dir); !out) return std::unexpected(out.error());
  for (const char* installed : {"node_modules", ".venv", "venv"}) {  // in no snapshot, and a command may need them
    std::error_code none;
    if (fs::is_directory(root / installed, none) && !fs::exists(dir / installed, none)) fs::create_directory_symlink(root / installed, dir / installed, none);
  }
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
};

Result<Ran> run_there(const fs::path& where, std::string command, std::chrono::milliseconds patience) {
  const auto out = base::private_folder("karkas-border");
  if (out.empty()) return fail("border", "the folder for temporary files cannot be written");
  command = base::replace_all(command, "{out}", out.generic_string());
  auto r = base::run({.argv = base::shell_argv(command), .cwd = where, .timeout = patience, .no_core = true});
  std::error_code ec;
  fs::remove_all(out, ec);
  if (!r) return std::unexpected(r.error());
  auto said = std::string(base::trim(r->output));
  if (said.size() > kMostOutput) said = "..." + said.substr(said.size() - kMostOutput);
  if (r->timed_out) said = fmt::format("it was not done after {} s{}{}", std::max<std::int64_t>(patience.count() / 1000, 1), said.empty() ? "" : ": ", said);
  else if (!r->ok() && said.empty()) said = fmt::format("exit code {}", r->exit_code);
  return Ran{r->ok(), std::move(said)};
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
      const auto known = old_folder(root) / (since + ".json");
      auto answers = read_json(known);
      const auto print = print_of_test(root, *b);
      Ran before;
      if (const auto it = answers.find(id); it != answers.end() && it->value("print", "") == print) {
        before = {it->value("ok", false), it->value("output", "")};
      } else {
        if (auto laid = lay_tests(root, *old, id); !laid) return std::unexpected(laid.error());
        auto r = run_there(*old, b->border->command, patience);
        if (!r) return std::unexpected(r.error());
        before = std::move(*r);
        answers[id] = {{"print", print}, {"ok", before.ok}, {"output", before.output}};
        (void)base::write_file(known, answers.dump(1, ' ', false, json::error_handler_t::replace) + "\n");  // else it is asked again
      }
      if (!before.ok) {
        s.is = AtBorder::BadTest;
        s.output = before.output;
      } else {
        const auto now = run_there(root, b->border->command, patience);
        if (!now) return std::unexpected(now.error());
        s.is = now->ok ? AtBorder::Same : AtBorder::Changed;
        s.output = now->output;
        s.accepted = !now->ok && read_json(old_folder(root) / "accepted.json").value(id, "") == print_of_behaviour(root, *b);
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
  const auto file = old_folder(root) / "accepted.json";
  auto all = read_json(file);
  all[block] = print_of_behaviour(root, *b);
  return base::write_file(file, all.dump(1) + "\n");
}

}  // namespace kk::build
