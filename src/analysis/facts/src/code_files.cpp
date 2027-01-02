#include "kk/analysis/code_files.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fmt/format.h>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/commands.hpp"
#include "kk/analysis/cpp_facts.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/config.hpp"
#include "kk/project/ksl.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/page.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kSkeletonMarker = "karkas:skeleton";

std::string role_of(const project::Dirs& dirs, const fs::path& rel_in_block) {
  auto first = rel_in_block.begin() != rel_in_block.end() ? rel_in_block.begin()->string() : "";
  if (first == dirs.api) return "api";
  if (first == dirs.impl) return "impl";
  if (first == dirs.tests) return "test";
  if (first == dirs.mocks) return "mock";
  // Greenfield blocks in languages without C/C++ headers (JS/TS, Python, Go, Rust, ...) keep their
  // files directly under blocks/<id>/ (MLANG-03).
  if (project::is_interface_file(rel_in_block)) return "api";
  if (project::is_contract_file(rel_in_block) || project::is_page_file(rel_in_block)) return "impl";
  return "other";
}

// The includes of the C and C++ files, for what the build says of them; `wanted` false: there is no build to ask.
struct Includes {
  bool wanted = false;
  std::vector<Source> sources;
  void take(const std::string& path, std::string text) {
    const auto* lang = wanted ? project::language_of(path) : nullptr;
    if (lang != nullptr && lang->id == "cpp") sources.push_back({path, std::move(text)});
  }
};

void add_files_under(const project::Schema& schema, const fs::path& dir, const std::string& block,
                     const std::function<std::string(const fs::path&)>& role, std::vector<CodeFile>& out, Includes& includes) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return;
  std::vector<fs::path> paths;
  for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    const auto& p = it->path();
    if (it->is_directory(ec) && p.filename().string().starts_with(".")) {
      it.disable_recursion_pending();
      continue;
    }
    if (it->is_regular_file(ec) && (project::is_code_file(p) || project::is_page_file(p))) paths.push_back(p);
  }
  std::sort(paths.begin(), paths.end());
  for (const auto& p : paths) {
    auto text = base::read_file(p);
    if (!text) continue;
    CodeFile f;
    f.path = base::rel_str(schema.root, p);
    f.block = block;
    f.role = role(p);
    f.hash = base::xxh3_hex(*text);
    f.lines = static_cast<int>(std::count(text->begin(), text->end(), '\n'));
    f.skeleton = text->find(kSkeletonMarker) != std::string::npos;
    includes.take(f.path, std::move(*text));
    out.push_back(std::move(f));
  }
}

// Files listed by "files" of an imported block: headers (and the interface files of other languages:
// .pyi, .d.ts, .mli) are its api, the rest its impl; a file of a language without headers is impl
// whose public names the analyzer marks exported (ADR 0051). Listed files that are not code (data,
// configuration; ADR 0027) belong to the block but are no code facts.
void add_listed_files(const project::Schema& schema, const project::Block& b, std::vector<CodeFile>& out, Includes& includes) {
  for (const auto& rel : b.file_list()) {
    auto p = schema.root / rel;
    if (!project::is_code_file(p) && (b.box == project::Box::None || !project::is_page_file(p))) continue;
    CodeFile f;
    f.path = rel;
    f.block = b.id;
    f.role = project::is_interface_file(p) ? "api" : "impl";
    if (b.box == project::Box::Closed) {
      std::error_code ec;
      const auto size = fs::file_size(p, ec);
      if (ec) continue;
      f.hash = fmt::format("{}@{}", size, fs::last_write_time(p, ec).time_since_epoch().count());
      f.foreign = true;
      out.push_back(std::move(f));
      continue;
    }
    auto text = base::read_file(p);
    if (!text) continue;  // E09 reports it
    f.hash = base::xxh3_hex(*text);
    f.lines = static_cast<int>(std::count(text->begin(), text->end(), '\n'));
    f.skeleton = text->find(kSkeletonMarker) != std::string::npos;
    includes.take(f.path, std::move(*text));
    out.push_back(std::move(f));
  }
}

}  // namespace

