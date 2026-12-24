// What the commits of a project changed, in its functions, parts and blocks, and what it costs to look at that again (docs/adr/0095).
#include <doctest/doctest.h>

#include <chrono>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/cpp_facts.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/history.hpp"
#include "kk/test/code_project.hpp"

using namespace kk;
using namespace kk::guarantees;
using base::contains;

namespace {

std::string long_body(const std::string& name, const std::string& what, int lines) {
  std::string out = "int " + name + "(int n) {\n";
  for (int i = 0; i < lines; ++i) out += "  n += " + what + "(" + std::to_string(i) + ") * n;\n";
  return out + "  return n;\n}\n";
}

// io has the parts ring and log, each in its file; far has one part and is not divided on its card.
struct Repo {
  Repo()
      : project({{"io/block.ksl", "@block io\npurpose rings\nkind    leaf\nthread  any\nfn      push(n) -> int\npart    ring ring.cpp io.hpp\npart    log log.cpp\n"},
                 {"io/api/io.hpp", "#pragma once\nint push(int n);\nint note(int n);\n"},
                 {"io/impl/ring.cpp", "#include \"io.hpp\"\n" + long_body("slot", "abs", 40) + "int push(int n) { return slot(n); }\n"},
                 {"io/impl/log.cpp", "#include \"io.hpp\"\n// Notes a number.\n" + long_body("note", "labs", 60)},
                 {"far/block.ksl", "@block far\npurpose far\nkind    leaf\nthread  any\nfn      away(n) -> int\n"},
                 {"far/api/far.hpp", "#pragma once\nint away(int n);\n"},
                 {"far/impl/far.cpp", "#include \"far.hpp\"\nint away(int n) { return n; }\n"}}) {
    git({"init", "-q", "-b", "main"});
    commit("first");
  }
  std::string git(std::vector<std::string> args) {
    std::vector<std::string> argv = {"git", "-c", "user.name=o", "-c", "user.email=o@t", "-c", "commit.gpgsign=false"};
    argv.insert(argv.end(), args.begin(), args.end());
    base::RunOptions o;
    o.argv = std::move(argv);
    o.cwd = project.path();
    o.timeout = std::chrono::seconds(60);
    auto r = base::run(o);
    REQUIRE(r);
    REQUIRE_MESSAGE(r->ok(), r->output);
    return r->output;
  }
  void commit(const std::string& title) {
    git({"add", "-A"});
    git({"commit", "-q", "-m", title});
  }
  std::vector<Commit> commits(int most = 20) {
    auto c = commits_of(project.path(), most);
    REQUIRE_MESSAGE(c, (c ? "" : c.error().str()));
    return *c;
  }
  test::CodeProject project;
};

struct Cpp final : analysis::ICodeAnalyzer {
  analysis::FileFacts analyze(const analysis::CodeFile& file, std::string_view content) override { return analysis::analyze_cpp(content, file.role == "api"); }
  analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override { return {}; }
};

struct Now {
  explicit Now(const Repo& r) : schema(r.project.schema()), graph(analysis::build_units(schema, test::CodeProject::facts(schema))), a(assemble(schema, graph)) {}
  [[nodiscard]] std::string parts(const Touched& t) const {
    std::vector<std::string> ids;
    for (const auto i : t.parts) ids.push_back(a.parts[i].id());
    return base::join(ids, " ");
  }
  [[nodiscard]] std::string units(const Touched& t) const {
    std::vector<std::string> names;
    for (const auto i : t.units) names.push_back(graph.units[i].name);
    return base::join(names, " ");
  }
  Touched touched(const Commit& c) { return touched_by(a, c, analyzer); }
  project::Schema schema;
  analysis::UnitGraph graph;
  Assembly a;
  Cpp analyzer;
};

}  // namespace

