#include "kk/build/done.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <nlohmann/json.hpp>
#include <set>
#include <system_error>

#include "chats.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/project/state.hpp"
#include "kk/project/tickets.hpp"
#include "several.hpp"
#include "unfinished.hpp"

namespace kk::build {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr std::size_t kMostText = 3000;
constexpr std::int64_t kAtWork = 2 * 60 * 60;  // seconds: a chat that asked for something so lately is still at work

// The project as the snapshot has it, for as long as this lives.
struct Old {
  fs::path dir = base::private_folder("karkas-before");  // it may hold keys
  Old() = default;
  ~Old() {
    std::error_code ec;
    fs::remove_all(dir, ec);
  }
  Old(const Old&) = delete;
  Old& operator=(const Old&) = delete;
};

std::vector<Found::Test> with_blocks(const std::vector<std::string>& tests, const Standing& s) {
  std::vector<Found::Test> out;
  for (const auto& path : tests) {
    const auto it = std::ranges::find(s.files, path, &analysis::CodeFile::path);
    out.push_back({it == s.files.end() ? "" : it->block, path});
  }
  return out;
}

std::string cut_line(const std::string& text, std::size_t width) { return base::truncate_utf8(base::replace_all(text, "\n", " | "), width); }

// `most` lines of each kind, `width` bytes of each text.
std::string told(const Done& d, std::size_t most, std::size_t width) {
  auto out = d.missing.empty() ? std::string("DONE\n") : fmt::format("NOT DONE: {} thing{}\n", d.missing.size(), d.missing.size() == 1 ? "" : "s");
  for (auto from = d.missing.begin(); from != d.missing.end();) {
    const auto to = std::find_if(from, d.missing.end(), [&](const Missing& m) { return m.kind != from->kind; });
    const auto shown = std::min(from + static_cast<std::ptrdiff_t>(most), to);
    for (auto m = from; m != shown; ++m) out += fmt::format("- [{}] {}{}\n", m->kind, m->block.empty() ? "" : m->block + ": ", cut_line(m->text, width));
    if (shown != to) {
      std::vector<std::string> blocks;
      for (auto m = shown; m != to; ++m) {
        if (!m->block.empty() && !std::ranges::contains(blocks, m->block)) blocks.push_back(m->block);
      }
      out += fmt::format("- [{}] {} more{}\n", from->kind, to - shown, blocks.empty() ? "" : ", in " + several(blocks));
    }
    from = to;
  }
  for (const auto& n : d.notes) out += "note: " + cut_line(n, width) + "\n";
  return out;
}

}  // namespace

std::string work_began(const fs::path& root) {
  const auto chats = other_chats(root, {});
  const auto last = std::ranges::max_element(chats, {}, [](const auto& c) { return c.second.at; });
  const auto by_number = [](const std::string& id) { return std::pair(id.size(), id); };
  std::string out;
  for (auto it = chats.begin(); it != chats.end(); ++it) {
    const auto& c = it->second;
    if (c.began.empty() || (it != last && base::unix_now() - c.at > kAtWork)) continue;
    if (out.empty() || by_number(c.began) < by_number(out)) out = c.began;
  }
  if (!out.empty()) return out;
  const auto all = edit::snapshots(root);
  if (!all) return {};
  // Work that was handed on belongs to the one who handed it (docs/adr/0131), unless nobody did.
  auto newest = std::ranges::find_if(*all, [](const edit::Snapshot& s) { return s.back_to.empty() && s.chat != "hand"; });
  if (newest == all->end()) newest = std::ranges::find_if(*all, [](const edit::Snapshot& s) { return s.back_to.empty(); });
  return newest == all->end() ? std::string() : newest->id;
}

