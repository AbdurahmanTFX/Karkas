#pragma once
// A library in the internet without the internet: who makes blocks, the folder behind the address, and somebody else's computer.
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/base/seal.hpp"
#include "kk/base/text.hpp"
#include "kk/base/zip.hpp"
#include "kk/project/schema.hpp"
#include "kk/shop/online.hpp"
#include "kk/shop/rules.hpp"
#include "kk/test/support.hpp"


namespace kk::test_library {

namespace fs = std::filesystem;
using nlohmann::json;

inline const std::string kSecret = "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60";
inline const std::string kKey = "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
inline const std::string kAddress = "https://library.example";

inline std::string list(const std::vector<std::string>& v) { return base::join(v, "\n"); }

inline constexpr const char* kAbout =
    "# steps\n\n## What it is for\n\nCounts.\n\n## How it works\n\n`next` and `set_mode`.\n\n## Modes\n\n`up`, `down`.\n\n## Settings\n\nNone.\n\n## Example\n\nSee example.\n\n"
    "## What it does not do\n\nIt prints nothing.\n";

// A block as the library takes it.
inline std::string card(const std::string& id, int version, const std::string& by, const std::string& more, const std::string& checked) {
  auto text = base::replace_all(R"(@node steps
ru      считает шагами
find    count
group   ours
by      BY
version VERSION
MOREmode    up counts up
mode    down counts down
not     prints nothing
CHECKED
@block steps
purpose counts in steps
kind    leaf
fn      next() -> int
fn      set_mode(mode)
inv     up: every number is one more than the last
inv     down: every number is one less than the last
inv     a change of the mode goes on from the same number
give    steps.G1 computes(next_number) ev=next
give    steps.G2 limits(next_number) ev=next
give    steps.G3 keeps(next_number) ev=set_mode
proof   steps.G1 "it grows"
proof   steps.G2 "it falls"
proof   steps.G3 "it goes on"
)", "steps", id);
  text = base::replace_all(text, "BY", by);
  text = base::replace_all(text, "VERSION", std::to_string(version));
  text = base::replace_all(text, "MORE", more);
  return base::replace_all(text, "CHECKED", checked);
}

// The archive of a block with other files than it had.
using Files = std::map<std::string, std::string>;
inline std::string packed_anew(const std::string& archive, const std::function<void(Files&)>& change) {
  auto files = base::read_zip(archive);
  REQUIRE_MESSAGE(files, files.error().message);
  change(*files);
  return base::zip_text(*files);
}

// Who makes blocks, the folder behind the address, and somebody else's computer.
struct Library {
  test::TempDir ours{"ours"}, site{"site"}, box{"box"};
  fs::path store = box / "deep/in/library";      // nothing else lies in the box
  std::vector<std::string> asked;               // files somebody read
  std::map<std::string, std::string> instead;   // of a file: another text
  bool no_network = false;

  void block(const std::string& id, int version, const std::string& code = "def next(): ...\n", const std::string& by = "karkas", const std::string& more = "") const {
    test::write(ours / "words.ksl", "@words ours\ntype    next_number \"the number after this one\"\n");
    const auto dir = ours.path() / id;
    fs::remove_all(dir);
    test::write(dir / "node.ksl", card(id, version, by, more, ""));
    test::write(dir / "about.md", base::replace_all(kAbout, "steps", id));
    test::write(dir / ("python/" + id + ".py"), code + "def set_mode(mode): ...\n");
    const auto taken = more.starts_with("take    ") ? "import " + more.substr(8) : std::string();  // "take    steps\n"
    test::write(dir / "python/example/main.py", "import " + id + "\n" + taken);
    test::write(dir / ("python/tests/unit/test_" + id + ".py"),
                base::replace_all("def test_steps_G1_it_grows(): pass\ndef test_steps_G2_it_falls(): pass\ndef test_steps_G3_it_goes_on(): pass\n", "steps", id));
    const auto hash = read().find(id)->hash("python");
    test::write(dir / "node.ksl", card(id, version, by, more, "checked python code=" + hash + " all=0.95 G1=0.90 G2=0.90 G3=0.90\n"));
  }
  [[nodiscard]] shop::Catalogue read() const {
    shop::Catalogue c;
    shop::add_folder(c, ours.path());
    REQUIRE_MESSAGE(c.problems.empty(), list(c.problems));
    return c;
  }
  [[nodiscard]] Result<shop::Published> publish(const std::vector<std::string>& nodes, const std::vector<shop::Withdrawn>& withdraw = {}, const std::string& secret = kSecret) const {
    return shop::publish(read(), {.site = site.path(), .nodes = nodes, .withdraw = withdraw, .secret = secret, .date = "2026-12-25"});
  }
  void published(const std::vector<std::string>& nodes, const std::vector<shop::Withdrawn>& withdraw = {}) const {
    const auto p = publish(nodes, withdraw);
    REQUIRE_MESSAGE(p, p.error().message);
    REQUIRE(p->changed);
  }
  [[nodiscard]] shop::Get get(const std::string& address = kAddress) {
    return [this, address](const std::string& url, std::size_t most) -> Result<std::string> {
      if (no_network) return fail("http", "no route to host");
      REQUIRE(url.starts_with(address + "/"));
      const auto file = url.substr(address.size() + 1);
      asked.push_back(file);
      if (const auto it = instead.find(file); it != instead.end()) return it->second;
      if (!fs::is_regular_file(site / file)) return fail("http", "404 " + file);
      auto text = test::read(site / file);
      if (text.size() > most) return fail("http", "too long");
      return text;
    };
  }
  Result<shop::Updated> update(const std::vector<std::string>& keys = {kKey}, const std::string& address = kAddress) {
    asked.clear();
    return shop::update(get(address), store, {.address = address, .keys = keys});
  }
  Result<shop::Updated> freshen(std::chrono::seconds every = std::chrono::minutes(10), const std::string& address = kAddress) {
    asked.clear();
    return shop::freshen(get(address), store, {.address = address, .keys = {kKey}}, every);
  }
  [[nodiscard]] shop::Catalogue brought() const {
    shop::Catalogue c;
    shop::add_library(c, store);
    return c;
  }
  // A file of the site beside the catalogue: that of a block.
  [[nodiscard]] std::string file_of(const std::string& id) const {
    for (const auto& e : fs::recursive_directory_iterator(site.path())) {
      const auto name = fs::relative(e.path(), site.path()).generic_string();
      if (e.is_regular_file() && base::contains(name, id)) return name;
    }
    FAIL("no file of ", id);
    return "";
  }
  // The catalogue with another content, signed anew: what only the owner of the key can do.
  void sign_anew(const std::function<void(json&)>& change) const {
    auto whole = json::parse(test::read(site / "catalogue.json"));
    auto inner = json::parse(whole["catalogue"].get<std::string>());
    change(inner);
    whole["catalogue"] = inner.dump();
    whole["signature"] = base::sign(kSecret, inner.dump()).value();
    test::write(site / "catalogue.json", whole.dump());
  }
};

}  // namespace kk::test_library
