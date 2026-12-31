#include "kk/edit/cut.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fmt/format.h>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include "border.hpp"
#include "import_steps.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/box.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kMaxCalls = 24;  // more call lines than this say nothing: `use` stands for them
constexpr std::size_t kMaxFns = 24;
constexpr int kMaxRounds = 3;

std::string clean(std::string path) {
  path = std::string(base::trim(path));
  while (path.starts_with("./")) path.erase(0, 2);
  while (path.ends_with('/')) path.pop_back();
  return path;
}

std::size_t distance(std::string_view a, std::string_view b) {
  std::vector<std::size_t> row(b.size() + 1);
  for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
  for (std::size_t i = 1; i <= a.size(); ++i) {
    auto last = row[0];
    row[0] = i;
    for (std::size_t j = 1; j <= b.size(); ++j) {
      const auto next = std::min({row[j] + 1, row[j - 1] + 1, last + (a[i - 1] == b[j - 1] ? 0 : 1)});
      last = std::exchange(row[j], next);
    }
  }
  return row[b.size()];
}

bool of_c(const std::string& path) {
  const auto* l = project::language_of(path);
  return l != nullptr && l->id == "cpp";
}

// One cut: the wish becomes files, the files a border, the border a card and changes of other cards.
struct Cutting {
  fs::path root;
  project::Schema schema;
  const project::Block* box = nullptr;
  std::unique_ptr<analysis::ICodeAnalyzer> analyzer = analysis::code_analyzer();
  analysis::IndexFacts facts = {};
  std::vector<analysis::ResolvedRef> refs = {};
  std::map<std::string, std::string> text = {};  // of the files of the box
  std::set<std::string> piece = {};
  std::string first;  // names the block
  Cut cut = {};

  Result<Cut> run(const CutWish& wish) {
    if (std::ranges::all_of(wish.what, [](const std::string& w) { return base::trim(w).empty(); })) return fail("cut", "name the files, folders or functions to cut out");
    for (const auto& b : schema.blocks) {
      if (box == nullptr && b.box == project::Box::Open) box = &b;
    }
    if (box == nullptr) return fail("cut", "there is no box of uncut code here: every file has its card, change the cards with kk_propose_change");
    read();
    for (const auto& w : wish.what) {
      if (auto r = take(clean(w)); !r) return std::unexpected(r.error());
    }
    partners();
    name(wish.id);
    for (int round = 0;; ++round) {
      for (auto& f : facts.files) {
        if (piece.contains(f.path)) f.block = cut.card.id;
      }
      cut.border = border_of(Names(facts, refs, text), piece, text);
      auto both = cut.border.shared;
      std::erase_if(both, [](const Shared& s) { return !s.written_both; });
      if (both.empty()) break;
      bool more = false;
      for (const auto& s : both) {
        if (round == kMaxRounds || piece.contains(s.owner) || !std::ranges::contains(box->inside, s.owner)) continue;
        piece.insert(s.owner);
        cut.added.push_back(fmt::format("{}: {} is written by both sides", s.owner, s.name));
        more = true;
      }
      if (!more) return fail("cut", no_border(both.front()));
      partners();
    }
    card(wish);
    neighbours();
    tests();
    return std::move(cut);
  }

