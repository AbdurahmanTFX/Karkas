// Notes projects (docs/adr/0038): notes as text files, [[links]] read from the text, their checks.
#include <doctest/doctest.h>

#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

void notes_project(const test::TempDir& d) {
  test::write(d / "project.ksl", "@project vault\nlang notes\n");
  test::write(d / "blocks/ideas/block.ksl", "@block ideas\npurpose Идеи\nkind group\n");
  test::write(d / "blocks/ideas/game/block.ksl", "@block ideas.game\npurpose Игра про кота\nkind leaf\n");
  test::write(d / "blocks/ideas/game/note.txt", "Кот ловит мышей.\nСм. [[Музыка]] и [[ideas/story|сюжет]], ещё [[нет такой]].\n");
  test::write(d / "blocks/ideas/story/block.ksl", "@block ideas.story\npurpose Сюжет\nkind leaf\n");
  test::write(d / "blocks/ideas/story/note.txt", "[[игра про КОТА]] [[игра  про кота]]\n");
  // A note that was in the folder before Karkas: its card lists the file, spaces quoted.
  test::write(d / "blocks/music/block.ksl", "@block music\npurpose Музыка\nkind leaf\nfiles \"old notes/Музыка к игре.txt\"\n");
  test::write(d / "old notes/Музыка к игре.txt", "Ссылка на [[ideas]] — тему.\n");
}

}  // namespace

TEST_CASE("notes: [[links]] of a text, with lines, labels after '|', nothing across lines") {
  auto r = project::parse_note_refs("a [[One]] b\n[[ two | Two shown ]] [[]] [[open\nend]] [[x]]");
  REQUIRE(r.size() == 3);
  CHECK(r[0].name == "One");
  CHECK(r[0].line == 1);
  CHECK(r[1].name == "two");
  CHECK(r[1].line == 2);
  CHECK(r[2].name == "x");
  CHECK(r[2].line == 3);
}

TEST_CASE("notes: titles fold case and spaces, ids come from titles") {
  CHECK(project::fold_title("  Игра  про КОТА ") == "игра про кота");
  CHECK(project::fold_title("Ёлка Hello") == "ёлка hello");
  CHECK(project::ident_from_title("Идеи для игры") == "idei_dlya_igry");
  CHECK(project::ident_from_title("Щука и Ёж!") == "shchuka_i_yozh");
  CHECK(project::ident_from_title("2024 план") == "n_2024_plan");
  CHECK(project::ident_from_title("My Notes") == "my_notes");
  CHECK(project::ident_from_title("…") == "note");
  CHECK(base::is_ident(project::ident_from_title("Ўсё і ўсё")));
}

TEST_CASE("notes: the loader reads the links of each note, the schema draws them as ref lines") {
  test::TempDir d{"notes_schema"};
  notes_project(d);
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  CHECK(project::is_notes_project(s->project));
  const auto* game = s->find("ideas.game");
  REQUIRE(game != nullptr);
  CHECK(project::note_file(*game) == "blocks/ideas/game/note.txt");
  CHECK(project::note_file(*s->find("music")) == "old notes/Музыка к игре.txt");
  CHECK(project::note_file(*s->find("ideas")).empty());
  REQUIRE(game->refs.size() == 3);
  CHECK(game->refs[0].target == "music");       // by title
  CHECK(game->refs[1].target == "ideas.story");  // by id with '/', label after '|'
  CHECK(game->refs[2].target.empty());
  CHECK(game->refs[2].matches == 0);
  std::vector<std::string> pairs;
  for (const auto& l : s->links()) {
    if (l.kind == project::LinkKind::Ref) pairs.push_back(l.src_block + "->" + l.dst_block);
  }
  // story names the game twice: one line; music links to a topic.
  CHECK(pairs == std::vector<std::string>{"ideas.game->music", "ideas.game->ideas.story", "ideas.story->ideas.game", "music->ideas"});
  CHECK(project::to_string(project::LinkKind::Ref) == "ref");
  CHECK(project::note_link_name(*s, "ideas.game") == "Игра про кота");
  CHECK(project::note_link_name(*s, "music") == "Музыка");
}