TEST_CASE("history: the commits with the code before and after, the newest first") {
  Repo r;
  r.project.edit("io/impl/ring.cpp", "return slot(n);", "return slot(n) + 1;");
  test::write(r.project.path() / "README.md", "words\n");
  r.commit("one more | and \"quotes\"");
  test::write(r.project.path() / "README.md", "other words\n");
  r.commit("words only");
  r.git({"mv", "blocks/far/impl/far.cpp", "blocks/far/impl/away.cpp"});
  r.project.remove("io/impl/log.cpp");
  r.commit("moved and gone");
  const auto c = r.commits();
  REQUIRE(c.size() == 4);
  CHECK(c[0].title == "moved and gone");
  REQUIRE(c[0].files.size() == 1);  // a file that only moved has no other code
  CHECK(c[0].files[0].before == "blocks/io/impl/log.cpp");
  CHECK(c[0].files[0].after.empty());
  CHECK(contains(c[0].files[0].text_before, "// Notes a number.\nint note(int n) {"));
  CHECK(c[0].files[0].text_after.empty());
  CHECK(c[1].files.empty());
  CHECK(c[2].title == "one more | and \"quotes\"");
  REQUIRE(c[2].files.size() == 1);
  CHECK(contains(c[2].files[0].text_before, "return slot(n);"));
  CHECK(c[2].files[0].text_after == test::read(r.project.path() / "blocks/io/impl/ring.cpp"));
  CHECK(c[3].files.size() == 5);  // the first one adds every file
  CHECK(r.commits(2).size() == 2);
  CHECK_FALSE(commits_of(r.project.path() / "blocks", 5, "no-such-revision..HEAD"));
}

TEST_CASE("history: a commit touches the functions whose code changed, their parts and blocks") {
  Repo r;
  r.project.edit("io/impl/ring.cpp", "return slot(n);", "return slot(n) + 1;");
  r.project.edit("io/impl/log.cpp", "// Notes a number.", "// Notes one number.");
  r.commit("a body and a comment");
  r.project.edit("far/impl/far.cpp", "return n; }", "return n; }\nint nearer(int n) { return n - 1; }");
  r.commit("a function more");
  Now now(r);
  const auto c = r.commits();
  const auto body = now.touched(c[1]);
  CHECK(now.units(body) == "push");
  CHECK(now.parts(body) == "io:ring");
  CHECK(base::join(body.blocks, " ") == "io");
  const auto more = now.touched(c[0]);
  CHECK(now.units(more) == "nearer");
  CHECK(now.parts(more) == "far:far");
}

TEST_CASE("history: code that moved since is found by the names of its functions, what is gone is counted") {
  Repo r;
  r.project.edit("io/impl/log.cpp", "return n;", "return n + 2;");
  r.project.edit("far/impl/far.cpp", "int away(int n) { return n; }", "int away(int n) { return n; }\nint soon(int n) { return n; }");
  test::write(r.project.path() / "tools/tool.cpp", "int tool() { return 1; }\n");
  r.commit("before the move");
  r.project.edit("far/impl/far.cpp", "\nint soon(int n) { return n; }", "");
  test::write(r.project.path() / "blocks/io/impl/journal.cpp", test::read(r.project.path() / "blocks/io/impl/log.cpp"));
  r.project.remove("io/impl/log.cpp");
  r.project.edit("io/block.ksl", "part    log log.cpp", "part    log journal.cpp");
  r.commit("moved");
  Now now(r);
  const auto t = now.touched(r.commits()[1]);
  CHECK(now.units(t) == "note");
  CHECK(now.parts(t) == "far:far io:log");  // the part of the file, though its function is gone
  CHECK(base::join(t.blocks, " ") == "far io");
  CHECK(t.gone == 1);
  CHECK(base::join(t.outside, " ") == "tools/tool.cpp");
}

TEST_CASE("history: what it costs to read again after each commit, by blocks, parts and functions") {
  Repo r;
  r.project.edit("io/impl/ring.cpp", "return slot(n);", "return slot(n) + 1;");
  r.commit("one function");
  test::write(r.project.path() / "README.md", "words\n");
  r.commit("words only");
  Now now(r);
  auto commits = r.commits();
  commits.pop_back();  // the first one
  const auto p = replay(now.a, commits, now.analyzer);
  REQUIRE(p.costs.size() == 1);
  CHECK(p.without_code == 1);
  const auto& c = p.costs[0];
  CHECK(c.title == "one function");
  CHECK(c.blocks == 1);
  CHECK(c.parts == 1);
  CHECK(c.functions == 1);
  CHECK(c.by_block > c.by_part + 100);     // the notes are not read
  CHECK(c.by_part > c.by_function + 100);  // of the ring only push
  CHECK(c.by_function > 0);
  const auto text = to_text(p);
  INFO(text);
  CHECK(contains(text, "2 commits, 1 of them changed code of a block"));
  CHECK(contains(text, "its parts"));
  CHECK(contains(text, "%"));
}
