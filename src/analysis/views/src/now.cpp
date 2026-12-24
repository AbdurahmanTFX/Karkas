// The digest "where the work stands" (docs/adr/0087): what the program knows (cards, index, tickets, changes) and the
// lines of .karkas/now.ksl, within kNowBytes.
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <set>

#include "kk/analysis/code_files.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/now.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::analysis {

namespace {

// What gives way first when the digest is too long.
enum class Weight { Keep, Own, Done, Again };  // Own: decided, tried; Again: can be asked for again

struct Line {
  std::string key, text;
  Weight weight = Weight::Keep;
};

std::string cut(std::string_view text, std::size_t max) {
  auto line = base::join(base::split_ws(text), " ");
  return line.size() <= max ? line : base::truncate_utf8(line, max - 3) + "...";
}

// "a, b, c +2"
std::string some(const std::vector<std::string>& names, std::size_t max) {
  std::vector<std::string> shown(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(std::min(max, names.size())));
  auto out = base::join(shown, ", ");
  return names.size() > max ? out + fmt::format(" +{}", names.size() - max) : out;
}

std::string top_of(const std::string& id) { return id.substr(0, id.find('.')); }

struct Tests {
  int pass = 0, total = 0;
  std::vector<std::string> failing, old;
  std::vector<std::string> failures;  // "gallery unit: shows the picture (gallery_test.js:12)"
};

Tests tests_of(const Snapshot& s) {
  Tests t;
  for (const auto& r : s.tests) {
    const int pass = r.contract.pass + r.unit.pass + r.integration.pass;
    const int total = r.contract.total + r.unit.total + r.integration.total;
    t.pass += pass;
    t.total += total;
    if (!r.fresh) t.old.push_back(r.block);
    if (pass == total && !r.build_failed) continue;
    t.failing.push_back(r.block);
    if (!r.fresh) continue;
    for (const auto& f : r.failures) {
      if (!f.empty()) t.failures.push_back(r.block + " " + f);
    }
  }
  return t;
}

std::string state_text(const Snapshot& s, const Tests& t, int errors, int warnings, bool notes_project) {
  std::map<std::string, std::vector<std::string>> by_status;
  int leaves = 0;
  for (const auto& b : s.blocks) {
    if (b.kind == "group") continue;
    ++leaves;
    by_status[b.status == "passing" ? "ok" : b.status].push_back(b.id);
  }
  std::vector<std::string> parts;
  for (const auto& [status, ids] : by_status) {
    const bool fine = status == "ok" || status == "implemented" || ids.size() == static_cast<std::size_t>(leaves);
    parts.push_back(fmt::format("{} {}{}", ids.size(), status, fine ? "" : " (" + some(ids, 5) + ")"));
  }
  std::string out = leaves == 0 ? std::string("no blocks yet") : fmt::format("{} blocks: {}", leaves, base::join(parts, ", "));
  out += fmt::format("; check {} errors", errors);
  if (warnings > 0) out += fmt::format(", {} warnings", warnings);
  if (notes_project) return out;
  if (t.total == 0 && t.failing.empty()) return out + "; tests not run";
  out += fmt::format("; tests {}/{}", t.pass, t.total);
  if (!t.failing.empty()) out += " (failing: " + some(t.failing, 5) + ")";
  if (!t.old.empty()) out += " (older than the code of " + some(t.old, 5) + ")";
  return out;
}

// "open bug at=theme waits=T-0003: a picture is cut"
std::string ticket_text(const project::Ticket& t, const project::TicketStore& store) {
  std::string at = t.scope.value;
  for (const auto& e : t.trail) {
    if (e.type == project::TrailEntry::Type::Level && !e.get("at").empty() && e.get("at") != "root") at = e.get("at");
  }
  std::string out = fmt::format("{} {} {}", t.id, t.status.value, t.kind.value);
  if (!at.empty()) out += " at=" + at;
  if (auto needs = project::open_needs(t, store); !needs.empty()) out += " waits=" + base::join(needs, ",");
  return out + ": " + cut(t.symptom.value.empty() ? t.task.value : t.symptom.value, 200);
}

// What failed in a ticket, from its trail: the reason of the step, else the fact that follows it.
std::vector<std::string> failed_in(const project::Ticket& t) {
  std::vector<std::string> out;
  for (std::size_t i = 0; i < t.trail.size(); ++i) {
    const auto& e = t.trail[i];
    if (e.type != project::TrailEntry::Type::Level) continue;
    const auto outcome = e.get("outcome");
    if (outcome != "failed" && outcome != "escalated" && outcome != "not_here") continue;
    auto why = e.get("why");
    if (why.empty() && i + 1 < t.trail.size() && t.trail[i + 1].type == project::TrailEntry::Type::Fact) why = t.trail[i + 1].text;
    if (why.empty()) continue;
    out.push_back(cut(fmt::format("{} {}: {}", t.id, e.get("at"), why), project::kNowLineBytes));
  }
  if (out.size() > 2) out.erase(out.begin(), out.end() - 2);
  return out;
}

std::vector<project::Change> pending_changes(const fs::path& root) {
  std::vector<project::Change> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(root / ".karkas" / "changes", ec)) {
    if (e.path().extension() != ".ksl") continue;
    auto text = base::read_file(e.path());
    if (!text) continue;
    auto c = project::parse_change_text(*text, base::rel_str(root, e.path()));
    if (c && c->status.value == "pending") out.push_back(std::move(*c));
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
  return out;
}

// The files of the blocks written after `since`, newest first.
std::vector<std::string> changed_files(const fs::path& root, const project::Schema& schema, std::int64_t since) {
  std::vector<std::pair<std::int64_t, std::string>> found;
  for (const auto& f : collect_code_files(schema)) {
    std::error_code ec;
    auto t = fs::last_write_time(root / f.path, ec);
    if (ec) continue;
    auto at = std::chrono::duration_cast<std::chrono::seconds>(
                  std::chrono::clock_cast<std::chrono::system_clock>(t).time_since_epoch())
                  .count();
    if (at > since) found.emplace_back(-at, f.path);
  }
  std::sort(found.begin(), found.end());
  std::vector<std::string> out;
  for (auto& [_, path] : found) out.push_back(std::move(path));
  return out;
}

struct TopBlock {
  std::string id, purpose;
  std::vector<std::string> to;  // the blocks its links lead to, use links left out
};

std::vector<TopBlock> top_blocks(const Snapshot& s) {
  std::map<std::string, std::set<std::string>> to;
  for (const auto& l : s.links) {
    const auto a = top_of(l.src_block);
    const auto b = top_of(l.dst_block);
    if (l.kind != "use" && !a.empty() && !b.empty() && a != b) to[a].insert(b);
  }
  std::vector<TopBlock> out;
  for (const auto& id : s.children_of("")) {
    const auto* b = s.block(id);
    if (b == nullptr) continue;
    TopBlock t{id, b->purpose, {}};
    if (b->kind == "group") {
      std::vector<std::string> names;
      for (const auto& c : s.children_of(id)) names.push_back(c.substr(id.size() + 1));
      t.purpose += " (" + some(names, 12) + ")";
    }
    for (const auto& x : s.top_level) {
      if (to[id].contains(x)) t.to.push_back(x);
    }
    out.push_back(std::move(t));
  }
  return out;
}

enum class Map { Full, Names, Count };

std::string map_text(const std::vector<TopBlock>& blocks, Map how) {
  if (blocks.empty()) return {};
  if (how == Map::Count) return fmt::format("blocks  {}, kk_overview (karkas view) shows them\n", blocks.size());
  std::string out;
  if (how == Map::Names) {
    std::vector<std::string> names;
    for (const auto& b : blocks) names.push_back(b.to.empty() ? b.id : b.id + " -> " + base::join(b.to, ", "));
    return "blocks  " + base::join(names, "; ") + "\n";
  }
  std::size_t width = 0;
  for (const auto& b : blocks) width = std::max(width, b.id.size());
  for (const auto& b : blocks) {
    out += base::pad_right(b.id, width + 1) + b.purpose + (b.to.empty() ? "" : "  -> " + base::join(b.to, ", ")) + "\n";
  }
  return "--- blocks\n" + out;
}

}  // namespace

