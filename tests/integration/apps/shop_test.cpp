// karkas shop from the question to tested code in a project (docs/adr/0096), over the program itself: found, taken, approved, its tests
// pass there, and a block goes back into a folder of nodes as it came.
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/advice.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/seal.hpp"
#include "kk/base/text.hpp"
#include "kk/base/zip.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/test/ai_server.hpp"
#include "kk/test/own_agents.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using base::contains;

namespace {

// A new project whose tests need nothing but the interpreter.
struct Project {
  explicit Project(const std::string& lang) {
    test::write(d / "project.ksl", "@project prices\nlang    " + lang + "\n");
    test::write(d / "blocks/app/block.ksl", "@block app\npurpose shows the prices\nkind    entry\nthread  main\n");
    if (lang == "python") {
      test::write(d / "blocks/app/main.py", "print('prices')\n");
      test::write(d / "tests/run.py",
                  "import pathlib, subprocess, sys\n"
                  "cases = sorted(pathlib.Path('blocks').rglob('test_*.py'))\n"
                  "for case in cases:\n"
                  "    if subprocess.run([sys.executable, '-B', str(case)]).returncode:\n"
                  "        sys.exit(f'{case} fails')\n"
                  "print(f'{len(cases)} files pass')\n");
      test::write(d / "karkas.toml", "[test]\ncommand = \"python3 tests/run.py\"\n");
    }
    if (lang == "javascript") {
      test::write(d / "blocks/app/main.js", "console.log('prices');\n");
      test::write(d / "karkas.toml", "[test]\ncommand = \"node --test\"\n");
    }
    if (lang == "cpp") test::write(d / "blocks/app/impl/main.cpp", "int main() { return 0; }\n");
  }
  std::string karkas(std::vector<std::string> args, int code = 0) const {
    base::RunOptions o;
    o.argv = {KK_KARKAS};
    args.insert(args.end(), {"--project", d.path().string()});
    o.argv.insert(o.argv.end(), args.begin(), args.end());
    o.cwd = d.path();
    o.env = {{"XDG_CONFIG_HOME", (d / "nobody").string()}};  // not the settings of whoever runs the tests: they may name a real AI
    test::OwnAgents::hand_on(o.env);
    o.timeout = std::chrono::seconds(300);
    const auto x = base::run(o);
    REQUIRE(x);
    CAPTURE(base::join(args, " "));
    REQUIRE_MESSAGE(x->exit_code == code, x->output);
    return base::replace_all(x->output, "\r\n", "\n");  // Windows
  }
  [[nodiscard]] bool has(const std::string& file) const { return std::filesystem::exists(d / file); }
  test::TempDir d{"shop"};
};

// A computer without this program says nothing of the case.
bool missing(const std::string& program) {
  if (!base::find_installed(program).empty()) return false;
  MESSAGE("there is no ", program, " here");
  return true;
}

// SQLite comes with Python, and with Node from 22.13 on.
bool without_sqlite(const std::string& lang) {
  if (lang == "python") return false;
  base::RunOptions o;
  o.argv = {base::find_installed("node"), "-e", "require('node:sqlite')"};
  const auto r = base::run(o);
  if (r && r->exit_code == 0) return false;
  MESSAGE("this Node has no node:sqlite");
  return true;
}

const std::vector<std::pair<std::string, std::string>> kLight = {{"python", "python3"}, {"javascript", "node"}};  // no build

}  // namespace

TEST_CASE("shop: found, taken, approved, and its tests pass in the project (ADR 0096)") {
  for (const auto& [lang, program] : kLight) {
    if (missing(program)) continue;
    CAPTURE(lang);
    const Project p(lang);
    const std::string end = lang == "python" ? ".py" : ".js";
    CHECK(contains(p.karkas({"shop", "find", "sign", "in"}), "login"));
    CHECK(contains(p.karkas({"shop", "find", "вход", "--ru"}), "login"));
    CHECK(contains(p.karkas({"shop", "show", "login"}), "G1"));
    const auto taken = p.karkas({"shop", "take", "login", "--for", "app"});
    CHECK_MESSAGE(contains(taken, "karkas approve C-0001"), taken);
    CHECK_FALSE(p.has("blocks/login/login" + end));  // nobody has approved it
    p.karkas({"approve", "C-0001"});
    for (const char* node : {"login", "passwords", "sessions", "rate_limiter"}) CHECK_MESSAGE(p.has(std::string("blocks/") + node + "/" + node + end), node);
    CHECK(contains(test::read(p.d / "blocks/app/block.ksl"), "login:"));
    const auto check = p.karkas({"check"});
    CHECK_MESSAGE(contains(check, "0 errors"), check);
    p.karkas({"test"});
    const auto card = p.karkas({"spec", "card", "login"});
    CHECK_MESSAGE(contains(card, "G1"), card);
    // The same again would be a second block of that name.
    CHECK(contains(p.karkas({"shop", "take", "login"}, 1), "login"));
  }
}