  // The tests of the old code are in no box: the names of the functions are looked for in their words.
  void tests() {
    std::set<std::string, std::less<>> wanted;
    for (const auto& f : piece) {
      const auto it = facts.facts.find(f);
      if (it == facts.facts.end()) continue;
      for (const auto& d : it->second.defs) {
        if (auto n = last_part(d.name); d.kind == "function" && !d.hidden && n.size() > 3) wanted.insert(std::move(n));
      }
    }
    if (wanted.empty()) return;
    static const std::set<std::string, std::less<>> kTests = {"test", "tests", "testing"};
    const auto of_tests = [&](const fs::path& p) {
      return project::is_test_source(p) || std::ranges::any_of(p.lexically_relative(root).parent_path(), [&](const fs::path& part) { return kTests.contains(base::to_lower(part.string())); });
    };
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) break;
      const auto& p = it->path();
      if (it->is_symlink(ec)) continue;
      const auto rel = base::rel_str(root, p);
      if (it->is_directory(ec)) {
        const bool closed = std::ranges::any_of(schema.blocks, [&](const project::Block& b) { return b.box == project::Box::Closed && std::ranges::contains(b.folders(), rel + "/"); });
        if (closed || (project::is_no_code_dir(p) && !kTests.contains(base::to_lower(p.filename().string())))) it.disable_recursion_pending();
        continue;
      }
      if (!it->is_regular_file(ec) || !project::is_code_file(p) || piece.contains(rel) || !of_tests(p)) continue;
      const auto code = base::read_file(p).value_or("");
      std::vector<std::string> named;
      const auto of_word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
      for (std::size_t i = 0; i < code.size();) {
        auto end = i;
        while (end < code.size() && of_word(code[end])) ++end;
        const auto word = std::string_view(code).substr(i, end - i);
        if (wanted.contains(word) && !std::ranges::contains(named, word)) named.emplace_back(word);
        i = std::max(end, i + 1);
      }
      if (!named.empty()) cut.tests.push_back(fmt::format("{}: {}", rel, base::join(some(named, 3), ", ")));
    }
    std::ranges::sort(cut.tests);
  }

  void read() {
    facts.files = analysis::collect_code_files(schema);
    if (auto idx = analysis::Index::open(root)) {
      auto known = (*idx)->cached_facts(facts.files, analyzer.get());
      facts.facts = std::move(known.facts);
    }
    for (const auto& f : facts.files) {
      if (f.foreign) continue;
      text[f.path] = base::read_file(root / f.path).value_or("");
      if (!facts.facts.contains(f.path)) facts.facts[f.path] = analyzer->analyze(f, text[f.path]);
      for (auto dir = fs::path(f.path).parent_path();; dir = dir.parent_path()) {  // the names of its packages
        const auto package = (dir / "package.json").generic_string();
        if (text.contains(package)) break;
        if (const auto said = base::read_file(root / package)) text[package] = *said;
        if (dir.empty()) break;
      }
    }
    refs = analyzer->check(schema, facts).refs;
  }

  [[nodiscard]] const analysis::CodeFile* file(const std::string& path) const {
    const auto it = std::ranges::find(facts.files, path, &analysis::CodeFile::path);
    return it == facts.files.end() ? nullptr : &*it;
  }

  // Not in the box: why.
  [[nodiscard]] Error elsewhere(const std::string& said, const std::string& block) const {
    const auto* b = schema.find(block);
    if (b != nullptr && b->box == project::Box::Closed) return Error{"cut", fmt::format("{} is the code of others ({}), nobody cuts it", said, block)};
    return Error{"cut", fmt::format("{} is a file of {} already", said, block)};
  }

  VoidResult take(const std::string& w) {
    if (w.empty()) return {};
    if (first.empty()) first = w;
    if (std::ranges::contains(box->inside, w)) return put({w});
    if (const auto* f = file(w); f != nullptr && f->block != box->id) return std::unexpected(elsewhere(w, f->block));
    std::vector<std::string> below;
    std::ranges::copy_if(box->inside, std::back_inserter(below), [&](const std::string& f) { return f.starts_with(w + "/"); });
    if (!below.empty()) return put(below);
    for (const auto& f : facts.files) {
      if (f.path.starts_with(w + "/")) return std::unexpected(elsewhere(w, f.block));
    }
    std::vector<std::string> named;
    std::ranges::copy_if(box->inside, std::back_inserter(named), [&](const std::string& f) { return f.ends_with("/" + w); });
    if (named.size() > 1) return fail("cut", fmt::format("{} is the name of several files: {}", w, base::join(some(named, 6), ", ")));
    if (!named.empty()) return put(named);
    return take_function(w);
  }

  VoidResult take_function(const std::string& w) {
    std::vector<std::string> mine, others;
    for (const auto& p : Names(facts, refs, text).all(w)) {
      auto& to = std::ranges::contains(box->inside, p.file) ? mine : others;
      if (!std::ranges::contains(to, p.file)) to.push_back(p.file);
    }
    std::ranges::sort(mine);
    if (mine.size() == 1) {
      if (first == w) first = mine.front();
      return put(mine);
    }
    if (mine.size() > 1) return fail("cut", fmt::format("{} is defined in {}: name the file", w, base::join(some(mine, 6), " and ")));
    if (const auto why = project::why_outside(schema, w); !why.empty()) return fail("cut", fmt::format("{} is in no block: {}", w, why));
    if (!others.empty()) return fail("cut", fmt::format("{} is in {} already ({})", w, file(others.front())->block, others.front()));
    return fail("cut", fmt::format("{}: no file, folder or function of this name in {}. Near: {}", w, box->id, base::join(near(w), ", ")));
  }

  [[nodiscard]] std::vector<std::string> near(const std::string& w) const {
    std::set<std::string> names;
    for (const auto& f : box->inside) {
      names.insert(fs::path(f).filename().string());
      const auto it = facts.facts.find(f);
      if (it == facts.facts.end()) continue;
      for (const auto& d : it->second.defs) {
        if (d.kind == "function" || d.kind == "type") names.insert(last_part(d.name));
      }
    }
    const auto want = base::to_lower(last_part(w));
    std::vector<std::pair<std::size_t, std::string>> ranked;
    for (const auto& n : names) {
      const auto low = base::to_lower(n);
      const bool part = want.size() > 2 && (base::contains(low, want) || (low.size() > 2 && base::contains(want, low)));
      const auto far = distance(low, want);
      ranked.emplace_back(part ? far - std::min<std::size_t>(far, 2) : far, n);
    }
    std::ranges::stable_sort(ranked, {}, &std::pair<std::size_t, std::string>::first);
    std::vector<std::string> out;
    for (const auto& [_, n] : ranked) {
      if (out.size() < 3) out.push_back(n);
    }
    return out;
  }

  static std::vector<std::string> some(const std::vector<std::string>& all, std::size_t n) {
    auto out = std::vector(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(std::min(n, all.size())));
    if (all.size() > n) out.push_back(fmt::format("{} more", all.size() - n));
    return out;
  }

  VoidResult put(const std::vector<std::string>& files) {
    piece.insert(files.begin(), files.end());
    return {};
  }

  // A header with its source, a source with its header: beside it, or the one it includes.
  void partners() {
    std::map<std::string, std::set<std::string>> includes;
    for (const auto& r : refs) {
      if (!r.to_file.empty()) includes[r.from_file].insert(r.to_file);
    }
    std::map<std::string, std::vector<std::string>> same_name;
    for (const auto& f : box->inside) same_name[fs::path(f).stem().string()].push_back(f);
    const auto with = piece;
    for (const auto& f : with) {
      const bool header = project::is_interface_file(f);
      for (const auto& other : same_name[fs::path(f).stem().string()]) {
        if (piece.contains(other) || of_c(f) != of_c(other) || project::is_interface_file(other) == header) continue;
        const auto& source = header ? other : f;
        const auto& its = header ? f : other;
        if (fs::path(f).parent_path() != fs::path(other).parent_path() && !includes[source].contains(its)) continue;
        piece.insert(other);
        cut.added.push_back(fmt::format("{}: goes with {}", other, f));
      }
    }
  }

  [[nodiscard]] std::string no_border(const Shared& s) const {
    const Names names(facts, refs, text);
    const auto writers = [&](const std::vector<std::string>& of, bool in) {
      std::vector<std::string> out, files;
      for (const auto& w : of) {
        if (!w.ends_with(" writes")) continue;
        const auto fn = w.substr(0, w.size() - 7);
        out.push_back(fn);
        for (const auto& p : names.all(fn)) {
          if (piece.contains(p.file) == in && std::ranges::contains(p.def->writes, s.name) && !std::ranges::contains(files, p.file)) files.push_back(p.file);
        }
      }
      return std::pair(out, files);
    };
    const auto [in, in_files] = writers(s.inside, true);
    const auto [out, out_files] = writers(s.outside, false);
    auto both = in_files;
    both.insert(both.end(), out_files.begin(), out_files.end());
    return fmt::format("{} is written on both sides of the border (inside: {}, outside: {}{}), no test could hold it there. Cut both together ({}), or work inside {}", s.name,
                       base::join(some(in, 4), ", "), base::join(some(out, 4), ", "), out_files.empty() ? "" : " in " + base::join(some(out_files, 4), ", "), base::join(some(both, 8), ", "), box->id);
  }

  void name(const std::string& wanted) {
    auto id = wanted.empty() ? base::to_ident(fs::path(first).stem().string()) : wanted;
    if (id.empty()) id = "piece";
    cut.card.id = id;
    for (int n = 2; schema.find(cut.card.id) != nullptr; ++n) cut.card.id = fmt::format("{}_{}", id, n);
  }

  void card(const CutWish& wish) {
    auto& b = cut.card;
    b.kind = project::BlockKind::Leaf;
    b.kind_text = scalar("leaf");
    b.thread = scalar("any");
    project::FilesDecl files;
    files.paths.assign(piece.begin(), piece.end());
    b.files.push_back(std::move(files));
    b.border.emplace();
    b.purpose = scalar(wish.purpose.empty() ? purpose() : wish.purpose);
    functions();
    links();
    if (!cut.border.shared.empty()) {
      std::vector<std::string> names;
      for (const auto& s : cut.border.shared) names.push_back(s.kind + " " + s.name);
      b.notes.push_back(project::TextItem{"shared without a call: " + base::join(some(names, 8), ", "), {}, 0, 0});
    }
  }

  [[nodiscard]] std::string purpose() const {
    for (const bool header : {true, false}) {
      for (const auto& f : piece) {
        const auto* lang = project::language_of(f);
        if (lang == nullptr || project::is_interface_file(f) != header) continue;
        if (auto said = comment_purpose(lang->split_interface ? text.at(f) : lead_comment(*lang, text.at(f))); !said.empty()) return said;
      }
    }
    return fmt::format("code of {}", *piece.begin());
  }

  // Functions the code shows: a card may name only these, once it shows any.
  [[nodiscard]] std::pair<std::set<std::string>, bool> shown(const std::set<std::string>& files) const {
    std::set<std::string> out;
    bool any = false;
    for (const auto& f : facts.files) {
      const auto it = files.contains(f.path) ? facts.facts.find(f.path) : facts.facts.end();
      if (it == facts.facts.end()) continue;
      for (const auto& s : it->second.symbols) {
        if (f.role != "api" && !s.exported) continue;
        any = true;
        if (s.kind == "function" || s.kind == "method" || s.kind == "command") out.insert(base::to_ident(s.name));
      }
    }
    return {out, any};
  }

  void functions() {
    const auto [names, any] = shown(piece);
    std::set<std::string> had;
    std::vector<std::string> left;
    for (const auto& c : cut.border.in) {
      const auto name = base::to_ident(last_part(c.name));
      if (!c.port || !had.insert(name).second) continue;
      if ((any && !names.contains(name)) || cut.card.ports.size() >= kMaxFns) left.push_back(last_part(c.name));
      else cut.card.ports.push_back(*c.port);
    }
    if (!cut.border.unclear.empty()) cut.card.notes.push_back(project::TextItem{"brought in without a call that could be told: " + base::join(some(cut.border.unclear, 6), ", "), {}, 0, 0});
    if (!left.empty()) cut.card.notes.push_back(project::TextItem{"others call these too: " + base::join(some(left, 8), ", "), {}, 0, 0});
  }

  void links() {
    std::map<std::string, std::set<std::string>> calls;  // block -> its functions
    for (const auto& c : cut.border.out) calls[c.block].insert(base::to_ident(last_part(c.name)));
    std::set<std::string> uses;
    for (const auto& r : refs) {
      const auto* to = piece.contains(r.from_file) && !r.to_file.empty() && !piece.contains(r.to_file) ? file(r.to_file) : nullptr;
      if (to != nullptr && !to->block.empty()) uses.insert(to->block);
    }
    for (const auto& [block, names] : calls) {
      const auto* b = schema.find(block);
      const bool named = b != nullptr && names.size() <= kMaxCalls && (b->box != project::Box::None || std::ranges::all_of(names, [&](const std::string& n) { return b->port(n) != nullptr; }));
      if (!named) {
        uses.insert(block);
        continue;
      }
      uses.erase(block);
      for (const auto& n : names) cut.card.calls.push_back(project::CallDecl{project::PortRef{block, n}, "", "", "", {}, 0, 0});
    }
    for (const auto& u : uses) cut.card.uses.push_back(project::UseDecl{u, {}, 0, 0});
  }

  // Cards that called or used the box for what is in the new piece now.
  void neighbours() {
    for (const auto& line : base::split(project::write_block(cut.card), '\n')) cut.diff += "+ " + line + "\n";
    const Names names(facts, refs, text);
    for (const auto& b : schema.blocks) {
      if (!b.external() || b.box != project::Box::None) continue;
      std::set<std::string> now_piece, still_box;  // functions it calls
      bool reads_piece = false, reads_box = false;
      for (const auto& f : facts.files) {
        if (f.block != b.id) continue;
        for (const auto& to : names.included(f.path)) {
          reads_piece = reads_piece || piece.contains(to);
          reads_box = reads_box || (file(to) != nullptr && file(to)->block == box->id);
        }
        for (const auto& d : names.bodies(f.path)) {
          for (const auto& c : d.calls) {
            const auto to = names.called(f.path, c);
            if (!to) continue;
            const auto name = base::to_ident(last_part(to.def->name));
            if (piece.contains(to.file)) now_piece.insert(name);
            else if (file(to.file)->block == box->id) still_box.insert(name);
          }
        }
      }
      if (now_piece.empty() && !reads_piece) continue;
      std::string lines;
      bool linked = false;
      for (const auto& c : b.calls) {
        if (c.target.block != box->id || !now_piece.contains(c.target.port)) continue;
        lines += fmt::format("- call    {}\n", c.target.str());
        if (cut.card.port(c.target.port) == nullptr) continue;
        lines += fmt::format("+ call    {}:{}\n", cut.card.id, c.target.port);
        linked = true;
      }
      if (!linked) lines += fmt::format("+ use     {}\n", cut.card.id);
      const bool used = std::ranges::contains(b.uses, box->id, &project::UseDecl::target);
      const bool calls_box = std::ranges::any_of(b.calls, [&](const project::CallDecl& c) { return c.target.block == box->id && !now_piece.contains(c.target.port); });
      if (used && !reads_box && still_box.empty()) lines += fmt::format("- use     {}\n", box->id);
      if (!used && !calls_box && reads_box) lines += fmt::format("+ use     {}\n", box->id);
      cut.diff += fmt::format("~ @block {}\n{}", b.id, lines);
    }
  }
};

}  // namespace