TEST_CASE("notes: checks of a notes project - kinds, broken and ambiguous links, no checks of code") {
  test::TempDir d{"notes_check"};
  notes_project(d);
  test::write(d / "blocks/ideas/twin/block.ksl", "@block ideas.twin\npurpose Сюжет\nkind leaf\n");  // a second "Сюжет"
  test::write(d / "blocks/ideas/game/note.txt", "[[Сюжет]] [[нет такой]]\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose runs\nkind entry\n");
  test::write(d / "blocks/empty/block.ksl", "@block empty\npurpose Пустая тема\nkind group\n");
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  auto issues = project::check_schema(*s);
  std::vector<std::string> got;
  for (const auto& i : issues) got.push_back(i.code + " " + i.block + " " + i.message);
  CHECK(std::find(got.begin(), got.end(), "E10 app a notes project holds topics (group) and notes (leaf), not entry") != got.end());
  CHECK(std::find(got.begin(), got.end(), "W08 ideas.game [[нет такой]] names no note") != got.end());
  CHECK(std::find(got.begin(), got.end(), "W08 ideas.game [[Сюжет]] names 2 notes: write the id (topic.note)") != got.end());
  for (const auto& g : got) {
    CHECK_FALSE(g.starts_with("W06"));  // no guarantees asked of notes
    CHECK_FALSE(g.starts_with("E06 empty"));  // an empty topic is fine
    CHECK_FALSE(base::contains(g, "exactly one entry"));
  }
  for (const auto& i : issues) {
    if (i.code == "W08") CHECK(i.loc.file == "blocks/ideas/game/note.txt");
  }
}

TEST_CASE("notes: a listed path with spaces is written quoted and read back") {
  auto b = project::parse_block_text("@block music\npurpose Музыка\nkind leaf\nfiles \"old notes/a b.txt\" plain.txt\n", "block.ksl");
  REQUIRE(b);
  CHECK(b->file_list() == std::vector<std::string>{"old notes/a b.txt", "plain.txt"});
  auto text = project::write_block(*b);
  CHECK(base::contains(text, "files   \"old notes/a b.txt\" plain.txt"));
  auto again = project::parse_block_text(text, "block.ksl");
  REQUIRE(again);
  CHECK(again->file_list() == b->file_list());
}

// --- Markdown notes (docs/adr/0040) ---------------------------------------------------------------------

TEST_CASE("notes: a note's own text is note.md, a note written before keeps its note.txt") {
  test::TempDir d{"notes_md_file"};
  test::write(d / "project.ksl", "@project vault\nlang notes\n");
  test::write(d / "blocks/old/block.ksl", "@block old\npurpose Старая\nkind leaf\n");
  test::write(d / "blocks/old/note.txt", "текст\n");
  test::write(d / "blocks/new/block.ksl", "@block new\npurpose Новая\nkind leaf\n");  // nothing written yet
  test::write(d / "blocks/both/block.ksl", "@block both\npurpose Обе\nkind leaf\n");
  test::write(d / "blocks/both/note.txt", "old\n");
  test::write(d / "blocks/both/note.md", "new\n");
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  CHECK(project::note_file(*s->find("old")) == "blocks/old/note.txt");
  CHECK(project::note_file(*s->find("new")) == "blocks/new/note.md");
  CHECK(project::note_file(*s->find("both")) == "blocks/both/note.md");
}