TEST_CASE("shop: all nodes live beside each other in one project (ADR 0096)") {
  const auto c = shop::open_shop({}, {});
  for (const auto& [lang, program] : kLight) {
    if (missing(program)) continue;
    CAPTURE(lang);
    const Project p(lang);
    std::vector<std::string> take = {"shop", "take"};
    for (const auto& n : c.nodes) {
      if (n.block && !n.files_of(lang).empty()) take.push_back(n.id);
    }
    REQUIRE(take.size() > 20);
    p.karkas(take);
    p.karkas({"approve", "C-0001"});
    const auto check = p.karkas({"check"});
    CHECK_MESSAGE(contains(check, "0 errors"), check);
    p.karkas({"test"});
  }
}

TEST_CASE("shop: a block of a folder is laid by the approval that did not name the folder (ADR 0123)") {
  Project p("python");
  const auto node = [&](const std::string& folder) {
    test::write(p.d / (folder + "/doubler/node.ksl"),
                "@node doubler\nby      me\nfind    double twice\ngroup   data\nversion 1\n\n@block doubler\npurpose doubles a number\nkind    leaf\nthread  any\nest     S\n"
                "fn      double(n) -> int\ninv     the result is twice the number\ngive    doubler.G1 computes(double) ev=double\nproof   doubler.G1 \"twice\"\n");
    test::write(p.d / (folder + "/doubler/python/doubler.py"), "def double(n):\n    return 2 * n\n");
    test::write(p.d / (folder + "/doubler/python/tests/unit/test_doubler.py"), "from doubler import double\nassert double(2) == 4  # twice\n");
  };
  node("mine");
  const auto said = p.karkas({"shop", "--folder", "mine", "take", "doubler"});
  CHECK_MESSAGE(contains(said, "C-0001"), said);
  CHECK_MESSAGE(contains(p.karkas({"shop", "--folder", "mine", "take", "doubler"}, 1), "C-0001 proposes this already"), "taken twice");
  CHECK_FALSE(p.has(".karkas/changes/C-0002.ksl"));
  std::filesystem::rename(p.d / "mine", p.d / "away");
  CHECK_MESSAGE(contains(p.karkas({"approve", "C-0001"}, 1), "mine"), "the folder is gone");
  CHECK_FALSE(p.has("blocks/doubler/block.ksl"));
  std::filesystem::rename(p.d / "away", p.d / "mine");
  const auto laid = p.karkas({"approve", "C-0001"});
  CHECK_MESSAGE(contains(laid, "from the library: doubler"), laid);
  CHECK(contains(test::read(p.d / "blocks/doubler/doubler.py"), "return 2 * n"));
}

TEST_CASE("shop: a node in C++ is built with the project and its cases pass (ADR 0096)") {
  const Project p("cpp");
  p.karkas({"shop", "take", "cache", "--for", "app"});
  p.karkas({"approve", "C-0001"});
  CHECK(p.has("blocks/cache/api/cache.hpp"));
  const auto check = p.karkas({"check"});
  CHECK_MESSAGE(contains(check, "0 errors"), check);
  p.karkas({"test"});
}

