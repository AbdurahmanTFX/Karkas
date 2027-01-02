// A project or one block of it as a zip (export.hpp, docs/adr/0115).
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/export.hpp"
#include "kk/test/support.hpp"

using namespace kk;
namespace fs = std::filesystem;
using List = std::vector<std::string>;

namespace {

void game(const fs::path& root) {
  const auto leaf = [&](const std::string& id, const std::string& more) {
    const auto dir = root / "blocks" / base::replace_all(id, ".", "/");
    test::write(dir / "block.ksl", "@block " + id + "\npurpose does its work\nkind    leaf\nthread  main\nfn      go() -> void\n" + more);
    test::write(dir / "main.py", "def go(): pass\n");
  };
  test::write(root / "project.ksl", "@project game\nlang    python\n");
  test::write(root / "LICENSE", "MIT\n");
  test::write(root / "karkas.toml", "[agents]\n");
  test::write(root / "art/pig.svg", "<svg/>\n");
  test::write(root / "blocks/net/block.ksl", "@block net\npurpose talks to others\nkind    group\n");
  test::write(root / "blocks/net/AGENTS.md", "about net\n");
  leaf("net.send", "call    tools.text.cut:go\n");
  leaf("net.take", "call    net.send:go\n");
  test::write(root / "blocks/tools/block.ksl", "@block tools\npurpose helps\nkind    group\n");
  test::write(root / "blocks/tools/AGENTS.md", "about tools\n");
  test::write(root / "blocks/tools/text/block.ksl", "@block tools.text\npurpose texts\nkind    group\n");
  leaf("tools.text.cut", "call    clock:go\n");
  leaf("tools.text.join", "");
  leaf("clock", "");
  leaf("app", "call    net.send:go\n");
}

bool has(const edit::Outgoing& o, const std::string& f) { return std::ranges::find(o.files, f) != o.files.end(); }

}  // namespace

TEST_CASE("export: a project goes out whole, without what is made from it and what only this computer needs") {
  const test::TempDir t;
  const auto root = t / "game";
  game(root);
  test::write(root / "build/game.o", "xxxx");
  test::write(root / "node_modules/a/a.js", "x");
  test::write(root / ".karkas/.gitignore", "# local\nindex.db\nindex.db-*\nruns/\n");
  for (const char* f : {".karkas/index.db", ".karkas/index.db-wal", ".karkas/runs/1.jsonl", ".karkas/tickets/T-0001.ksl"}) test::write(root / f, "x");
  auto o = edit::going_out(root, {});
  REQUIRE_MESSAGE(o, o.error().message);
  CHECK(o->name == "game");
  CHECK(o->secrets.empty());
  for (const char* f : {"project.ksl", "karkas.toml", "art/pig.svg", "blocks/net/send/main.py", ".karkas/tickets/T-0001.ksl"}) CHECK_MESSAGE(has(*o, f), f);
  for (const char* f : {"build/game.o", "node_modules/a/a.js", ".karkas/index.db", ".karkas/index.db-wal", ".karkas/runs/1.jsonl"}) CHECK_FALSE_MESSAGE(has(*o, f), f);

  const auto all = edit::going_out(root, {.block = "", .everything = true});
  REQUIRE(all);
  for (const char* f : {"build/game.o", "node_modules/a/a.js", ".karkas/index.db", "project.ksl"}) CHECK_MESSAGE(has(*all, f), f);
  CHECK(all->bytes > o->bytes);
}

TEST_CASE("export: git says what belongs to the project, a key that goes along is named") {
  const test::TempDir t;
  const auto root = t / "game";
  game(root);
  test::write(root / ".gitignore", "/out/\n.env\n");
  test::write(root / "out/big.bin", "x");
  test::write(root / ".env", "KEY=1\n");
  test::write(root / "deploy/server.pem", "x");
  test::write(root / ".env.example", "KEY=\n");
  const auto git = base::run({.argv = {"git", "init", "-q"}, .cwd = root});
  if (!git || !git->ok()) return;  // no git on this computer
  const auto o = edit::going_out(root, {});
  REQUIRE(o);
  CHECK(has(*o, "project.ksl"));  // nobody added it yet
  CHECK_FALSE(has(*o, "out/big.bin"));
  CHECK_FALSE(has(*o, ".env"));
  CHECK_FALSE(std::ranges::any_of(o->files, [](const auto& f) { return f.starts_with(".git/"); }));
  CHECK(o->secrets == List{"deploy/server.pem"});
  const auto all = edit::going_out(root, {.block = "", .everything = true});
  REQUIRE(all);
  CHECK(all->secrets == List{".env", "deploy/server.pem"});
  CHECK(std::ranges::any_of(all->files, [](const auto& f) { return f.starts_with(".git/"); }));
}

