// The project before each task and the way back to it (docs/adr/0122).
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using List = std::vector<std::string>;

namespace {

struct Game {
  TempDir t{"snap"};
  Env data{"XDG_DATA_HOME", (t.path() / "data").string()};
  fs::path root = t / "game";
  Game() {
    write(root / "project.ksl", "@project game\nlang    python\n");
    write(root / "src/a.py", "a = 1\n");
    write(root / "src/b.py", "b = 1\n");
  }
  std::string take(const std::string& label = "", const std::string& chat = "") {
    auto s = edit::take_snapshot(root, label, chat);
    REQUIRE_MESSAGE(s, s.error().message);
    return s->id;
  }
  edit::Restored back(const std::string& id) {
    auto r = edit::restore(root, id);
    REQUIRE_MESSAGE(r, r.error().message);
    return *r;
  }
};

}  // namespace

TEST_CASE("snapshot: what was changed, added and deleted comes back, and that is taken back too") {
  Game g;
  const auto s = g.take("draw the menu");
  CHECK(s == "S-0001");
  write(g.root / "src/a.py", "a = 2\n");
  write(g.root / "src/new/c.py", "c = 1\n");
  fs::remove(g.root / "src/b.py");
  const auto changed = edit::changed_since(g.root, s);
  REQUIRE(changed);
  CHECK(changed->added == List{"src/new/c.py"});
  CHECK(changed->edited == List{"src/a.py"});
  CHECK(changed->removed == List{"src/b.py"});
  const auto r = g.back(s);
  CHECK(r.from == s);
  CHECK(r.files.count() == 3);
  CHECK(read(g.root / "src/a.py") == "a = 1\n");
  CHECK(read(g.root / "src/b.py") == "b = 1\n");
  CHECK_FALSE(fs::exists(g.root / "src/new"));  // nor the folder it left empty
  CHECK(edit::changed_since(g.root, s)->empty());
  g.back(r.before);
  CHECK(read(g.root / "src/a.py") == "a = 2\n");
  CHECK(read(g.root / "src/new/c.py") == "c = 1\n");
  CHECK_FALSE(fs::exists(g.root / "src/b.py"));
}

TEST_CASE("snapshot: an unchanged project gives the last one again, unless another chat asks") {
  Game g;
  const auto s = g.take("first", "one");
  CHECK(g.take("a question", "one") == s);
  CHECK(edit::snapshots(g.root)->front().label == "a question");  // what was asked for after it
  const auto other = g.take("first", "two");
  CHECK(other != s);
  write(g.root / "src/a.py", "a = 3\n");
  CHECK(g.take("second", "two") != other);
  const auto all = edit::snapshots(g.root);
  REQUIRE(all);
  CHECK(all->size() == 3);
  CHECK(all->front().label == "second");
  CHECK(all->front().files == 3);
}

TEST_CASE("snapshot: undo goes step by step and not into what was undone") {
  Game g;
  const auto step = [&](const std::string& text) { write(g.root / "src/a.py", text); };
  const auto undo = [&]() -> std::string {
    const auto to = edit::undo_target(g.root);
    REQUIRE(to);
    if (!to->empty()) g.back(*to);
    return *to;
  };
  CHECK(undo().empty());
  step("A");
  g.take("to B");
  step("B");
  g.take("to C");
  step("C");
  CHECK(undo() == "S-0002");
  CHECK(read(g.root / "src/a.py") == "B");
  CHECK(undo() == "S-0001");
  CHECK(read(g.root / "src/a.py") == "A");
  CHECK(undo().empty());
  g.take("to D");
  step("D");
  undo();
  CHECK(read(g.root / "src/a.py") == "A");
  CHECK(undo().empty());  // B and C were left behind
}

TEST_CASE("snapshot: twenty are kept, what only the oldest held goes with it") {
  Game g;
  write(g.root / "src/a.py", "only the first has this\n");
  g.take("0");
  const auto objects = [&] { return std::distance(fs::directory_iterator(edit::snapshot_folder(g.root) / "objects"), fs::directory_iterator()); };
  for (int i = 1; i <= 19; ++i) {
    write(g.root / "src/a.py", "a = " + std::to_string(i) + "\n");
    g.take(std::to_string(i));
  }
  const auto full = objects();
  CHECK(edit::snapshots(g.root)->back().id == "S-0001");
  write(g.root / "src/a.py", "a = 20\n");
  g.take("20");
  const auto all = edit::snapshots(g.root);
  CHECK(all->size() == edit::kMostSnapshots);
  CHECK(all->back().id == "S-0002");
  CHECK(objects() == full);  // one came, one went
  // The oldest is not thrown away by the undo that goes back to it.
  g.back("S-0002");
  CHECK(read(g.root / "src/a.py") == "a = 1\n");
}