TEST_CASE("shop: a node in C++ with a library from outside is measured, and its example is built with it (ADR 0104)") {
  const Project p("cpp");
  test::write(p.d / "nodes/words.ksl", "@words ours\ntype    sum_of_two \"one number and another\"\n");
  test::write(p.d / "nodes/adder/node.ksl",
              "@node adder\nru складывает в другом потоке\ngroup ours\nlink cpp Threads Threads::Threads\n\n@block adder\npurpose adds in another thread\nkind leaf\nfn add(a, b) -> int\n"
              "inv the sum is right\ngive adder.G1 computes(sum_of_two) ev=add\nproof adder.G1 \"the sum is right\"\n");
  test::write(p.d / "nodes/adder/cpp/api/adder.hpp", "#pragma once\nnamespace adder {\nint add(int a, int b);\n}\n");
  test::write(p.d / "nodes/adder/cpp/impl/adder.cpp",
              "#include \"adder.hpp\"\n\n#include <thread>\n\nint adder::add(int a, int b) {\n  int sum = 0;\n  std::thread([&] { sum = a + b; }).join();\n  return sum;\n}\n");
  test::write(p.d / "nodes/adder/cpp/tests/contract/adder_test.cpp",
              "#include <doctest/doctest.h>\n\n#include \"adder.hpp\"\n\nTEST_CASE(\"adder.G1 the sum is right\") { CHECK(adder::add(2, 3) == 5); }\n");
  // It links Threads::Threads only by the node: the target says so to whoever uses it.
  test::write(p.d / "nodes/adder/cpp/example/main.cpp", "#include \"adder.hpp\"\n\nint main() { return adder::add(-1, 1); }\n");
  const auto good = p.karkas({"shop", "--folder", (p.d / "nodes").string(), "verify", "adder", "--most", "1"});
  CHECK_MESSAGE(contains(good, "adder (cpp): 1 test passes"), good);
  test::write(p.d / "nodes/adder/cpp/example/main.cpp", "#include \"adder.hpp\"\n\nint main() { return adder::add(1, 1); }\n");
  const auto bad = p.karkas({"shop", "--folder", (p.d / "nodes").string(), "verify", "adder", "--most", "1"}, 1);
  CHECK_MESSAGE(contains(bad, "the example fails"), bad);
}

TEST_CASE("shop: a node that was taken goes back into a folder of nodes as it came (ADR 0096)") {
  for (const std::string lang : {"python", "javascript", "cpp"}) {
    CAPTURE(lang);
    const Project p(lang);
    p.karkas({"shop", "take", "cache"});
    p.karkas({"approve", "C-0001"});
    const test::TempDir folder("nodes");
    const auto way = p.karkas({"shop", "pack", "cache", "--to", folder.path().string(), "--as", "../beside"}, 1);
    CHECK_MESSAGE(contains(way, "is no name of a node"), way);
    p.karkas({"shop", "pack", "cache", "--to", folder.path().string()});
    CHECK_FALSE(std::filesystem::exists(folder / "words.ksl"));  // the shop has them
    const auto shelf = shop::open_shop({}, {});
    auto c = shelf;
    shop::add_folder(c, folder.path());
    REQUIRE_MESSAGE(c.problems.empty(), base::join(c.problems, "\n"));
    const auto &was = *shelf.find("cache"), &is = *c.find("cache");
    CHECK(is.folder == folder.path().generic_string());
    CHECK(is.files_of(lang) == was.files_of(lang));
    CHECK(is.languages() == std::vector<std::string>{lang});
    CHECK(base::join(shop::check_node(c, is), "\n") == "");
    REQUIRE(is.block->gives.size() == was.block->gives.size());
    for (std::size_t i = 0; i < was.block->gives.size(); ++i) {
      CHECK(is.block->gives[i].claim == was.block->gives[i].claim);
      CHECK(is.block->gives[i].evidence.size() == was.block->gives[i].evidence.size());
      CHECK(is.block->invs[i].text == was.block->invs[i].text);
    }
    REQUIRE(is.block->proofs.size() == was.block->proofs.size());
    for (const auto& proof : is.block->proofs) CHECK(contains(is.files_of(lang).rbegin()->second, shop::case_name(lang, proof)));
  }
}

