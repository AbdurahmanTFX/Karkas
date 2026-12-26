// The owner signs approved blocks in the window (docs/adr/0117). A script stands in for karkas.
#ifndef _WIN32  // the script is one of a shell (docs/adr/0046)
#include <doctest/doctest.h>
#include <sys/stat.h>

#include <chrono>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/gui/library_signature.hpp"
#include "kk/test/screen.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

struct Owner {
  test::Screen screen;
  test::TempDir p;
  gui::LibrarySignature signature;

  explicit Owner(const std::string& answers) : signature(p.path(), script(p, answers), [] {}, p / "library-signing.key") {}
  static std::filesystem::path script(const test::TempDir& p, const std::string& answers) {
    test::write(p / "karkas", "#!/bin/sh\necho \"$@\" >> '" + (p / "asked").string() + "'\ncase \"$*\" in\n" + answers + "\nesac\n");
    chmod((p / "karkas").c_str(), 0700);
    return p / "karkas";
  }
  const gui::LibrarySignature::Now& heard() {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (signature.now().runs && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return signature.now();
  }
};

constexpr const char* kTwo = R"(*--look*) echo '{"blocks":[{"name":"ann/steps","version":1,"sha256":"aa","tests":"hold"},{"name":"bob/hops","version":2,"sha256":"bb","tests":"fail"}],"left":["cy/x 1: no"]}' ;;
*--yes*) echo '{"blocks":[],"left":["bob/hops 2: the address gave another file"],"done":["ann/steps 1"]}' ;;)";

}  // namespace

TEST_CASE("signature: only where the key of the library lies") {
  {
    Owner o(kTwo);
    CHECK_FALSE(o.signature.offered());
  }
  Owner with(kTwo);
  test::write(with.p / "library-signing.key", "secret");
  CHECK(with.signature.offered());
}

TEST_CASE("signature: a look signs nothing, what holds is ticked, what does not is left to the owner") {
  Owner o(kTwo);
  o.signature.look();
  const auto& now = o.heard();
  CHECK(now.looked);
  CHECK(now.waits.blocks.size() == 2);
  CHECK(now.waits.left == std::vector<std::string>{"cy/x 1: no"});
  CHECK(o.signature.ticked == std::set<std::string>{"aa"});
  CHECK_FALSE(base::contains(test::read(o.p / "asked"), "--yes"));
}

TEST_CASE("signature: a yes is said to the ticked archives by their sums, what was signed goes from the list") {
  Owner o(kTwo);
  o.signature.look();
  o.heard();
  o.signature.ticked = {"aa", "bb"};
  o.signature.sign();
  const auto& now = o.heard();
  CHECK(base::contains(test::read(o.p / "asked"), "--yes aa --yes bb"));
  CHECK(now.done == std::vector<std::string>{"ann/steps 1"});
  REQUIRE(now.waits.blocks.size() == 1);
  CHECK(now.waits.blocks[0].name == "bob/hops");
  CHECK(now.waits.left == std::vector<std::string>{"bob/hops 2: the address gave another file"});
}

TEST_CASE("signature: a block that was taken back between the look and the yes is not called signed") {
  Owner o("*--look*) echo '{\"blocks\":[{\"name\":\"ann/steps\",\"version\":1,\"sha256\":\"aa\",\"tests\":\"hold\"}],\"left\":[]}' ;;\n*--yes*) echo '{\"blocks\":[],\"left\":[],\"done\":[]}' ;;");
  o.signature.look();
  o.heard();
  o.signature.sign();
  const auto& now = o.heard();
  CHECK(now.done.empty());
  CHECK(now.waits.blocks.empty());
  REQUIRE(now.waits.left.size() == 1);
  CHECK(base::contains(now.waits.left[0], "ann/steps 1: "));
}

TEST_CASE("signature: nothing ticked asks nothing, a failure says why and keeps the list") {
  Owner o(std::string("*--look*) echo '{\"blocks\":[{\"name\":\"ann/steps\",\"version\":1,\"sha256\":\"aa\",\"tests\":\"hold\"}],\"left\":[]}' ;;\n*--yes*) echo 'error: no route to host' >&2; exit 1 ;;"));
  o.signature.look();
  o.heard();
  o.signature.ticked.clear();
  o.signature.sign();
  CHECK_FALSE(o.signature.now().runs);
  o.signature.ticked = {"aa"};
  o.signature.sign();
  const auto& now = o.heard();
  CHECK(base::contains(now.error, "no route to host"));
  CHECK(now.waits.blocks.size() == 1);
  CHECK(now.done.empty());
}
#endif
