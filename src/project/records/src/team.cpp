// Team mode (docs/adr/0065).
#include "kk/project/team.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <set>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/ksl.hpp"
#include "kk/project/model.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"

namespace kk::project {

namespace fs = std::filesystem;

namespace {

Result<Record> one_record(std::string_view text, std::string_view file, std::string_view kind, std::string_view code) {
  auto recs = parse_records(text, file);
  if (!recs) return fail(std::string(code), recs.error().message, recs.error().loc);
  if (recs->size() != 1 || (*recs)[0].kind != kind) {
    return fail(std::string(code), fmt::format("the file holds one @{} record", kind), SourceLoc{std::string(file), 1, 1});
  }
  return (*recs)[0];
}

std::vector<std::string> words(std::string_view s) { return base::split_ws(s); }

// A JSON string literal (core has no JSON library: nlohmann stays out of its headers and sources).
std::string json_quote(std::string_view s) {
  std::string out = "\"";
  for (char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\t': out += "\\t"; break;
      case '\r': out += "\\r"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          out += fmt::format("\\u{:04x}", static_cast<int>(c));
        } else {
          out += c;
        }
    }
  }
  return out + "\"";
}

std::string slash(const fs::path& p) { return p.generic_string(); }

bool inside(std::string_view root, std::string_view id) { return id == root || Schema::is_under(root, id); }

void sort_unique(std::vector<std::string>& v) {
  std::sort(v.begin(), v.end());
  v.erase(std::unique(v.begin(), v.end()), v.end());
}