TEST_CASE("shop: nodes on SQLite in the place of their own code, and back into a folder (ADR 0103)") {
  for (const auto& [lang, program] : kLight) {
    if (missing(program) || without_sqlite(lang)) continue;
    CAPTURE(lang);
    const Project p(lang);
    const std::string end = lang == "python" ? ".py" : ".js";
    const auto shown = p.karkas({"shop", "show", "cache"});
    CHECK_MESSAGE(contains(shown, "base=sqlite"), shown);
    const auto taken = p.karkas({"shop", "take", "cache", "login", "--base", "sqlite", "--for", "app"});
    CHECK_MESSAGE(contains(taken, "passwords, login stand on no sqlite: with their own code"), taken);
    p.karkas({"approve", "C-0001"});
    for (const char* node : {"cache", "sessions", "rate_limiter"}) {
      CAPTURE(node);
      const auto folder = p.d / ("blocks/" + std::string(node));
      CHECK(contains(test::read(folder / "block.ksl"), "base=sqlite"));
      CHECK(contains(test::read(folder / (node + end)), "sqlite"));
    }
    CHECK_FALSE(contains(test::read(p.d / "blocks/login/block.ksl"), "base="));
    const auto check = p.karkas({"check"});
    CHECK_MESSAGE(contains(check, "0 errors"), check);
    p.karkas({"test"});

    const test::TempDir folder("nodes");
    p.karkas({"shop", "pack", "cache", "--to", folder.path().string()});
    const auto shelf = shop::open_shop({}, {});
    auto c = shelf;
    shop::add_folder(c, folder.path());
    REQUIRE_MESSAGE(c.problems.empty(), base::join(c.problems, "\n"));
    const auto variant = lang + ".sqlite";
    const auto &was = *shelf.find("cache"), &is = *c.find("cache");
    CHECK(is.variants() == std::vector<std::string>{variant});
    CHECK(is.files_of(variant) == was.files_of(variant));
    REQUIRE(is.stands_on("sqlite") != nullptr);
    CHECK(is.stands_on("sqlite")->text == was.stands_on("sqlite")->text);
    CHECK(base::join(shop::check_node(c, is), "\n") == "");
  }
}

TEST_CASE("shop: a block described line by line, and what is only of a kind (ADR 0103)") {
  const Project p("python");
  const auto found = p.karkas({"shop", "find", "--function", "take()", "--function=add(job)", "--gives", "a job whose worker failed comes back", "--lang", "python", "--base", "sqlite"});
  CHECK_MESSAGE(contains(found, "job_queue"), found);
  CHECK_MESSAGE(contains(found, "has take(): take() -> job"), found);
  CHECK_MESSAGE(contains(found, "near add(job): add(job, urgency) -> int"), found);
  const auto work = p.karkas({"library", "find", "--topic", "work"});
  CHECK_MESSAGE(contains(work, "scheduler"), work);
  CHECK_FALSE(contains(work, "passwords"));
  const auto nothing = p.karkas({"shop", "find"}, 1);
  CHECK_MESSAGE(contains(nothing, "say what the block must do"), nothing);
}

#ifndef _WIN32  // docs/adr/0046
TEST_CASE("shop: a model reads the library when it is asked to, its answer for a person and for a program (ADR 0103)") {
  const test::OwnAgents on;  // the library is read by a model of Karkas itself (docs/adr/0128)
  const Project p("python");
  test::AiServer ai;
  test::write(p.d / "karkas.toml", base::replace_all(ai.config(), "[models.medium]", "[models.cheap]"));
  CHECK(contains(p.karkas({"shop", "ask"}, 1), "describe the block that is needed"));
  CHECK(ai.requests().empty());

  const nlohmann::json cache = {{"block", "cache"}, {"base", "sqlite"}, {"why", "keeps pages for a while"}, {"lacks", "no limit in bytes"}};
  ai.calls("blocks", {{"blocks", nlohmann::json::array({cache})}});
  const auto told = p.karkas({"shop", "ask", "remember", "pages", "--function", "get(url)"});
  CHECK_MESSAGE(contains(told, "cache on SQLite: keeps pages for a while\n  lacks: no limit in bytes\n  karkas shop take cache --base sqlite\n"), told);
  CHECK_MESSAGE(contains(told, "stand-in, $0.0001"), told);  // who answered and what it took
  REQUIRE(ai.requests().size() == 1);
  CHECK(contains(ai.requests()[0].dump(), "remember pages\\nfunctions: get(url)"));

  ai.calls("blocks", {{"blocks", nlohmann::json::array()}, {"missing", "it would have to draw maps"}});
  const auto lines = base::split(base::trim(p.karkas({"shop", "ask", "a map of the city", "--json", "--ru"})), '\n');
  const auto answer = agents::read_advised(lines.back());
  REQUIRE_MESSAGE(answer, base::join(lines, "\n"));
  CHECK(answer->blocks.empty());
  CHECK(answer->missing == "it would have to draw maps");
  CHECK(answer->model == "stand-in");
  CHECK(contains(ai.requests().back().dump(), "in Russian"));
}
#endif

