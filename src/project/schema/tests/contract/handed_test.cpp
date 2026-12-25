// Data that goes from one block through a second one to a third (docs/adr/0091).
#include <doctest/doctest.h>

#include <algorithm>

#include "kk/project/handed.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// The page of the pig game: app asks data for the texts and the tools and passes them to hud.
struct Game {
  test::TempDir d{"handed"};
  explicit Game(const std::string& lang = "html css javascript") {
    test::write(d / "project.ksl", "@project game\nlang    " + lang + "\nidea    wash a pig\n");
    card("app", "kind entry\nthread main\ncall hud:mount\ncall data:texts\ncall data:tools\ncall wash_state:create\ncall data:pig_mask\n");
    card("hud", "kind leaf\nthread main\nfn mount(root, texts, tools) -> Object\nfn update(view, state, count) -> void\ninv shows them\n");
    card("data", "kind leaf\nthread main\nfn texts() -> Object\nfn tools() -> Array\nfn pig_mask() -> Object\nfn count() -> number\ninv texts are Russian\n"
                 "note tools items: { id, label, icon_svg }\n");
    card("wash_state", "kind leaf\nthread main\nfn create(mask) -> Object\ninv starts dirty\nnote state: { mud, foam }\n");
  }
  void card(const std::string& id, const std::string& lines) {
    test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose does " + id + "\n" + lines);
  }
  project::Schema schema() {
    auto s = project::load_schema(d.path());
    REQUIRE(s);
    return *s;
  }
};

std::vector<std::string> sources(const project::Schema& s, std::string_view block) {
  std::vector<std::string> out;
  for (const auto& h : project::handed_data(s, *s.find(block))) out.push_back(h.fn + "." + h.param + " " + h.source + ":" + h.source_fn);
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace

TEST_CASE("handed: a parameter named like what a third block makes is that block's data") {
  Game g;
  const auto s = g.schema();
  // count is a number, root and view are nobody's.
  CHECK(sources(s, "hud") == std::vector<std::string>{"mount.texts data:texts", "mount.tools data:tools", "update.state wash_state:create"});
  CHECK(sources(s, "wash_state") == std::vector<std::string>{"create.mask data:pig_mask"});
  CHECK(sources(s, "app").empty());  // the entry asks for everything itself
  CHECK(sources(s, "data").empty());
  g.card("wash_state", "kind leaf\nthread main\nfn create(mask) -> Object\nfn use_tool(tool) -> Object\ninv starts dirty\n");
  CHECK(sources(g.schema(), "hud").at(1) == "mount.tools data:tools");  // use_tool() only ends like it
}

TEST_CASE("handed: a note says where the data comes from, whatever the parameter is called") {
  Game g;
  g.card("hud", "kind leaf\nthread main\nfn mount(root, labels, on_new) -> void\nfn count(root, moves) -> void\ninv shows them\n"
                "note labels: what data:texts returns, reads { title }. moves: number from data:count. on_new: a callback.\n");
  CHECK(sources(g.schema(), "hud") == std::vector<std::string>{"mount.labels data:texts"});
  g.card("hud", "kind leaf\nthread main\nfn mount(root, texts) -> void\nnote texts comes from wash_state:create, not from data\n");
  CHECK(sources(g.schema(), "hud") == std::vector<std::string>{"mount.texts wash_state:create"});  // the note goes before the name
}

TEST_CASE("handed: blocks no third one uses together hand each other nothing") {
  Game g;
  g.card("app", "kind entry\nthread main\n");
  g.card("other", "kind leaf\nthread main\nfn draw(texts) -> void\ninv draws\n");
  CHECK(sources(g.schema(), "other") == std::vector<std::string>{"draw.texts data:texts"});  // an entry may use every block
  g.card("app", "kind leaf\nthread main\n");
  CHECK(sources(g.schema(), "other").empty());
}

TEST_CASE("handed: the name of a parameter as cards write it") {
  for (const char* p : {"items", "items: Item[]", "Item[] items", "items = []", "items?", "...items", " items "}) {
    INFO(p);
    CHECK(project::param_name(p) == "items");
  }
}

TEST_CASE("handed: W14 names the data whose keys stand on no card, only where the language has no types") {
  auto w14 = [](const project::Schema& s) {
    std::vector<std::string> out;
    for (const auto& i : project::check_schema(s)) {
      if (i.code == "W14") out.push_back(i.block + " " + i.message);
    }
    return out;
  };
  Game g;
  const auto found = w14(g.schema());
  REQUIRE(found.size() == 2);  // tools and state have their notes
  CHECK(found[0] == "data hud gets its texts from texts(), and no note says what is in it: note texts: { key, key }");
  CHECK(found[1].starts_with("data wash_state gets its mask from pig_mask()"));
  g.card("wash_state", "kind leaf\nthread main\nfn create(mask) -> Object\ninv starts dirty\nnote state: { mud }\nnote mask is data:pig_mask, { width, body }\n");
  CHECK(w14(g.schema()).size() == 1);  // the block that gets it says it
  Game ts("typescript");
  CHECK(w14(ts.schema()).empty());
}