Result<Done> check_done(const fs::path& root_in, const project::Config& cfg, const std::string& since) {
  const auto root = base::normalize(root_in);
  const auto from = since.empty() ? work_began(root) : since;
  const auto now = standing(root);
  if (!now) {
    Done out;
    out.checked = true;
    out.missing.push_back({"errors", "", now.error().str()});
    out.at = base::unix_now();
    out.since = from;
    return out;
  }
  Found f;
  f.now = now->issues;
  Standing before;
  std::set<std::string> known_before;
  std::vector<std::string> recoded;  // the blocks with another code, not only another card
  std::vector<std::string> tested;   // those whose tests of the border are others
  bool other_program = false;        // more than cards and texts was changed
  if (!from.empty()) {
    const Old old;
    if (old.dir.empty()) return fail("done", "there is no folder for the project as it was: the folder for temporary files cannot be written");
    if (auto out = edit::write_out(root, from, old.dir); !out) return std::unexpected(out.error());
    // A project that began with this task has no cards before it.
    if (std::error_code ec; fs::exists(old.dir / "project.ksl", ec)) {
      if (auto was = standing(old.dir, project::karkas_dir(root) / "index.db")) before = std::move(*was);
    }
    f.before = before.issues;
    if (const auto bugs = project::open_bugs(project::TicketStore(old.dir), before.schema)) {
      for (const auto& [block, list] : *bugs) known_before.insert(block);
    }
    for (const auto& i : now->imported_calls) {  // what the work took away: a card read from code may name more than is found in it
      const auto* was = before.schema.find(i.block);
      const auto same = [&](const project::Issue& x) { return x.block == i.block && x.message == i.message; };
      if (was != nullptr && was->external() && std::ranges::none_of(before.imported_calls, same)) f.now.push_back(i);
    }
    const auto changed = edit::changed_since(root, from);
    if (!changed) return std::unexpected(changed.error());
    auto files = changed->added;
    files.insert(files.end(), changed->edited.begin(), changed->edited.end());
    files.insert(files.end(), changed->removed.begin(), changed->removed.end());
    f.changed = blocks_of(files, *now, before);
    for (const auto& path : files) {
      const auto it = std::ranges::find(now->files, path, &analysis::CodeFile::path);
      const auto* b = it == now->files.end() ? nullptr : now->schema.find(it->block);
      if (b != nullptr && b->box == project::Box::Open) f.in_box.push_back(path);
    }
    std::ranges::sort(f.in_box);
    std::erase_if(files, [](const std::string& path) { return path.ends_with("block.ksl"); });
    recoded = blocks_of(files, *now, before);
    other_program = std::ranges::any_of(files, [](const std::string& path) { return edit::is_of_the_program(path); });
    for (const auto& b : now->schema.blocks) {
      if (std::ranges::any_of(files, [&](const std::string& path) { return path.starts_with("tests/border/" + b.id + "/"); })) tested.push_back(b.id);
    }
  } else {
    for (const auto& b : now->schema.blocks) f.changed.push_back(b.id);
    std::ranges::sort(f.changed);
  }
  f.building = std::ranges::any_of(now->written, [&](const std::string& id) { return !before.written.contains(id) && !moved_from(before, *now, id); });
  f.unwritten = unwritten(*now);
  f.no_tests = without_tests(*now);
  f.idle_tests = idle_tests(*now);
  project::TicketStore tickets(root);
  if (const auto bugs = project::open_bugs(tickets, now->schema)) {
    // A ticket written during the work excuses nothing the work touched.
    const auto touched = [&](const std::string& block) { return std::ranges::any_of(f.changed, [&](const std::string& c) { return c == block || project::Schema::is_under(c, block); }); };
    for (const auto& [block, list] : *bugs) {
      if (from.empty() || known_before.contains(block) || !touched(block)) f.known.push_back(block);
    }
  }
  const auto print = sources_print(*now);
  TestService tests(root, cfg);
  auto run = tests.check_project();
  if (!run) return std::unexpected(run.error());
  f.tests = std::move(*run);
  f.left_out = with_blocks(f.tests.tests_left_out, *now);
  if (f.tests.build_ok && f.tests.cut.empty()) {
    f.look = look_at(now->schema, cfg);
    // A piece stands on other code: with its own untouched it may still behave in another way.
    auto asked = recoded;
    for (const auto& b : now->schema.blocks) {
      if (other_program && b.border && !b.border->command.empty() && !std::ranges::contains(asked, b.id)) asked.push_back(b.id);
    }
    auto borders = check_borders(root, from, asked);
    if (!borders) return std::unexpected(borders.error());
    for (auto& b : *borders) {
      const bool mine = std::ranges::contains(f.changed, b.block) || std::ranges::contains(tested, b.block);
      if (mine || b.is == AtBorder::Changed) f.borders.push_back(std::move(b));
      else if (b.is != AtBorder::Same) f.mute_borders.push_back(b.block);
    }
  }
  auto out = judge(f);
  if (sources_print(*now) != print) out.missing.insert(out.missing.begin(), {"build", "", "files changed during the check, run it again"});
  out.since = from;
  if (from.empty()) out.notes.emplace_back("there is no snapshot of the project before this task, so everything counts as new");
  if (auto fp = edit::fingerprint(root)) out.fingerprint = *fp;
  out.at = base::unix_now();
  return out;
}

std::string to_json(const Done& d) {
  json missing = json::array();
  for (const auto& m : d.missing) missing.push_back({{"kind", m.kind}, {"block", m.block}, {"text", m.text}});
  return json{{"ok", d.ok()}, {"checked", d.checked}, {"missing", missing}, {"notes", d.notes}, {"since", d.since}, {"fingerprint", d.fingerprint}, {"ask", d.ask}, {"at", d.at}}
      .dump(2, ' ', false, json::error_handler_t::replace);
}

VoidResult save_done(const fs::path& root, const Done& d) { return base::write_file(done_file(root), to_json(d) + "\n"); }

fs::path done_file(const fs::path& root) { return project::karkas_dir(root) / "cache" / "done.json"; }

std::optional<Done> last_done(const fs::path& root) {
  const auto text = base::read_file(done_file(root));
  if (!text) return std::nullopt;
  try {
    const auto j = json::parse(*text);
    Done d;
    for (const auto& m : j.at("missing")) d.missing.push_back({m.at("kind"), m.at("block"), m.at("text")});
    d.notes = j.at("notes").get<std::vector<std::string>>();
    d.since = j.at("since");
    d.fingerprint = j.at("fingerprint");
    d.ask = j.at("ask");
    d.at = j.at("at");
    d.checked = j.at("checked");
    return d;
  } catch (const json::exception&) {
    return std::nullopt;
  }
}

std::string to_text(const Done& d) {
  std::string out;
  // A hundred of one kind must not hide another: as much of each kind as all of them have room for.
  for (const std::size_t most : {4, 2, 1}) {
    for (const std::size_t width : {400, 200, 120}) {
      if (out = told(d, most, width); out.size() <= kMostText) return out;
    }
  }
  return base::truncate_utf8(out, kMostText - 1) + "\n";
}

}  // namespace kk::build