std::vector<CodeFile> collect_code_files(const project::Schema& schema) {
  std::vector<CodeFile> out;
  const auto& dirs = schema.project.dirs;
  const auto cfg = project::load_config(schema.root).value_or(project::Config{});
  Includes includes{find_compile_commands(schema.root, cfg).has_value(), {}};
  for (const auto& b : schema.blocks) {
    if (!b.has_code()) continue;
    auto dir = schema.root / b.dir;
    add_files_under(schema, dir, b.id, [&](const fs::path& p) { return role_of(dirs, p.lexically_relative(dir)); },
                    out, includes);
    if (b.external()) add_listed_files(schema, b, out, includes);
  }
  // Integration tests of groups: tests/integration/<group id>/ (12.3).
  auto integ = schema.root / "tests" / "integration";
  std::error_code ec;
  if (fs::is_directory(integ, ec)) {
    for (const auto& e : fs::directory_iterator(integ, ec)) {
      if (!e.is_directory(ec)) continue;
      std::string id = e.path().filename().string();
      add_files_under(schema, e.path(), id, [](const fs::path&) { return std::string("test"); }, out, includes);
    }
  }
  std::sort(out.begin(), out.end(), [](const CodeFile& a, const CodeFile& b) { return a.path < b.path; });
  auto built = files_as_built(schema.root, cfg, includes.sources);
  for (auto& f : out) {
    if (const auto it = built.find(f.path); it != built.end()) f.build = std::make_shared<const FileBuild>(std::move(it->second));
  }
  return out;
}

std::string block_code_hash(const std::vector<CodeFile>& files, std::string_view block) {
  std::vector<std::pair<std::string, std::string>> items;
  for (const auto& f : files) {
    if (f.block == block) items.emplace_back(f.path, f.hash);
  }
  return base::combine_hashes(std::move(items));
}

std::string block_test_hash(const project::Schema& schema, const std::vector<CodeFile>& files, std::string_view block) {
  return block_test_hash(schema.links(), files, block);
}

std::string block_test_hash(const std::vector<project::LinkInfo>& links, const std::vector<CodeFile>& files, std::string_view block) {
  std::set<std::string> deps;
  for (const auto& l : links) {
    if (l.src_block == block) deps.insert(l.dst_block);
    if (l.dst_block == block) deps.insert(l.src_block);
  }
  std::vector<std::pair<std::string, std::string>> items;
  items.emplace_back(std::string(block), block_code_hash(files, block));
  for (const auto& d : deps) {
    if (d == block) continue;
    if (auto h = block_api_hash(files, d); !h.empty()) items.emplace_back(d + ":api", h);
  }
  return base::combine_hashes(std::move(items));
}

std::string block_api_hash(const std::vector<CodeFile>& files, std::string_view block) {
  std::vector<std::pair<std::string, std::string>> items;
  for (const auto& f : files) {
    if (f.block == block && f.role == "api") items.emplace_back(f.path, f.hash);
  }
  if (items.empty()) return {};
  return base::combine_hashes(std::move(items));
}

bool without_headers(const std::vector<CodeFile>& files, std::string_view block) {
  bool written = false;
  for (const auto& f : files) {
    if (f.block != block || f.skeleton || f.role == "test" || f.role == "mock") continue;
    const auto* l = project::language_of(f.path);
    if (l == nullptr) continue;
    if (l->id == "cpp" || l->id == "c") return false;
    written = true;
  }
  return written;
}

namespace {

std::string last_name(const std::string& name) {
  const auto at = name.rfind("::");
  return at == std::string::npos ? name : name.substr(at + 2);
}

}  // namespace