TEST_CASE("shop: a base no node of the choice stands on is said, with those there are (ADR 0103)") {
  const Project p("python");
  const auto no = p.karkas({"shop", "take", "passwords", "--base", "sqlite"}, 1);
  CHECK_MESSAGE(contains(no, "argon2"), no);
  CHECK_FALSE(p.has(".karkas/changes/C-0001.ksl"));
}

TEST_CASE("shop: into a project with imported code nothing goes unless a person says so (ADR 0096)") {
  const Project p("python");
  test::write(p.d / "blocks/old/block.ksl", "@block old\npurpose asks the server\nkind    leaf\nthread  any\nfiles   src/old.py\n");
  test::write(p.d / "src/old.py", "def ask():\n    return 1\n");
  const auto no = p.karkas({"shop", "take", "cache"}, 1);
  CHECK_MESSAGE(contains(no, "--anyway"), no);
  CHECK_FALSE(p.has(".karkas/changes/C-0001.ksl"));
  p.karkas({"shop", "take", "cache", "--anyway"});
  CHECK(p.has(".karkas/changes/C-0001.ksl"));
}

// A folder with a node that is good enough for its author and not for the library.
static std::string unfinished(const std::filesystem::path& d) {
  test::write(d / "nodes/words.ksl", "@words ours\ntype    sum_of_two \"one number and another\"\n");
  test::write(d / "nodes/twice/node.ksl",
              "@node twice\nru      удваивает\nfind    double\ngroup   data\n\n@block twice\npurpose doubles a number\nkind    leaf\nthread  any\nfn      twice(n) -> int\ninv     the answer is two times the number\n"
              "give    twice.G1 computes(sum_of_two) ev=twice\nproof   twice.G1 \"it is doubled\"\n");
  test::write(d / "nodes/twice/python/twice.py", "# put the type of your project here\ndef twice(n):\n    return n + n\n");
  test::write(d / "nodes/twice/python/tests/unit/test_twice.py", "from twice import twice\n\n\ndef test_twice_G1_it_is_doubled():\n    assert twice(2) == 4\n");
  return (d / "nodes").string();
}

TEST_CASE("shop: what a block lacks for the library of all is said, and how it is used (ADR 0104)") {
  const Project p("python");
  CHECK(p.karkas({"shop", "check", "camera_2d"}) == "camera_2d: nothing is lacking, a person may look at it\n");
  const auto folder = unfinished(p.d.path());
  const auto old = p.karkas({"shop", "--folder", folder, "check", "camera_2d", "twice"}, 1);
  CHECK_MESSAGE(contains(old, "twice lacks:\n  no author"), old);
  CHECK_MESSAGE(contains(old, "  python/twice.py:1: asks to change its code"), old);
  const auto about = p.karkas({"shop", "about", "camera_2d", "--lang", "python"});
  CHECK_MESSAGE(contains(about, "## What it does not do"), about);
  CHECK_MESSAGE(contains(about, "from camera_2d import Camera2D"), about);
  p.karkas({"shop", "take", "camera_2d"});
  p.karkas({"approve", "C-0001"});
  CHECK(p.has("blocks/camera_2d/camera_2d.py"));
  CHECK_FALSE(p.has("blocks/camera_2d/example/main.py"));
  CHECK_FALSE(p.has("blocks/camera_2d/about.md"));
}

// Where the blocks of Karkas are written: the program has none to publish (docs/adr/0116).
const std::string kNodes = KK_SOURCE_DIR "/templates/shop";