// Every regular file under dir (relative to root), sorted.
std::vector<std::string> files_under(const fs::path& root, const fs::path& dir) {
  std::vector<std::string> out;
  std::error_code ec;
  if (!fs::is_directory(root / dir, ec)) return out;
  for (fs::recursive_directory_iterator it(root / dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    const auto& e = *it;
    if (e.is_regular_file(ec)) out.push_back(slash(fs::relative(e.path(), root, ec)));
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace

// --- team.ksl ------------------------------------------------------------------------------------

const TeamMember* Team::member(std::string_view name) const {
  for (const auto& m : members) {
    if (m.name == name) return &m;
  }
  return nullptr;
}

const Assignment* Team::assignment_of(std::string_view block) const {
  for (const auto& a : assignments) {
    if (inside(a.block, block)) return &a;
  }
  return nullptr;
}

fs::path team_file(const fs::path& root) { return root / "team.ksl"; }

Result<Team> parse_team(std::string_view text, std::string_view file) {
  auto rec = one_record(text, file, "team", "E13");
  if (!rec) return std::unexpected(rec.error());
  Team t;
  t.project = rec->id;
  for (const auto& l : rec->lines) {
    SourceLoc at{std::string(file), l.line, l.col};
    auto w = words(l.text);
    if (l.directive == "organizer" && w.size() == 1) {
      t.organizer = w[0];
    } else if (l.directive == "member" && (w.size() == 1 || w.size() == 2)) {
      TeamMember m{w[0], w.size() == 2 ? w[1] : "owner"};
      if (m.role != "owner" && m.role != "observer") return fail("E13", "a member is an owner or an observer", at);
      t.members.push_back(std::move(m));
    } else if (l.directive == "assign" && (w.size() == 2 || w.size() == 3)) {
      t.assignments.push_back({w[0], w[1], w.size() == 3 ? w[2] : std::string()});
    } else {
      return fail("E13", fmt::format("team.ksl: '{} {}' is not organizer <name>, member <name> [owner|observer] or assign <block> <member> [date]",
                                     l.directive, l.text), at);
    }
  }
  return t;
}

std::string write_team(const Team& t) {
  auto project = base::join(base::split_ws(t.project), "-");  // the name of a record is one word, that of a project or its folder need not be
  std::erase_if(project, [](char c) { return c == '"' || c == '#'; });
  std::string out = "@team " + (project.empty() ? std::string("project") : project) + "\n";
  out += format_line("organizer", t.organizer) + "\n";
  for (const auto& m : t.members) out += format_line("member", m.role == "owner" ? m.name : m.name + " " + m.role) + "\n";
  for (const auto& a : t.assignments) out += format_line("assign", a.since.empty() ? a.block + " " + a.member : a.block + " " + a.member + " " + a.since) + "\n";
  return out;
}

Result<std::optional<Team>> load_team(const fs::path& root) {
  std::error_code ec;
  if (!fs::exists(team_file(root), ec)) return std::optional<Team>();
  auto text = base::read_file(team_file(root));
  if (!text) return std::unexpected(text.error());
  auto t = parse_team(*text, "team.ksl");
  if (!t) return std::unexpected(t.error());
  return std::optional<Team>(std::move(*t));
}

namespace {

// Does a line of team.ksl give this back as it was?
bool one_word(std::string_view name) {
  Team t;
  t.organizer = "x";
  t.members.push_back({std::string(name), "owner"});
  const auto back = parse_team(write_team(t), "team.ksl");
  return back && back->members.size() == 1 && back->members[0].name == name;
}

}  // namespace

VoidResult save_team(const fs::path& root, const Team& t) {
  std::vector<std::string_view> names{t.organizer};
  for (const auto& m : t.members) names.push_back(m.name);
  for (const auto& a : t.assignments) {
    names.insert(names.end(), {a.block, a.member});
    if (!a.since.empty()) names.push_back(a.since);
  }
  for (const auto name : names) {
    if (!one_word(name)) return fail("E13", fmt::format("'{}' cannot stand in team.ksl: a name there is one word, without blanks and quotes (ann.b)", name));
  }
  return base::write_file(team_file(root), write_team(t));
}

namespace {

// Why `block` cannot go to `member` given the assignments before index `skip` ("" = it can).
std::string assignment_problem(const Team& team, const Schema& schema, const Assignment& a, std::size_t skip) {
  const auto* b = schema.find(a.block);
  if (a.block == "root" || a.block.empty()) return "the project as a whole stays with the organizer";
  if (b == nullptr) return fmt::format("no block {} in the schema", a.block);
  for (const auto& x : schema.blocks) {
    if (inside(a.block, x.id) && (x.kind == BlockKind::Shared || x.kind == BlockKind::Entry)) {
      return fmt::format("{} is or holds the {} block {}: shared and entry blocks stay with the organizer", a.block,
                         x.kind == BlockKind::Shared ? "shared" : "entry", x.id);
    }
  }
  const auto* m = team.member(a.member);
  if (m == nullptr) return fmt::format("{} is not a member (add: member {})", a.member, a.member);
  if (m->role != "owner") return fmt::format("{} only observes and cannot own blocks", a.member);
  // Against the assignments before it: an overlap is named once, on the later line.
  for (std::size_t i = 0; i < std::min(skip, team.assignments.size()); ++i) {
    const auto& o = team.assignments[i];
    if (inside(o.block, a.block) || inside(a.block, o.block)) {
      return fmt::format("{} overlaps the assignment of {} to {}", a.block, o.block, o.member);
    }
  }
  return {};
}

}  // namespace

std::vector<Issue> check_team(const Team& team, const Schema& schema) {
  std::vector<Issue> out;
  for (std::size_t i = 0; i < team.assignments.size(); ++i) {
    const auto& a = team.assignments[i];
    if (auto why = assignment_problem(team, schema, a, i); !why.empty()) {
      out.push_back(Issue{"E13", 'E', a.block, "team.ksl: " + why, SourceLoc{"team.ksl", 0, 0}});
    }
  }
  return out;
}

VoidResult assign_block(Team& team, const Schema& schema, std::string_view block, std::string_view member) {
  Assignment a{std::string(block), std::string(member), today_date()};
  if (auto why = assignment_problem(team, schema, a, team.assignments.size()); !why.empty()) return fail("E13", why);
  team.assignments.push_back(std::move(a));
  return {};
}

// --- boundary ------------------------------------------------------------------------------------

Boundary boundary_of(const Schema& schema, std::string_view root_block) {
  Boundary b;
  b.root = std::string(root_block);
  for (const auto& blk : schema.blocks) {
    if (inside(root_block, blk.id)) b.own.push_back(blk.id);
  }
  for (const auto& l : schema.links()) {
    const bool src_in = inside(root_block, l.src_block);
    const bool dst_in = inside(root_block, l.dst_block);
    if (src_in == dst_in || l.kind == LinkKind::Ref) continue;
    // The supplier of a link is the side others rely on: the out port of data and events, the callee of a
    // call, the shared block of a use; state binds both sides.
    const std::string& supplier = (l.kind == LinkKind::Data || l.kind == LinkKind::Event) ? l.src_block : l.dst_block;
    const std::string& inner = src_in ? l.src_block : l.dst_block;
    const std::string& outer = src_in ? l.dst_block : l.src_block;
    if (l.kind == LinkKind::State || supplier == inner) b.exported.push_back(inner);  // a promise to the outside
    if (l.kind == LinkKind::State || supplier == outer) b.foreign.push_back(outer);   // what the subtree relies on
  }
  sort_unique(b.exported);
  sort_unique(b.foreign);
  // The groups above, so the workspace shows a whole tree (their cards only).
  for (const auto& id : std::vector<std::string>{b.foreign.begin(), b.foreign.end()}) {
    for (const auto& a : schema.ancestors(id)) b.context.push_back(a);
  }
  for (const auto& a : schema.ancestors(root_block)) b.context.push_back(a);
  sort_unique(b.context);
  std::erase_if(b.context, [&](const std::string& id) { return inside(root_block, id) || std::binary_search(b.foreign.begin(), b.foreign.end(), id); });
  b.hash = boundary_hash(schema, b.exported);
  return b;
}

std::string boundary_hash(const Schema& schema, const std::vector<std::string>& exported) {
  // Every port and inv line of the exported blocks, and their api files.
  std::string h;
  for (const auto& id : exported) {
    const auto* blk = schema.find(id);
    if (blk == nullptr) continue;
    h += "@" + id + "\n";
    for (const auto& p : blk->ports) {
      h += fmt::format("port {} {} {} ({}) -> {} {}\n", static_cast<int>(p.dir), p.name, p.type, base::join(p.params, ","), p.ret,
                       p.from ? p.from->str() : std::string());
    }
    for (const auto& i : blk->invs) h += "inv " + i.text + "\n";
    if (!blk->dir.empty()) {
      for (const auto& f : files_under(schema.root, fs::path(blk->dir) / schema.project.dirs.api)) {
        h += "api " + f + "\n" + base::replace_all(base::read_file(schema.root / f).value_or(""), "\r\n", "\n") + "\n";  // git may write the ends of lines its way (core.autocrlf)
      }
    }
  }
  return fmt::format("{:016x}", base::fnv1a64(h));
}

Projection projection_of(const Schema& schema, const Boundary& b) {
  Projection p;
  auto dir_of = [&](const std::string& id) -> std::string {
    const auto* blk = schema.find(id);
    return blk == nullptr ? std::string() : blk->dir;
  };
  if (auto d = dir_of(b.root); !d.empty()) p.write.push_back(d);
  for (const auto& id : b.exported) {
    const auto d = dir_of(id);
    if (d.empty()) continue;
    p.frozen.push_back(d + "/" + schema.project.dirs.api);
    p.frozen.push_back(d + "/" + schema.project.dirs.tests + "/contract");
  }
  std::error_code ec;
  auto add_file = [&](const std::string& rel) {
    if (fs::is_regular_file(schema.root / rel, ec)) p.read.push_back(rel);
  };
  for (const auto& id : b.foreign) {
    const auto d = dir_of(id);
    if (d.empty()) continue;
    add_file(d + "/block.ksl");
    for (const auto& f : files_under(schema.root, fs::path(d) / schema.project.dirs.api)) p.read.push_back(f);
  }
  for (const auto& id : b.context) {
    if (auto d = dir_of(id); !d.empty()) add_file(d + "/block.ksl");
  }
  for (const char* f : {"project.ksl", "karkas.toml", "CMakeLists.txt"}) add_file(f);
  for (const auto& f : files_under(schema.root, "cmake")) p.read.push_back(f);
  sort_unique(p.read);
  sort_unique(p.frozen);
  return p;
}

bool may_write(const Projection& p, std::string_view path) {
  auto under = [&](std::string_view dir) { return path == dir || (path.size() > dir.size() && path.starts_with(dir) && path[dir.size()] == '/'); };
  if (std::none_of(p.write.begin(), p.write.end(), under)) return false;
  return std::none_of(p.frozen.begin(), p.frozen.end(), under);
}

std::string projection_json(const Boundary& b, const Projection& p) {
  auto arr = [](const std::vector<std::string>& v) {
    std::string out = "[";
    for (std::size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + json_quote(v[i]);
    return out + "]";
  };
  return fmt::format("{{\"root\": {}, \"hash\": {}, \"own\": {}, \"exported\": {}, \"foreign\": {}, \"context\": {}, \"write\": {}, \"frozen\": {}, \"read\": {}}}\n",
                     json_quote(b.root), json_quote(b.hash), arr(b.own), arr(b.exported), arr(b.foreign), arr(b.context), arr(p.write),
                     arr(p.frozen), arr(p.read));
}

// --- workspace manifest ---------------------------------------------------------------------------

fs::path workspace_file(const fs::path& root) { return root / ".karkas" / "workspace.ksl"; }

Result<Workspace> parse_workspace(std::string_view text, std::string_view file) {
  auto rec = one_record(text, file, "workspace", "E13");
  if (!rec) return std::unexpected(rec.error());
  Workspace w;
  w.project = rec->id;
  for (const auto& l : rec->lines) {
    auto v = words(l.text);
    if (l.directive == "member" && v.size() == 1) {
      w.member = v[0];
    } else if (l.directive == "own") {
      w.own.insert(w.own.end(), v.begin(), v.end());
    } else if (l.directive == "foreign") {
      w.foreign.insert(w.foreign.end(), v.begin(), v.end());
    } else if (l.directive == "base" && v.size() == 1) {
      w.base = v[0];
    } else if (l.directive == "boundary" && v.size() == 2) {
      w.boundary.emplace_back(v[0], v[1]);
    } else if (l.directive == "export" && !v.empty()) {
      w.exported.emplace_back(v[0], std::vector<std::string>(v.begin() + 1, v.end()));
    } else {
      return fail("E13", fmt::format("workspace.ksl: unknown line '{} {}'", l.directive, l.text), SourceLoc{std::string(file), l.line, l.col});
    }
  }
  return w;
}

std::string write_workspace(const Workspace& w) {
  std::string out = "@workspace " + w.project + "\n";
  out += format_line("member", w.member) + "\n";
  if (!w.own.empty()) out += format_line("own", base::join(w.own, " ")) + "\n";
  if (!w.foreign.empty()) out += format_line("foreign", base::join(w.foreign, " ")) + "\n";
  if (!w.base.empty()) out += format_line("base", w.base) + "\n";
  for (const auto& [root, hash] : w.boundary) out += format_line("boundary", root + " " + hash) + "\n";
  for (const auto& [root, ids] : w.exported) out += format_line("export", ids.empty() ? root : root + " " + base::join(ids, " ")) + "\n";
  return out;
}

bool Workspace::owns(std::string_view block) const {
  return std::any_of(own.begin(), own.end(), [&](const std::string& o) { return inside(o, block); });
}

Result<std::optional<Workspace>> load_workspace(const fs::path& root) {
  std::error_code ec;
  if (!fs::exists(workspace_file(root), ec)) return std::optional<Workspace>();
  auto text = base::read_file(workspace_file(root));
  if (!text) return std::unexpected(text.error());
  auto w = parse_workspace(*text, ".karkas/workspace.ksl");
  if (!w) return std::unexpected(w.error());
  return std::optional<Workspace>(std::move(*w));
}

std::vector<Issue> workspace_issues(const fs::path& root, const Schema& schema, std::vector<Issue> issues) {
  auto ws = load_workspace(root);
  if (!ws || !ws->has_value()) return issues;
  const auto& w = **ws;
  std::vector<std::string> dirs;
  for (const auto& o : w.own) {
    if (const auto* b = schema.find(o)) dirs.push_back(b->dir);
  }
  std::erase_if(issues, [&](const Issue& i) {
    if (!i.block.empty()) return !w.owns(i.block);
    return std::none_of(dirs.begin(), dirs.end(), [&](const std::string& d) { return !d.empty() && i.loc.file.starts_with(d + "/"); });
  });
  return issues;
}

std::string nested_assign_problem(const fs::path& root, std::string_view block) {
  auto ws = load_workspace(root);
  if (!ws || !ws->has_value()) return {};  // the organizer's project: the team.ksl rules alone
  if (!(*ws)->owns(block)) return fmt::format("{} is not one of your blocks: in a workspace you give on only your own blocks", block);
  return {};
}

}  // namespace kk::project