TEST_CASE("notes: the note file a Markdown link names") {
  CHECK(project::note_link_file("blocks/a/note.md", "../b/note.md") == "blocks/b/note.md");
  CHECK(project::note_link_file("vault/Index.md", "My%20Note.md#part") == "vault/My Note.md");
  CHECK(project::note_link_file("vault/Index.md", "sub/x.txt") == "vault/sub/x.txt");
  CHECK(project::note_link_file("vault/Index.md", "/top.markdown") == "top.markdown");
  CHECK_FALSE(project::note_link_file("vault/Index.md", "https://a.org/x.md"));
  CHECK_FALSE(project::note_link_file("vault/Index.md", "#part"));
  CHECK_FALSE(project::note_link_file("vault/Index.md", "pic.png"));
  CHECK_FALSE(project::note_link_file("vault/Index.md", "Other Note"));  // no extension: not a note's file
}

TEST_CASE("notes: in a Markdown note [text](file.md) links a note like [[name]], code and other files are no links") {
  test::TempDir d{"notes_md_links"};
  test::write(d / "project.ksl", "@project vault\nlang notes\n");
  test::write(d / "blocks/a/block.ksl", "@block a\npurpose План\nkind leaf\n");
  test::write(d / "blocks/a/note.md",
              "# План\nСм. [бюджет](../b/note.md), [[Идеи]] и [нет](nope.md).\n[сайт](https://x.org) ![](pic.png) [файл](doc.pdf)\n"
              "```\n[код](../b/note.md)\n```\n[старая](<../../vault/My Note.md>)\n");
  test::write(d / "blocks/b/block.ksl", "@block b\npurpose Бюджет\nkind leaf\n");
  test::write(d / "blocks/c/block.ksl", "@block c\npurpose Идеи\nkind leaf\nfiles \"vault/My Note.md\"\n");
  test::write(d / "vault/My Note.md", "[назад](/blocks/a/note.md)\n");
  test::write(d / "blocks/t/block.ksl", "@block t\npurpose Текст\nkind leaf\n");
  test::write(d / "blocks/t/note.txt", "[не ссылка](../b/note.md)\n");  // a .txt note: no Markdown links
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  const auto* a = s->find("a");
  REQUIRE(a != nullptr);
  REQUIRE(a->refs.size() == 4);
  // By line; on one line the [[links]] first.
  CHECK(a->refs[0].target == "c");  // [[Идеи]]
  CHECK(a->refs[0].path.empty());
  CHECK(a->refs[1].target == "b");
  CHECK(a->refs[1].path == "blocks/b/note.md");
  CHECK(a->refs[1].line == 2);
  CHECK(a->refs[2].matches == 0);
  CHECK(a->refs[2].path == "blocks/a/nope.md");
  CHECK(a->refs[3].target == "c");
  CHECK(a->refs[3].line == 7);
  CHECK(s->find("c")->refs.size() == 1);
  CHECK(s->find("c")->refs[0].target == "a");
  CHECK(s->find("t")->refs.empty());
  std::vector<std::string> pairs;
  for (const auto& l : s->links()) {
    if (l.kind == project::LinkKind::Ref) pairs.push_back(l.src_block + "->" + l.dst_block);
  }
  CHECK(pairs == std::vector<std::string>{"a->c", "a->b", "c->a"});
  std::vector<std::string> w08;
  for (const auto& i : project::check_schema(*s)) {
    if (i.code == "W08") w08.push_back(i.message + " @" + i.loc.file + ":" + std::to_string(i.loc.line));
  }
  CHECK(w08 == std::vector<std::string>{"the link (nope.md) names no note: blocks/a/nope.md is not a note's file @blocks/a/note.md:2"});
}

TEST_CASE("notes: words inside a Markdown link are no mention") {
  auto at = project::find_mentions("см. [Бюджет](money.md) и Бюджет", "Бюджет");
  REQUIRE(at.size() == 1);
  CHECK(at[0] == std::string("см. [Бюджет](money.md) и ").size());
}

// --- images (docs/adr/0041) ---------------------------------------------------------------------------------