TEST_CASE("shop: a block becomes the one file the page of the library takes (ADR 0107)") {
  const Project p("python");
  const auto file = (p.d / "camera.zip").string();
  const auto said = p.karkas({"shop", "bundle", "camera_2d", "--to", file});
  CHECK_MESSAGE(contains(said, "a moderator reads it"), said);
  const auto archive = test::read(file);
  const auto inside = base::read_zip(archive);
  REQUIRE(inside);
  CHECK_MESSAGE(contains(inside->at("node.ksl"), "by      karkas"), inside->at("node.ksl"));
  CHECK(inside->contains("python/camera_2d.py"));
  // The very file the library offers when it is signed.
  const auto key = (p.d / "keys/library.key").string();
  p.karkas({"shop", "key", key});
  p.karkas({"shop", "--folder", kNodes, "publish", "camera_2d", "--site", (p.d / "site").string(), "--key", key});
  CHECK(test::read(p.d / "site/blocks/karkas/camera_2d/2.zip") == archive);
  CHECK_MESSAGE(contains(p.karkas({"shop", "--folder", unfinished(p.d.path()), "bundle", "twice"}, 1), "lacks"), "not by the rules");
  // A moderator's command that cannot reach the library signs nothing.
  CHECK_MESSAGE(contains(p.karkas({"shop", "release", "--key", key, "--address", "http://127.0.0.1:1"}, 1), "nothing was signed"), "nobody is there");
}

TEST_CASE("shop: a block is published into a folder with a key of one's own (ADR 0105)") {
  const Project p("python");
  const auto key = (p.d / "keys/library.key").string(), site = (p.d / "site").string();
  const auto made = p.karkas({"shop", "key", key});
  REQUIRE(p.has("keys/library.key"));
  const auto secret = std::string(base::trim(test::read(key)));
  CHECK(secret.size() == 64);
  CHECK_FALSE(contains(made, secret));  // it is only in the file
  CHECK_MESSAGE(contains(made, base::public_key(secret).value()), made);
#ifndef _WIN32
  CHECK(std::filesystem::status(key).permissions() == (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));
#endif
  p.karkas({"shop", "key", key});  // the public half again, the key is never written over
  CHECK(base::trim(test::read(key)) == secret);

  const auto done = p.karkas({"shop", "--folder", kNodes, "publish", "camera_2d", "--site", site, "--key", key});
  CHECK_MESSAGE(contains(done, "karkas/camera_2d 2"), done);
  CHECK(p.has("site/catalogue.json"));
  CHECK(p.has("site/blocks/karkas/camera_2d/2.zip"));
  CHECK_FALSE(contains(test::read(p.d / "site/catalogue.json"), secret));
  CHECK_MESSAGE(contains(p.karkas({"shop", "--folder", kNodes, "publish", "camera_2d", "--site", site, "--key", key}), "nothing new"), "the same again");
  CHECK_MESSAGE(contains(p.karkas({"shop", "--folder", unfinished(p.d.path()), "publish", "twice", "--site", site, "--key", key}, 1), "lacks"), "not by the rules");
  const auto gone = p.karkas({"shop", "publish", "--withdraw", "camera_2d@2", "--why", "it shakes", "--site", site, "--key", key});
  CHECK_MESSAGE(contains(gone, "camera_2d 2 withdrawn"), gone);
  p.karkas({"shop", "publish", "--withdraw", "camera_2d", "--why", "no version", "--site", site, "--key", key}, 1);
}

TEST_CASE("shop: an update from an address that is not the library, or is not there, changes nothing (ADR 0105)") {
  const Project p("python");
  const test::Env own("KARKAS_LIBRARY", (p.d / "store").string());  // that of the tests is this repository, an update leaves it alone (docs/adr/0118)
  const auto update = [&](const std::string& address) {
    test::write(p.d / "karkas.toml", "[test]\ncommand = \"python -m unittest\"\n[shop]\nlibrary = \"" + address + "\"\n");
    return p.karkas({"shop", "update"}, 1);
  };
  CHECK_MESSAGE(contains(update(""), "[shop] library"), "switched off");
  CHECK_MESSAGE(contains(update("http://library.example"), "https"), "no encryption");
  CHECK_MESSAGE(contains(update("http://127.0.0.1:9"), "blocks on this computer stay"), "nobody answers");
}