TEST_CASE("snapshot: a file changed at once after it is seen, with the size it had") {
  Game g;
  const auto s = g.take();
  const auto when = fs::last_write_time(g.root / "src/a.py");
  write(g.root / "src/a.py", "a = 9\n");
  fs::last_write_time(g.root / "src/a.py", when);  // the clock did not go on between them
  CHECK(edit::changed_since(g.root, s)->edited == List{"src/a.py"});
}

#ifndef _WIN32
TEST_CASE("snapshot: links and the x bit are part of a file") {
  Game g;
  write(g.root / "run.sh", "true\n");
  fs::permissions(g.root / "run.sh", fs::perms::owner_exec, fs::perm_options::add);
  fs::create_symlink("a.py", g.root / "src/link.py");
  const auto s = g.take();
  fs::permissions(g.root / "run.sh", fs::perms::owner_exec, fs::perm_options::remove);
  fs::remove(g.root / "src/link.py");
  write(g.root / "src/link.py", "no link\n");
  CHECK(edit::changed_since(g.root, s)->edited == List{"run.sh", "src/link.py"});
  g.back(s);
  CHECK((fs::status(g.root / "run.sh").permissions() & fs::perms::owner_exec) != fs::perms::none);
  CHECK(fs::read_symlink(g.root / "src/link.py") == "a.py");
  CHECK(read(g.root / "src/a.py") == "a = 1\n");
  CHECK((fs::status(edit::snapshot_folder(g.root)).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
}

TEST_CASE("snapshot: nothing is written through a link out of the project") {
  Game g;
  const auto s = g.take();
  write(g.t / "elsewhere/a.py", "mine\n");
  fs::remove_all(g.root / "src");
  fs::create_directory_symlink(g.t / "elsewhere", g.root / "src");
  CHECK_FALSE(edit::restore(g.root, s));
  CHECK(read(g.t / "elsewhere/a.py") == "mine\n");
}

TEST_CASE("snapshot: nothing is changed when the project cannot be kept first") {
  Game g;
  const auto s = g.take();
  write(g.root / "src/a.py", "a = 2\n");
  const auto objects = edit::snapshot_folder(g.root) / "objects";
  fs::permissions(objects, fs::perms::owner_read | fs::perms::owner_exec);
  write(g.root / "probe", "x");
  const bool guarded = !std::ofstream(objects / "probe").good();  // not for root
  const auto r = edit::restore(g.root, s);
  fs::permissions(objects, fs::perms::owner_all);
  if (!guarded) return;
  CHECK_FALSE(r);
  CHECK(read(g.root / "src/a.py") == "a = 2\n");
}
#endif

TEST_CASE("snapshot: a file too big to keep and one git leaves out stay as they are") {
  Game g;
  write(g.root / "art/film.bin", "");
  fs::resize_file(g.root / "art/film.bin", edit::kLargestKept + 1);
  write(g.root / "build/a.o", "old");
  write(g.root / "build/CMakeCache.txt", "");
  const auto s = edit::take_snapshot(g.root, "", "");
  REQUIRE(s);
  CHECK(s->left_out == List{"art/film.bin"});
  write(g.root / "art/film.bin", "small now\n");
  write(g.root / "build/a.o", "new");
  write(g.root / "src/a.py", "a = 2\n");
  const auto r = g.back(s->id);
  CHECK(r.untouched == List{"art/film.bin"});
  CHECK(read(g.root / "art/film.bin") == "small now\n");
  CHECK(read(g.root / "build/a.o") == "new");
  CHECK(read(g.root / "src/a.py") == "a = 1\n");
}

TEST_CASE("snapshot: an undo does not take the AI away that was connected since") {
  Game g;
  const auto first = g.take();
  write(g.root / ".mcp.json", "{}\n");
  write(g.root / ".claude/settings.json", "{}\n");
  write(g.root / "src/c.py", "c = 1\n");
  CHECK((edit::changed_since(g.root, first)->added == List{"src/c.py"}));
  g.back(first);
  CHECK_FALSE(fs::exists(g.root / "src/c.py"));
  CHECK(fs::exists(g.root / ".mcp.json"));
  CHECK(fs::exists(g.root / ".claude/settings.json"));
  // What a snapshot holds of them comes back like any other file.
  write(g.root / "src/a.py", "a = 2\n");
  const auto second = g.take();
  write(g.root / ".mcp.json", "{\"other\": 1}\n");
  g.back(second);
  CHECK(read(g.root / ".mcp.json") == "{}\n");
}

TEST_CASE("snapshot: a file git leaves out since then is kept before it is overwritten, one it left out before stays") {
  Game g;
  base::RunOptions o;
  o.argv = {"git", "init", "-q"};
  o.cwd = g.root;
  REQUIRE(base::run(o));
  write(g.root / ".gitignore", "local.cfg\n");
  write(g.root / "local.cfg", "of this computer\n");
  write(g.root / "art.dat", "a sketch\n");
  const auto s = g.take();
  write(g.root / ".gitignore", "art.dat\n");
  write(g.root / "art.dat", "hours of work\n");
  CHECK((edit::changed_since(g.root, s)->removed.empty()));  // it is there
  const auto r = g.back(s);
  CHECK(read(g.root / "art.dat") == "a sketch\n");
  CHECK(read(g.root / "local.cfg") == "of this computer\n");
  CHECK_FALSE(std::ranges::contains(r.files.added, "local.cfg"));
  g.back(r.before);
  CHECK(read(g.root / "art.dat") == "hours of work\n");
  CHECK(read(g.root / "local.cfg") == "of this computer\n");
}

TEST_CASE("snapshot: what cannot be kept is named and keeps nothing else out") {
  Game g;
  write(g.root / "module/.git", "gitdir: ../.git/modules/module\n");  // a module of git
  write(g.root / "module/m.py", "m = 1\n");
  auto want = List{};
#ifndef _WIN32
  write(g.root / "src/a\\b.py", "x\n");
  write(g.root / "src/closed.py", "x\n");
  fs::permissions(g.root / "src/closed.py", fs::perms::none);
  want = {"src/a\\b.py"};
  if (!std::ifstream(g.root / "src/closed.py").good()) want.emplace_back("src/closed.py");  // not for root
#endif
  const auto s = edit::take_snapshot(g.root, "", "");
  REQUIRE_MESSAGE(s, s.error().message);
  CHECK(s->left_out == want);
  REQUIRE(edit::snapshots(g.root)->size() == 1);
  write(g.root / "module/m.py", "m = 2\n");
  CHECK(*edit::undo_target(g.root) == s->id);
  g.back(s->id);
  CHECK(read(g.root / "module/m.py") == "m = 1\n");
  CHECK(fs::exists(g.root / "module/.git"));
#ifndef _WIN32
  CHECK(fs::exists(g.root / "src/a\\b.py"));
  fs::permissions(g.root / "src/closed.py", fs::perms::owner_all);
#endif
}

TEST_CASE("snapshot: a project of which nothing is left comes back") {
  Game g;
  const auto s = g.take();
  for (const auto& e : fs::directory_iterator(g.root)) fs::remove_all(e.path());
  const auto to = edit::undo_target(g.root);
  REQUIRE_MESSAGE(to, to.error().message);
  CHECK(*to == s);
  g.back(s);
  CHECK(read(g.root / "src/a.py") == "a = 1\n");
  CHECK(fs::exists(g.root / "project.ksl"));
}

TEST_CASE("snapshot: questions do not push the work out, and one that went is measured from the next") {
  Game g;
  g.take("make the menu", "one");
  write(g.root / "src/a.py", "a = 2\n");
  std::string asked;
  for (std::size_t i = 0; i < edit::kMostSnapshots + 6; ++i) {
    const auto s = g.take("what is this?", i % 2 == 0 ? "one" : "two");
    if (i == 0) asked = s;
  }
  const auto all = edit::snapshots(g.root);
  REQUIRE(all);
  CHECK(all->back().label == "make the menu");
  CHECK(std::ranges::none_of(*all, [&](const auto& s) { return s.id == asked; }));
  const auto none = edit::changed_since(g.root, asked);
  REQUIRE_MESSAGE(none, none.error().message);
  CHECK(none->empty());
  write(g.root / "src/b.py", "b = 2\n");
  CHECK(edit::changed_since(g.root, asked)->edited == List{"src/b.py"});
  CHECK_FALSE(edit::changed_since(g.root, "S-0999"));
}

TEST_CASE("snapshot: what a full disk left of a file is no copy of it") {
  Game g;
  const auto s = g.take();
  const auto objects = edit::snapshot_folder(g.root) / "objects";
  const auto copy_of = [&](const std::string& text) -> fs::path {
    for (const auto& e : fs::directory_iterator(objects)) {
      if (read(e.path()) == text) return e.path();
    }
    return {};
  };
  const auto a = copy_of("a = 1\n");
  REQUIRE(fs::exists(a));
  fs::resize_file(a, 0);
  write(g.root / "src/b.py", "b = 2\n");
  const auto next = g.take();
  CHECK(read(a) == "a = 1\n");
  // The size is right and the text is not: nothing is touched.
  write(a, "a = 9\n");
  write(g.root / "src/a.py", "a = 2\n");
  write(g.root / "src/b.py", "b = 3\n");
  const auto r = edit::restore(g.root, next);
  REQUIRE_FALSE(r);
  CHECK_MESSAGE(base::contains(r.error().message, "damaged"), r.error().message);
  CHECK(read(g.root / "src/a.py") == "a = 2\n");
  CHECK(read(g.root / "src/b.py") == "b = 3\n");
}

#ifndef _WIN32
TEST_CASE("snapshot: a secret comes back for its owner alone") {
  Game g;
  write(g.root / ".env", "KEY=1\n");
  fs::permissions(g.root / ".env", fs::perms::owner_read | fs::perms::owner_write);
  const auto s = g.take();
  fs::remove(g.root / ".env");
  g.back(s);
  CHECK(fs::status(g.root / ".env").permissions() == (fs::perms::owner_read | fs::perms::owner_write));
}
#endif

TEST_CASE("snapshot: a text about the program does not make it another one") {
  Game g;
  write(g.root / "CMakeLists.txt", "project(x)\n");
  const auto print = *edit::fingerprint(g.root);
  write(g.root / "README.md", "# Game\n");
  write(g.root / "docs/how.rst", "how\n");
  write(g.root / "TODO.txt", "sound\n");
  CHECK(*edit::fingerprint(g.root) == print);
  write(g.root / "CMakeLists.txt", "project(y)\n");
  CHECK(*edit::fingerprint(g.root) != print);
  CHECK(edit::is_of_the_program("requirements.txt"));
  CHECK(edit::is_of_the_program("src/levels/one.txt"));
  CHECK_FALSE(edit::is_of_the_program(".karkas/tickets/T-0001.ksl"));
}

TEST_CASE("snapshot: a damaged one is refused") {
  Game g;
  const auto s = g.take();
  const auto file = edit::snapshot_folder(g.root) / (s + ".json");
  write(file, base::replace_all(read(file), "src/a.py", "../a.py"));
  const auto r = edit::restore(g.root, s);
  REQUIRE_FALSE(r);
  CHECK_MESSAGE(base::contains(r.error().message, "damaged"), r.error().message);
  CHECK_FALSE(edit::restore(g.root, "S-0099"));
  CHECK_FALSE(edit::restore(g.root, "../../x"));
}

TEST_CASE("snapshot: two taken at once are two") {
  Game g;
  std::vector<std::string> ids(4);
  {
    std::vector<std::jthread> all;
    for (std::size_t i = 0; i < ids.size(); ++i) {
      all.emplace_back([&, i] {
        const auto s = edit::take_snapshot(g.root, "", "chat" + std::to_string(i));
        ids[i] = s ? s->id : s.error().message;
      });
    }
  }
  std::ranges::sort(ids);
  CHECK_MESSAGE((ids == List{"S-0001", "S-0002", "S-0003", "S-0004"}), base::join(ids, " | "));
}

TEST_CASE("snapshot: it can be laid out elsewhere, and a print tells whether the project is another") {
  Game g;
  write(g.root / ".karkas/tickets/T-0001.ksl", "@ticket T-0001\n");
  const auto s = g.take();
  const auto print = edit::fingerprint(g.root);
  REQUIRE(print);
  write(g.root / ".karkas/tickets/T-0002.ksl", "@ticket T-0002\n");
  write(g.root / ".karkas/now.ksl", "x");
  CHECK(*edit::fingerprint(g.root) == *print);
  CHECK(edit::changed_since(g.root, s)->added == List{".karkas/tickets/T-0002.ksl"});  // what a chat noted is not in it
  write(g.root / "src/b.py", "b = 2\n");
  CHECK(*edit::fingerprint(g.root) != *print);
  const auto to = g.t / "old";
  REQUIRE(edit::write_out(g.root, s, to));
  CHECK(read(to / "src/b.py") == "b = 1\n");
  CHECK(read(to / "project.ksl") == read(g.root / "project.ksl"));
}