TEST_CASE("export: what a language makes for itself stays out when git was not told, what somebody added to git goes along") {
  const test::TempDir t;
  const auto root = t / "game";
  game(root);
  const auto git = [&](std::vector<std::string> words) {
    words.insert(words.begin(), "git");
    base::RunOptions o;
    o.argv = std::move(words);
    o.cwd = root;
    const auto r = base::run(o);
    REQUIRE((r && r->ok()));
  };
  git({"init", "-q"});
  test::write(root / "venv/lib/kept.py", "x\n");
  git({"add", "-f", "venv/lib/kept.py"});
  test::write(root / "venv/lib/other.py", "x\n");
  test::write(root / "blocks/clock/__pycache__/main.pyc", "x");
  test::write(root / "node_modules/a/i.js", "x");
  test::write(root / "build/a.o", "x");
  test::write(root / "sub/.git", "gitdir: ../.git/modules/sub\n");
  const auto o = edit::going_out(root, {});
  REQUIRE(o);
  CHECK(has(*o, "venv/lib/kept.py"));
  CHECK(has(*o, "blocks/clock/main.py"));
  for (const char* f : {"venv/lib/other.py", "blocks/clock/__pycache__/main.pyc", "node_modules/a/i.js", "build/a.o", "sub/.git"}) CHECK_FALSE_MESSAGE(has(*o, f), f);
  git({"config", "core.fsmonitor", "/nonexistent/hook"});  // a word of git for its user, which is no name (T-0045)
  const auto told = edit::going_out(root, {});
  REQUIRE(told);
  CHECK(told->files.size() == o->files.size());
  base::remove_tree(root / ".git");
  CHECK_FALSE(has(*edit::going_out(root, {}), "sub/.git"));
}

TEST_CASE("export: a block brings what it uses, the groups they lie in are only there as cards") {
  const test::TempDir t;
  const auto root = t / "game";
  game(root);
  const auto o = edit::going_out(root, {.block = "net", .everything = true});  // of a block never the whole folder
  REQUIRE_MESSAGE(o, o.error().message);
  CHECK(o->name == "net");
  CHECK(o->start);
  CHECK_FALSE(edit::going_out(root, {})->start);
  CHECK(o->used == List{"clock", "tools.text.cut"});
  CHECK(o->files == List{"LICENSE", "blocks/clock/block.ksl", "blocks/clock/main.py", "blocks/net/AGENTS.md", "blocks/net/block.ksl", "blocks/net/send/block.ksl",
                         "blocks/net/send/main.py", "blocks/net/take/block.ksl", "blocks/net/take/main.py", "blocks/tools/block.ksl", "blocks/tools/text/block.ksl",
                         "blocks/tools/text/cut/block.ksl", "blocks/tools/text/cut/main.py", "project.ksl"});
  CHECK_FALSE(edit::going_out(root, {.block = "nobody"}));
}

TEST_CASE("export: what was laid out from the archive is the project again, its name is free") {
  const test::TempDir t;
  const auto root = t / "game";
  game(root);
  const auto o = edit::going_out(root, {.block = "net.send"});
  REQUIRE(o);
  const auto file = edit::export_file(root, *o);
  CHECK(file == base::normalize(t.path()) / "send.zip");
  const auto r = edit::export_zip(root, *o, file);
  REQUIRE_MESSAGE(r, r.error().message);
  CHECK(o->start);
  CHECK(r->files == o->files.size() + 1);  // and a start: a project has to have one
  CHECK(edit::export_file(root, *o).filename() == "send (2).zip");
  CHECK_FALSE(edit::export_zip(root, *o, file));
}

TEST_CASE("export: sizes as people read them") {
  CHECK(edit::size_text(0) == "0 B");
  CHECK(edit::size_text(999) == "999 B");
  CHECK(edit::size_text(1234) == "1.2 KB");
  CHECK(edit::size_text(999600) == "1.0 MB");
  CHECK(edit::size_text(52400000) == "52 MB");
}
