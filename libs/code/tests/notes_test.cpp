#include <doctest/doctest.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "kk/code/drift.hpp"
#include "kk/code/init.hpp"
#include "kk/code/notes.hpp"
#include "kk/core/notes.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("notes: links added and removed from the schema, titles changed with the links that named them") {
  test::TempDir d{"vault_edit"};
  test::write(d / "project.ksl", "@project vault\nlang notes\n");
  test::write(d / "blocks/game/block.ksl", "@block game\npurpose Игра про кота\nkind leaf\n");
  test::write(d / "blocks/game/note.txt", "Кот. См. [[Сюжет|историю]] и [[story]].");
  test::write(d / "blocks/story/block.ksl", "@block story\npurpose Сюжет\nkind leaf\n");
  test::write(d / "blocks/music/block.ksl", "@block music\npurpose Музыка\nkind leaf\n");  // no text yet
  auto load = [&] {
    auto s = core::load_schema(d.path());
    REQUIRE(s);
    return std::move(*s);
  };
  // A link from a note without a file yet: the file is made, Markdown (docs/adr/0040).
  REQUIRE(code::add_note_link(load(), "music", "game"));
  CHECK(test::read(d / "blocks/music/note.md") == "[[Игра про кота]]\n");
  CHECK_FALSE(std::filesystem::exists(d / "blocks/music/note.txt"));
  REQUIRE(code::add_note_link(load(), "game", "music"));
  CHECK(test::read(d / "blocks/game/note.txt") == "Кот. См. [[Сюжет|историю]] и [[story]].\n[[Музыка]]\n");

  // The title changes: [[Сюжет|историю]] follows (its shown text kept), [[story]] (by id) stays.
  auto changed = code::retitle_note(load(), "story", "Сюжет игры");
  REQUIRE(changed);
  CHECK(*changed == std::vector<std::string>{"game"});
  CHECK(test::read(d / "blocks/game/note.txt") == "Кот. См. [[Сюжет игры|историю]] и [[story]].\n[[Музыка]]\n");
  CHECK(load().find("story")->purpose.value == "Сюжет игры");
  CHECK_FALSE(code::retitle_note(load(), "story", "  "));

  // Every link to story goes: plain text stays.
  auto n = code::remove_note_link(load(), "game", "story");
  REQUIRE(n);
  CHECK(*n == 2);
  CHECK(test::read(d / "blocks/game/note.txt") == "Кот. См. историю и story.\n[[Музыка]]\n");
  int refs = 0;
  for (const auto& l : load().links()) refs += l.kind == core::LinkKind::Ref && l.dst_block == "story" ? 1 : 0;
  CHECK(refs == 0);
  CHECK_FALSE(code::add_note_link(load(), "game", "nothing"));
}

TEST_CASE("notes: plain words that name another note are links to suggest, one click makes them links") {
  test::TempDir d{"vault_mentions"};
  test::write(d / "project.ksl", "@project vault\nlang notes\n");
  test::write(d / "blocks/game/block.ksl", "@block game\npurpose Игра про кота\nkind leaf\n");
  test::write(d / "blocks/game/note.txt", "Главное — музыка.\nЕщё в игре про кота нужен СЮЖЕТ, см. [[Сюжет]].\nИгра про котан\n");
  test::write(d / "blocks/story/block.ksl", "@block story\npurpose Сюжет\nkind leaf\n");
  test::write(d / "blocks/story/note.txt", "Кот идёт домой. Игра про кота — это квест.\n");
  test::write(d / "blocks/music/block.ksl", "@block music\npurpose Музыка\nkind leaf\n");
  test::write(d / "blocks/ab/block.ksl", "@block ab\npurpose Ки\nkind leaf\n");  // too short to look for
  auto load = [&] {
    auto s = core::load_schema(d.path());
    REQUIRE(s);
    return std::move(*s);
  };
  CHECK(core::find_mentions("Музыкальная музыка, [[Музыка]] (МУЗЫКА)", "Музыка") == std::vector<std::size_t>{23, 55});
  CHECK(core::lower_text("ЁЖ Hello") == "ёж hello");
  CHECK(core::lower_text("ЁЖ Hello").size() == std::string("ЁЖ Hello").size());

  // game names music (no link yet); story it links already; "Ки" is too short.
  auto in_game = code::unlinked_mentions(load(), "game");
  REQUIRE(in_game.size() == 1);
  CHECK(in_game[0].dst == "music");
  CHECK(in_game[0].line == 1);
  CHECK(in_game[0].text == "Главное — музыка.");
  // story names the game without a link; game names itself ("в игре про кота" is another word form, "котан" no word).
  auto of_game = code::mentions_of(load(), "game");
  REQUIRE(of_game.size() == 1);
  CHECK(of_game[0].src == "story");

  REQUIRE(code::link_mention(load(), "story", "game"));
  CHECK(test::read(d / "blocks/story/note.txt") == "Кот идёт домой. [[Игра про кота]] — это квест.\n");
  REQUIRE(code::link_mention(load(), "game", "music"));
  CHECK(test::read(d / "blocks/game/note.txt") == "Главное — [[музыка]].\nЕщё в игре про кота нужен СЮЖЕТ, см. [[Сюжет]].\nИгра про котан\n");
  CHECK(code::mentions_of(load(), "game").empty());
  auto again = code::link_mention(load(), "story", "game");
  REQUIRE(again);
  CHECK_FALSE(*again);  // nothing left to link
}

TEST_CASE("notes: removing a line on the schema makes a Markdown note's [text](file.md) links text") {
  test::TempDir d{"md_unlink"};
  test::write(d / "project.ksl", "@project vault\nlang notes\n");
  test::write(d / "blocks/a/block.ksl", "@block a\npurpose План\nkind leaf\n");
  test::write(d / "blocks/a/note.md", "См. [**бюджет**](../b/note.md), [[Бюджет]] и [идеи](../c/note.md).\n`[код](../b/note.md)`\n");
  test::write(d / "blocks/b/block.ksl", "@block b\npurpose Бюджет\nkind leaf\n");
  test::write(d / "blocks/c/block.ksl", "@block c\npurpose Идеи\nkind leaf\n");
  auto s = core::load_schema(d.path());
  REQUIRE(s);
  auto n = code::remove_note_link(*s, "a", "b");
  REQUIRE(n);
  CHECK(*n == 2);
  CHECK(test::read(d / "blocks/a/note.md") == "См. **бюджет**, Бюджет и [идеи](../c/note.md).\n`[код](../b/note.md)`\n");
}

TEST_CASE("notes: a plain word inside a Markdown link is no mention to link") {
  test::TempDir d{"md_mentions"};
  test::write(d / "project.ksl", "@project vault\nlang notes\n");
  test::write(d / "blocks/a/block.ksl", "@block a\npurpose План\nkind leaf\n");
  test::write(d / "blocks/a/note.md", "[Бюджет](https://example.org/budget) — смета.\n");
  test::write(d / "blocks/b/block.ksl", "@block b\npurpose Бюджет\nkind leaf\n");
  auto s = core::load_schema(d.path());
  REQUIRE(s);
  CHECK(code::unlinked_mentions(*s, "a").empty());
}