std::string Views::now(bool beside_overview) {
  auto s = idx_.snapshot();
  const auto found = idx_.issues();
  const bool notes_project = idx_.schema() != nullptr && project::is_notes_project(idx_.schema()->project);
  const auto tests = tests_of(s);
  auto own = project::load_now(idx_.root()).value_or(project::NowNotes{});
  project::TicketStore store(idx_.root());
  const auto tickets = store.list().value_or(std::vector<project::Ticket>{});
  const auto waits = pending_changes(idx_.root());

  std::vector<Line> lines;
  std::string next;  // what the program itself would do next: said only when nobody wrote a next step
  auto or_next = [&next](std::string text) {
    if (next.empty()) next = std::move(text);
  };

  if (!s.idea.empty() && !beside_overview) lines.push_back({"goal", cut(s.idea, project::kNowLineBytes)});
  if (idx_.schema() != nullptr) {
    for (const auto& r : idx_.schema()->project.rules) lines.push_back({"rule", cut(r.text, project::kNowLineBytes), Weight::Again});
  }
  int errors = 0;
  int warnings = 0;
  for (const auto& i : found) ++(i.severity == 'E' ? errors : warnings);
  lines.push_back({"state", state_text(s, tests, errors, warnings, notes_project)});

  constexpr std::size_t kWaits = 3;
  for (std::size_t i = 0; i < waits.size() && i < kWaits; ++i) {
    const auto& c = waits[i];
    lines.push_back({"waits", fmt::format("{} for the user's approval: {}", c.id, cut(c.reason.value, 160))});
    or_next(fmt::format("the user looks at {} and approves it (karkas approve {})", c.id, c.id));
  }
  if (waits.size() > kWaits) lines.push_back({"waits", fmt::format("{} more (kk_changes)", waits.size() - kWaits)});
  if (s.blocks.empty()) or_next("the first design: karkas design \"<idea>\"");
  if (errors > 0) or_next("the errors of the check (kk_check)");
  if (!tests.failing.empty()) or_next("the failing tests of " + some(tests.failing, 5));

  // Tickets: the newest first, what is closed only as the last thing that was done.
  std::set<std::string> closed;
  std::vector<const project::Ticket*> open;
  std::vector<Line> last_closed;
  for (auto it = tickets.rbegin(); it != tickets.rend(); ++it) {
    if (it->status.value != "closed") {
      open.push_back(&*it);
      continue;
    }
    closed.insert(it->id);
    if (last_closed.size() < 2) {
      last_closed.push_back({"closed", it->id + " " + cut(it->symptom.value.empty() ? it->task.value : it->symptom.value, 160), Weight::Again});
    }
  }
  constexpr std::size_t kTickets = 5;
  std::vector<Line> tried;
  for (std::size_t i = 0; i < open.size() && i < kTickets; ++i) {
    lines.push_back({"ticket", ticket_text(*open[i], store)});
    // Oldest first, as the lines of now.ksl: the oldest gives way first.
    std::vector<Line> failed;
    for (auto& f : failed_in(*open[i])) failed.push_back({"tried", std::move(f), Weight::Own});
    tried.insert(tried.begin(), failed.begin(), failed.end());
  }
  if (open.size() > kTickets) lines.push_back({"ticket", fmt::format("{} more (kk_ready)", open.size() - kTickets)});
  if (auto graph = project::ticket_graph(tickets, idx_.schema()); !graph.ready.empty()) {
    or_next(fmt::format("{} (karkas ticket run {}, kk_ticket_run)", graph.ready.front(), graph.ready.front()));
  }
  lines.insert(lines.end(), last_closed.rbegin(), last_closed.rend());

  // A line about a ticket that closed since is out of date; a decision is not.
  auto out_of_date = [&closed](const std::string& text) {
    return std::any_of(closed.begin(), closed.end(), [&](const std::string& id) { return base::contains(text, id); });
  };
  for (const auto& t : own.decided) lines.push_back({"decided", t, Weight::Own});
  lines.insert(lines.end(), tried.begin(), tried.end());
  for (const auto& t : own.tried) {
    if (!out_of_date(t)) lines.push_back({"tried", t, Weight::Own});
  }
  for (const auto& t : own.done) lines.push_back({"done", t, Weight::Done});
  if (!own.next.empty() && !out_of_date(own.next)) next = own.next;
  if (!next.empty()) lines.push_back({"next", next});

  constexpr int kSee = 3;
  int seen = 0;
  for (const auto& i : found) {
    if (i.severity == 'E' && ++seen <= kSee) lines.push_back({"see", fmt::format("{}:{} {} {}", i.loc.file, i.loc.line, i.code, cut(i.message, 120)), Weight::Again});
  }
  seen = 0;
  for (const auto& f : tests.failures) {
    if (++seen <= kSee) lines.push_back({"see", cut(f, 160), Weight::Again});
  }
  if (idx_.schema() != nullptr && own.since > 0) {
    if (auto files = changed_files(idx_.root(), *idx_.schema(), own.since); !files.empty()) lines.push_back({"changed", some(files, 6), Weight::Again});
  }

  const auto blocks = beside_overview ? std::vector<TopBlock>{} : top_blocks(s);
  Map map = Map::Full;
  int dropped = 0;
  auto text = [&] {
    std::string out = "@now " + s.project + "\n";
    for (const auto& l : lines) out += base::pad_right(l.key, 8) + l.text + "\n";
    if (dropped > 0) out += fmt::format("more    {} older lines in .karkas/now.ksl\n", dropped);
    return out + map_text(blocks, map);
  };
  // The oldest line of a weight goes; of decided and tried the longer list gives.
  auto drop = [&](Weight w) {
    std::string key;
    if (w == Weight::Own) {
      auto n = [&](std::string_view k) { return std::count_if(lines.begin(), lines.end(), [&](const Line& l) { return l.key == k; }); };
      key = n("tried") > n("decided") ? "tried" : "decided";
    }
    auto it = std::find_if(lines.begin(), lines.end(), [&](const Line& l) { return l.weight == w && (key.empty() || l.key == key); });
    if (it == lines.end()) return false;
    lines.erase(it);
    if (w == Weight::Own) ++dropped;
    return true;
  };
  auto out = text();
  auto fits = [&] { return (out = text()).size() <= kNowBytes; };
  if (!fits()) map = Map::Names;
  for (Weight w : {Weight::Again, Weight::Done}) {
    while (!fits() && drop(w)) {
    }
  }
  if (!fits()) map = Map::Count;
  while (!fits() && drop(Weight::Own)) {
  }
  return out.size() <= kNowBytes ? out : base::truncate_utf8(out, kNowBytes);
}

}  // namespace kk::analysis