Open open_part(const std::vector<std::string>& lines, const DefFact& d) {
  std::string text;
  for (int i = std::max(1, d.from); i <= d.to && i <= static_cast<int>(lines.size()); ++i) text += lines[static_cast<std::size_t>(i - 1)] + " ";
  std::erase_if(text, [](unsigned char c) { return std::isspace(c) != 0; });
  Open open = Open::Nothing;
  bool seen = false;
  for (const auto& one : base::split(text, ';')) {  // a line may hold several
    if (!base::contains(one, last_name(d.name) + "(")) continue;
    seen = true;
    if (one.ends_with("=default") || one.ends_with("=delete")) continue;
    open = std::max(open, one.ends_with("=0") ? Open::Child : Open::Body);
  }
  return seen ? open : Open::Body;
}

bool whole_in_headers(const project::Schema& schema, const std::vector<CodeFile>& files, std::string_view block) {
  const auto* card = schema.find(std::string(block));
  if (card == nullptr) return false;
  std::map<std::string, int> left;       // function -> declarations without a body so far
  std::set<std::string> written;         // last names of those with one
  bool interface = false;
  std::vector<std::string> bodies;
  for (const auto& f : files) {
    if (f.block != block || f.role != "api") continue;
    const auto* l = project::language_of(f.path);
    if (l == nullptr || (l->id != "cpp" && l->id != "c")) continue;
    const auto text = base::read_file(schema.root / f.path);
    if (f.skeleton || !text) return false;
    const auto lines = base::split(*text, '\n', false);
    for (const auto& d : analyze_cpp(*text, true, f.path).defs) {
      if (d.kind == "function") {
        bodies.push_back(d.name);
        written.insert(last_name(d.name));
      } else if (d.kind == "declaration") {
        const auto open = open_part(lines, d);
        if (open == Open::Body) ++left[d.name];
        interface = interface || open == Open::Child;
      }
    }
  }
  if (bodies.empty()) return false;
  for (const auto& name : bodies) --left[name];
  if (std::ranges::any_of(left, [](const auto& l) { return l.second > 0; })) return false;
  bool named = false;
  for (const auto& p : card->ports) {
    if (p.dir != project::PortDir::Fn) continue;
    named = true;
    if (!written.contains(last_name(p.name))) return false;
  }
  return named || !interface;  // without a function in the card nobody says whether the interface is all of it
}

std::string l0_hash(const project::Schema& schema) {
  std::vector<std::pair<std::string, std::string>> items;
  for (const auto* b : schema.top_level()) {
    items.emplace_back(b->id, std::string(b->kind_name()) + "|" + b->purpose.value);
  }
  for (const auto& l : schema.links()) {
    auto top = [](const std::string& id) { return base::split(id, '.').front(); };
    auto a = top(l.src_block);
    auto c = top(l.dst_block);
    if (a != c) items.emplace_back("link:" + a + "->" + c, std::string(project::to_string(l.kind)));
  }
  return base::combine_hashes(std::move(items));
}

std::string card_text_without_comments(project::Block b, bool formula) {
  project::Trivia none;
  if (!formula) b = project::without_formula(std::move(b));
  b.header = none;
  b.tail.clear();
  for (auto* s : {&b.purpose, &b.kind_text, &b.thread, &b.est, &b.lang, &b.origin, &b.box_text}) s->trivia = none;
  if (b.border) b.border->trivia = none;
  for (auto& p : b.ports) p.trivia = none;
  for (auto& c : b.calls) c.trivia = none;
  for (auto& u : b.uses) u.trivia = none;
  for (auto& s : b.states) s.trivia = none;
  for (auto& i : b.invs) i.trivia = none;
  for (auto& n : b.notes) n.trivia = none;
  for (auto& h : b.hist) h.trivia = none;
  for (auto& a : b.areas) a.trivia = none;
  for (auto& p : b.parts) p.trivia = none;
  for (auto& g : b.gives) g.trivia = none;
  for (auto& n : b.needs) n.trivia = none;
  for (auto& p : b.proofs) p.trivia = none;
  return project::write_block(b);
}

}  // namespace kk::analysis