TEST_CASE("notes: the file an image shows - relative, from the root, by name nearest to the note, URLs never") {
  test::TempDir d{"notes_media"};
  test::write(d / "blocks/a/note.md", "x");
  test::write(d / "blocks/a/pic.png", "png");
  test::write(d / "img/x.png", "png");
  test::write(d / "top.png", "png");
  test::write(d / "assets/sub/deep.png", "png");
  test::write(d / "blocks/a/att/dup.png", "png");
  test::write(d / "other/dup.png", "png");
  test::write(d / ".hidden/deep2.png", "png");
  test::write(d / "my notes/a b.png", "png");
  project::MediaFinder f(d.path());
  CHECK(f.find("blocks/a/note.md", "pic.png", false) == "blocks/a/pic.png");
  CHECK(f.find("blocks/a/note.md", "../../img/x.png", false) == "img/x.png");
  CHECK(f.find("blocks/a/note.md", "/img/x.png", false) == "img/x.png");
  CHECK(f.find("blocks/a/note.md", "/my%20notes/a%20b.png", false) == "my notes/a b.png");
  CHECK_FALSE(f.find("blocks/a/note.md", "missing.png", false));
  CHECK_FALSE(f.find("blocks/a/note.md", "https://example.org/x.png", false));
  CHECK(f.find("blocks/a/note.md", "pic.png", true) == "blocks/a/pic.png");  // the note's folder
  CHECK(f.find("blocks/a/note.md", "top.png", true) == "top.png");           // the project root
  CHECK(f.find("blocks/a/note.md", "deep.png", true) == "assets/sub/deep.png");  // by name
  CHECK(f.find("blocks/a/note.md", "dup.png", true) == "blocks/a/att/dup.png");  // nearest to the note
  CHECK(f.find("other/n.md", "dup.png", true) == "other/dup.png");
  CHECK_FALSE(f.find("blocks/a/note.md", "deep2.png", true));  // hidden folders are skipped
}

TEST_CASE("notes: the loader reads a Markdown note's images, an embed of an image is no link, W09 for a missing one") {
  test::TempDir d{"notes_media_load"};
  test::write(d / "project.ksl", "@project vault\nlang notes\n");
  test::write(d / "blocks/a/block.ksl", "@block a\npurpose План\nkind leaf\n");
  test::write(d / "blocks/a/note.md",
              "![схема](pic.png)\n![[deep.png|300]] [[Бюджет]]\n![нет](missing.png)\n![сеть](https://x.org/a.png)\n![[gone.jpg]]\n");
  test::write(d / "blocks/a/pic.png", "png");
  test::write(d / "assets/deep.png", "png");
  test::write(d / "blocks/b/block.ksl", "@block b\npurpose Бюджет\nkind leaf\n");
  test::write(d / "blocks/t/block.ksl", "@block t\npurpose Текст\nkind leaf\n");
  test::write(d / "blocks/t/note.txt", "![x](nothing.png)\n");  // a .txt note has no images
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  const auto* a = s->find("a");
  REQUIRE(a != nullptr);
  REQUIRE(a->media.size() == 4);  // the URL is left out
  CHECK(a->media[0].file == "blocks/a/pic.png");
  CHECK(a->media[1].wiki);
  CHECK(a->media[1].file == "assets/deep.png");
  CHECK(a->media[2].file.empty());
  CHECK(a->media[3].file.empty());
  REQUIRE(a->refs.size() == 1);  // [[Бюджет]]; ![[deep.png]] is no link
  CHECK(a->refs[0].target == "b");
  CHECK(s->find("t")->media.empty());
  std::vector<std::string> w;
  for (const auto& i : project::check_schema(*s)) {
    if (i.code == "W08" || i.code == "W09") w.push_back(i.code + " " + i.message + " @" + std::to_string(i.loc.line));
  }
  CHECK(w == std::vector<std::string>{"W09 image missing.png not found @3", "W09 image ![[gone.jpg]] not found @5"});
  CHECK(project::find_mentions("![[Бюджет.png]] Бюджет", "Бюджет") == std::vector<std::size_t>{std::string("![[Бюджет.png]] ").size()});
}
