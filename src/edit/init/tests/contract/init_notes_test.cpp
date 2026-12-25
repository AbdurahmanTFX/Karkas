// Notes projects (docs/adr/0038): a folder of .txt notes becomes a notes project by itself; its files stay
// where they are, folders become topics.
#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "kk/edit/init.hpp"
#include "kk/edit/notes.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("notes: init finds the notes of a folder, makes topics and notes for them, keeps the files") {
  test::TempDir d{"my_notes"};
  test::write(d / "Покупки.txt", "молоко\n");
  test::write(d / "Проекты/Игра про кота.txt", "См. [[Покупки]].\n");
  test::write(d / "Проекты/Сюжет/Глава 1.txt", "[[Игра про кота]]\n");
  test::write(d / ".git/HEAD.txt", "hidden\n");
  test::write(d / "build/out.txt", "build tree\n");
  CHECK(edit::has_notes(d.path()));
  CHECK_FALSE(edit::has_code(d.path()));
  auto r = edit::init_project(d.path());
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(r->notes);
  CHECK(test::read(d / "project.ksl").find("lang    notes") != std::string::npos);
  CHECK_FALSE(std::filesystem::exists(d / "CMakeLists.txt"));
  CHECK_FALSE(std::filesystem::exists(d / "CLAUDE.md"));
  CHECK(test::read(d / "karkas.toml").find("notes = \"medium\"") != std::string::npos);  // the assistant's models
  CHECK(test::read(d / "Покупки.txt") == "молоко\n");  // untouched
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  CHECK(project::is_notes_project(s->project));
  const auto* buy = s->find("pokupki");
  REQUIRE(buy != nullptr);
  CHECK(buy->purpose.value == "Покупки");
  CHECK(project::note_file(*buy) == "Покупки.txt");
  const auto* topic = s->find("proekty");
  REQUIRE(topic != nullptr);
  CHECK(topic->kind == project::BlockKind::Group);
  CHECK(topic->purpose.value == "Проекты");
  const auto* game = s->find("proekty.igra_pro_kota");
  REQUIRE(game != nullptr);
  CHECK(project::note_file(*game) == "Проекты/Игра про кота.txt");
  REQUIRE(s->find("proekty.syuzhet.glava_1") != nullptr);
  CHECK(s->find("git") == nullptr);
  CHECK(s->find("build") == nullptr);
  int refs = 0;
  for (const auto& l : s->links()) refs += l.kind == project::LinkKind::Ref ? 1 : 0;
  CHECK(refs == 2);
  for (const auto& i : project::check_schema(*s)) CHECK_MESSAGE(i.severity != 'E', i.str());
  CHECK(r->imported.size() == 5);  // 2 topics, 3 notes

  // A new file later: only it gets a card; the topic is the same.
  test::write(d / "Проекты/Идеи.txt", "...\n");
  auto again = edit::import_notes(d.path());
  REQUIRE(again);
  CHECK(again->topics.empty());
  CHECK(again->notes == std::vector<std::string>{"proekty.idei"});
}

TEST_CASE("notes: a folder with code stays a code project, an empty one too unless notes are asked for") {
  test::TempDir code_dir{"with_code"};
  test::write(code_dir / "main.cpp", "int main() {}\n");
  test::write(code_dir / "README.txt", "readme\n");
  auto c = edit::init_project(code_dir.path());
  REQUIRE(c);
  CHECK_FALSE(c->notes);
  CHECK(test::read(code_dir / "project.ksl").find("lang    cpp") != std::string::npos);

  test::TempDir empty{"empty_one"};
  auto e = edit::init_project(empty.path());
  REQUIRE(e);
  CHECK_FALSE(e->notes);

  test::TempDir asked{"asked_notes"};
  auto n = edit::init_project(asked.path(), "my thoughts", edit::ProjectKind::Notes);
  REQUIRE(n);
  CHECK(n->notes);
  CHECK(n->imported.empty());
  auto s = project::load_schema(asked.path());
  REQUIRE(s);
  CHECK(project::is_notes_project(s->project));
  CHECK(s->project.idea.value == "my thoughts");
}

TEST_CASE("notes: init takes Markdown notes too, README and the like alone are no notes") {
  test::TempDir d{"md_vault"};
  test::write(d / "Index.md", "# Указатель\nСм. [план](Проекты/План%20игры.md).\n");
  test::write(d / "Проекты/План игры.md", "- [ ] сюжет\n");
  test::write(d / "Проекты/old.markdown", "x\n");
  test::write(d / "Покупки.txt", "молоко\n");
  CHECK(edit::has_notes(d.path()));
  auto r = edit::init_project(d.path());
  REQUIRE_MESSAGE(r, (r ? "" : r.error().message));
  CHECK(r->notes);
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  const auto* index = s->find("index");
  REQUIRE(index != nullptr);
  CHECK(index->purpose.value == "Index");
  CHECK(project::note_file(*index) == "Index.md");
  REQUIRE(s->find("proekty.plan_igry") != nullptr);
  CHECK(project::note_file(*s->find("proekty.plan_igry")) == "Проекты/План игры.md");
  REQUIRE(s->find("proekty.old") != nullptr);
  REQUIRE(s->find("pokupki") != nullptr);
  REQUIRE(index->refs.size() == 1);
  CHECK(index->refs[0].target == "proekty.plan_igry");

  test::TempDir repo{"fresh_repo"};
  test::write(repo / "README.md", "# My app\n");
  test::write(repo / "LICENSE.txt", "MIT\n");
  CHECK_FALSE(edit::has_notes(repo.path()));
  test::write(repo / "ideas.md", "мысли\n");
  CHECK(edit::has_notes(repo.path()));
}