Result<Cut> plan_cut(const fs::path& root_in, const CutWish& wish) {
  auto root = base::normalize(root_in);
  auto schema = project::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  Cutting c{std::move(root), std::move(*schema)};
  return c.run(wish);
}

std::string to_text(const Cut& c) {
  constexpr std::size_t kMost = 4096;
  const auto files = c.card.file_list();
  const auto list = [](const std::vector<std::string>& all, std::size_t n) {
    std::string out;
    for (std::size_t i = 0; i < all.size() && i < n; ++i) out += (i == 0 ? "" : ", ") + all[i];
    return all.size() > n ? fmt::format("{} and {} more", out, all.size() - n) : out;
  };
  for (std::size_t rows = 40, wide = 6;; rows = rows * 2 / 3, wide = std::max<std::size_t>(wide - 1, 1)) {
    std::string out = fmt::format("{}: {} file{}, {}\n", c.card.id, files.size(), files.size() == 1 ? "" : "s", list(files, rows));
    for (std::size_t i = 0; i < c.added.size() && i < rows; ++i) out += "  taken along: " + c.added[i] + "\n";
    const auto rest = [&](std::size_t all) { return all > rows ? fmt::format("  {} more\n", all - rows) : std::string(); };
    const auto& b = c.border;
    if (b.in.empty() && b.unclear.empty()) out += "nobody outside brings it in or calls it by name\n";
    if (!b.in.empty()) out += fmt::format("others call {}:\n", b.in.size());
    for (std::size_t i = 0; i < b.in.size() && i < rows; ++i) out += fmt::format("  {}  {}:{}  from {}\n", b.in[i].signature, b.in[i].file, b.in[i].line, list(b.in[i].from, wide));
    out += rest(b.in.size());
    if (!b.unclear.empty()) out += fmt::format("others bring it in, and what they use of it could not be told: {}\n", list(b.unclear, rows));
    if (!b.out.empty()) out += fmt::format("it calls {}:\n", b.out.size());
    for (std::size_t i = 0; i < b.out.size() && i < rows; ++i) out += fmt::format("  {} of {}  {}:{}\n", b.out[i].signature, b.out[i].block, b.out[i].file, b.out[i].line);
    out += rest(b.out.size());
    if (!b.shared.empty()) out += "shared without a call:\n";
    for (std::size_t i = 0; i < b.shared.size() && i < rows; ++i) {
      out += fmt::format("  {} {}  inside: {}; outside: {}\n", b.shared[i].kind, b.shared[i].name, list(b.shared[i].inside, wide), list(b.shared[i].outside, wide));
    }
    out += rest(b.shared.size());
    if (!c.tests.empty()) out += fmt::format("old tests that name its functions: {}\n", base::join(Cutting::some(c.tests, std::min(rows, wide)), "; "));
    if (out.size() <= kMost || rows == 0) return out;
  }
}

}  // namespace kk::edit