TEST_CASE("shop: who looks for a block hears whether the library of the internet was looked through too (ADR 0118)") {
  const Project p("python");
  const auto finds = [&](const std::string& address) {
    test::write(p.d / "karkas.toml", "[test]\ncommand = \"python -m unittest\"\n[shop]\nlibrary = \"" + address + "\"\n");
    const auto text = p.karkas({"shop", "find", "sign", "in"});
    CHECK_MESSAGE(contains(text, "login"), text);  // those on this computer are there in any case
    return text;
  };
  const std::string address = "http://127.0.0.1:9";
  CHECK_MESSAGE(contains(finds(""), "switched off"), "no library");
  CHECK_MESSAGE(contains(finds(address), "nobody is signed in"), "no account");
  test::write(p.d / "nobody/karkas/library-account.json", R"({"address": "http://127.0.0.1:9", "key": "the-key", "account": "github:7"})");
  CHECK_MESSAGE(contains(finds("http://127.0.0.1:8"), "nobody is signed in"), "an account of another library");
  const auto own = finds(address);
  CHECK_MESSAGE(contains(own, "were not brought from the library"), own);  // the folder of the tests is that of this repository
  const test::Env there("KARKAS_LIBRARY", (p.d / "store").string());
  const auto away = p.karkas({"shop", "find", "sign", "in"}, 1);
  CHECK_MESSAGE(contains(away, "the library cannot be read"), away);
  CHECK_MESSAGE(contains(away, "no ready blocks lie on this computer yet"), away);
}

TEST_CASE("shop: what cannot be verified is said (ADR 0096)") {
  const Project p("python");
  const auto lacks = p.karkas({"shop", "verify", "passwords", "--lang", "cpp"}, 1);
  CHECK_MESSAGE(contains(lacks, "passwords has no code in cpp"), lacks);
  const auto kit = p.karkas({"shop", "verify", "web_service", "--lang", "cpp"}, 1);  // passwords has no code in it, so there is no example either
  CHECK_MESSAGE(contains(kit, "web_service is a kit without an example in cpp, it has no code of its own: verify "), kit);
}

namespace {

// A folder of nodes in which `above` works with `below`.
struct Two : Project {
  Two() : Project("python") {
    test::write(d / "mine/words.ksl", "@words ours\ntype    a_number \"a number\"\n");
    below(1, "1");
    node("above", 1, "take    below\n", "class Above:\n    def __init__(self, below):\n        self.below = below\n\n    def more(self):\n        return self.below.value() + 1\n",
         "import below\nimport above\n\nclass T(unittest.TestCase):\n    def test_above_G1_it_is_right(self):\n        self.assertEqual(above.Above(below).more(), 2)\n", "more");
  }
  void node(const std::string& id, int version, const std::string& more, const std::string& code, const std::string& tests, const std::string& function) const {
    test::write(d / ("mine/" + id + "/node.ksl"), "@node " + id + "\nby      me\ngroup   ours\nversion " + std::to_string(version) + "\n" + more + "\n@block " + id + "\npurpose gives a number\nkind    leaf\nthread  any\nest     S\nfn      " + function +
                                                      "() -> int\ninv     it is right\ngive    " + id + ".G1 computes(a_number) ev=" + function + "\nproof   " + id + ".G1 \"it is right\"\n");
    test::write(d / ("mine/" + id + "/python/" + id + ".py"), code);
    test::write(d / ("mine/" + id + "/python/tests/unit/test_" + id + ".py"),
                "import sys\nimport unittest\nfrom pathlib import Path\n\nfor folder in (Path(__file__).resolve().parents[2], *Path(__file__).resolve().parents[3].iterdir()):\n    sys.path.insert(0, str(folder))\n" + tests +
                    "\n\nif __name__ == '__main__':\n    unittest.main()\n");
  }
  void below(int version, const std::string& gives) const {
    node("below", version, "", "def value():\n    return " + gives + "\n", "import below\n\nclass T(unittest.TestCase):\n    def test_below_G1_it_is_right(self):\n        self.assertTrue(below.value())\n", "value");
  }
};

}  // namespace

TEST_CASE("shop: a new version is measured beside the blocks that work with it (ADR 0125)") {
  const Two p;
  p.karkas({"shop", "--folder", "mine", "verify", "below", "--most", "1"});
  p.below(2, "'1'");
  const auto said = p.karkas({"shop", "--folder", "mine", "verify", "below", "--most", "1"}, 1);
  CHECK_MESSAGE(contains(said, "below 2 breaks what works with it"), said);
  CHECK_MESSAGE(contains(said, "above python: 1 test fails with below 2"), said);
  p.karkas({"shop", "--folder", "mine", "verify", "below", "--most", "1", "--no-takers"});
}

TEST_CASE("shop: a project hears which blocks the new version of another one breaks (ADR 0125)") {
  const Two p;
  p.karkas({"shop", "--folder", "mine", "take", "above"});
  p.karkas({"approve", "C-0001"});
  p.karkas({"test"});
  const auto renew = [&](const std::string& change) {
    p.karkas({"shop", "--folder", "mine", "renew", "below"});
    return p.karkas({"approve", change});
  };
  p.below(2, "0 + 1");
  const auto good = renew("C-0002");
  CHECK_MESSAGE(contains(good, "the tests of above pass with the new below"), good);
  p.below(3, "'1'");
  const auto bad = renew("C-0003");
  CHECK_MESSAGE(contains(bad, "NOT EVERYTHING WORKS with the new below"), bad);
  CHECK_MESSAGE(contains(bad, "test_above"), bad);
  CHECK(contains(test::read(p.d / "blocks/below/below.py"), "'1'"));  // it is laid: the person said so
}

TEST_CASE("shop: what was not tested beside a new version is said, and what failed before is not its fault (ADR 0125)") {
  Two p;
  p.karkas({"shop", "--folder", "mine", "take", "above"});
  p.karkas({"approve", "C-0001"});
  test::write(p.d / "blocks/list/block.ksl", "@block list\npurpose shows the number\nkind    leaf\nthread  any\nfn      show() -> text\ncall    below:value\n");
  test::write(p.d / "blocks/list/list.py", "import below\n\n\ndef show():\n    return str(below.value())\n");
  int change = 1;
  const auto renew = [&](const std::string& gives) {
    p.below(++change, gives);
    p.karkas({"shop", "--folder", "mine", "renew", "below"});
    return p.karkas({"approve", "C-000" + std::to_string(change)});
  };
  const auto one = renew("0 + 1");
  CHECK_MESSAGE(contains(one, "the tests of above pass with the new below"), one);
  CHECK_MESSAGE(contains(one, "list has no tests: nobody knows whether it works with the new below"), one);

  // A test of the project's own that fails already.
  const std::string own = "blocks/list/tests/unit/test_list.py";
  const std::string head = "import sys\nimport unittest\nfrom pathlib import Path\n\nfor folder in Path(__file__).resolve().parents[3].iterdir():\n    sys.path.insert(0, str(folder))\nimport list as shown\n\n\nclass T(unittest.TestCase):\n";
  const std::string foot = "\n\nif __name__ == '__main__':\n    unittest.main()\n";
  test::write(p.d / own, head + "    def test_list(self):\n        self.assertEqual(shown.show(), 'three')\n" + foot);
  const auto two = renew("1 + 0");
  CHECK_MESSAGE(contains(two, "failed before the new below too"), two);
  CHECK_FALSE_MESSAGE(contains(two, "NOT EVERYTHING WORKS"), two);
  test::write(p.d / own, head + "    def test_list(self):\n        self.assertEqual(shown.show(), '1')\n" + foot);
  const auto three = renew("2");
  CHECK_MESSAGE(contains(three, "NOT EVERYTHING WORKS with the new below"), three);

  // Without a command nothing runs, and nothing is said to pass.
  test::write(p.d / "karkas.toml", "");
  const auto four = renew("1");
  CHECK_FALSE_MESSAGE(contains(four, "pass with"), four);
  CHECK_MESSAGE(contains(four, "no tests ran beside the new below: nobody knows whether above, list work with it"), four);
}

TEST_CASE("shop: the functions of a block nobody in the project calls are named, nothing is deleted (ADR 0125)") {
  const Project p("python");
  p.karkas({"shop", "take", "pager"});
  p.karkas({"approve", "C-0001"});
  test::write(p.d / "blocks/app/main.py", "import pager\n\nprint(pager.Pager)\n");
  const auto code = test::read(p.d / "blocks/pager/pager.py");
  const auto said = p.karkas({"shop", "unused"});
  CHECK_MESSAGE(contains(said, "pager: not used here: page()"), said);
  CHECK_MESSAGE(contains(said, "nothing is deleted"), said);
  CHECK(test::read(p.d / "blocks/pager/pager.py") == code);
  CHECK(contains(p.karkas({"view", "pager"}), "not used here: page()"));
  CHECK(contains(p.karkas({"shop", "unused", "app"}, 1), "app is no block of the library in this project"));
  test::write(p.d / "blocks/app/main.py", "import pager\n\nprint(pager.page([1, 2], 1))\n");
  const auto all = p.karkas({"shop", "unused"});
  CHECK_MESSAGE(contains(all, "every function of the blocks of the library is used"), all);
}
