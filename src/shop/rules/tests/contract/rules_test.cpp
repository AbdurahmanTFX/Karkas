// What the online library asks of a node (docs/adr/0104).
#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/shop/rules.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

std::string list(const std::vector<std::string>& v) { return base::join(v, "\n"); }

constexpr const char* kCard = R"(@node steps
ru      считает шагами
find    count
group   ours
by      ivan
mode    up counts up
mode    down counts down
not     prints nothing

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
)";
constexpr const char* kAbout =
    "# steps\n\n## What it is for\n\nCounts.\n\n## How it works\n\n`next` and `set_mode`.\n\n## Modes\n\n`up`, `down`.\n\n## Settings\n\nNone.\n\n## Example\n\nSee example.\n\n"
    "## What it does not do\n\nIt prints nothing.\n";
constexpr const char* kTests = "def test_steps_G1_it_grows(): pass\ndef test_steps_G2_it_falls(): pass\ndef test_steps_G3_it_goes_on(): pass\n";

// A node the library would take, and what it lacks when one of its files is another one.
struct Steps {
  test::TempDir dir;
  Steps() {
    file("words.ksl", "@words ours\ntype    next_number \"the number after this one\"\n");
    file("steps/node.ksl", kCard);
    file("steps/about.md", kAbout);
    file("steps/python/steps.py", "def next(): ...\ndef set_mode(mode): ...\n");
    file("steps/python/example/main.py", "import steps\n");
    file("steps/python/tests/unit/test_steps.py", kTests);
    measure();
  }
  void file(const std::string& path, const std::string& text) const { test::write(dir.path() / path, text); }
  void drop(const std::string& path) const { REQUIRE(std::filesystem::remove(dir.path() / path)); }
  [[nodiscard]] shop::Catalogue read() const {
    shop::Catalogue c;
    shop::add_folder(c, dir.path());
    REQUIRE_MESSAGE(c.find("steps") != nullptr, list(c.problems));
    return c;
  }
  // As `karkas shop verify --write` does it.
  void measure(const std::string& card = kCard) const {
    file("steps/node.ksl", card);
    const auto hash = read().find("steps")->hash("python");
    file("steps/node.ksl", base::replace_all(card, "\n\n@block", "\nchecked python code=" + hash + " all=0.90 G1=0.80 G2=0.80 G3=0.80\n\n@block"));
  }
  [[nodiscard]] std::string lacks() const {
    const auto c = read();
    return list(shop::lacking(c, *c.find("steps")));
  }
  [[nodiscard]] std::string lacks_with(std::string_view from, std::string_view to) const {
    const auto card = base::replace_all(kCard, from, to);
    REQUIRE(card != kCard);
    measure(card);
    return lacks();
  }
  // "files:2 open" of the code in this file.
  [[nodiscard]] std::string uses(const std::string& path, const std::string& code) const {
    file("steps/" + path, code);
    const auto c = read();
    std::string out;
    for (const auto& u : shop::rights_used(*c.find("steps"), path.substr(0, path.find('/')))) out += (out.empty() ? "" : ", ") + u.right + ":" + std::to_string(u.line) + " " + u.word;
    return out;
  }
};

}  // namespace

TEST_CASE("rules: a whole node lacks nothing") { CHECK(Steps().lacks() == ""); }

TEST_CASE("rules: what a card has to say") {
  const Steps s;
  CHECK(base::contains(s.lacks_with("by      ivan\n", ""), "no author"));
  CHECK(base::contains(s.lacks_with("not     prints nothing\n", ""), "what it does not do"));
  CHECK(base::contains(s.lacks_with("inv     down: every", "inv     back: every"), "no guarantee says what the mode down does"));
  CHECK(base::contains(s.lacks_with("inv     a change of the mode goes on from the same number\ngive", "give"), "inv lines"));  // check_node is asked too
}

TEST_CASE("rules: a node is small enough to be known by its card") {
  const Steps s;
  std::string more;
  for (int i = 0; i < 6; ++i) more += "fn      f" + std::to_string(i) + "()\n";
  CHECK(base::contains(s.lacks_with("fn      next() -> int\n", "fn      next() -> int\n" + more), "8 functions"));
  auto two = base::replace_all(kCard, "inv     a change of the mode goes on from the same number\n", "");
  two = base::replace_all(two, "give    steps.G3 keeps(next_number) ev=set_mode\n", "");
  s.measure(base::replace_all(two, "proof   steps.G3 \"it goes on\"\n", ""));
  CHECK(base::contains(s.lacks(), "2 guarantees"));
}

TEST_CASE("rules: the description and the example") {
  const Steps s;
  s.file("steps/about.md", base::replace_all(kAbout, "## Settings", "## Other"));
  CHECK(s.lacks() == "about.md has no part \"## Settings\"");
  s.file("steps/about.md", base::replace_all(kAbout, "## Modes", "## Ways"));
  CHECK(s.lacks() == "about.md has no part \"## Modes\"");
  s.file("steps/about.md", base::replace_all(kAbout, "`set_mode`", "the other one"));
  CHECK(s.lacks() == "about.md does not name set_mode");
  s.file("steps/about.md", kAbout + std::string(9000, 'x'));
  CHECK(base::contains(s.lacks(), "8000"));
  s.drop("steps/about.md");
  CHECK(s.lacks() == "no description about.md");
  s.file("steps/about.md", kAbout);
  s.drop("steps/python/example/main.py");
  CHECK(s.lacks() == "python: no example, the folder python/example shows how it is used");
}

TEST_CASE("rules: every node of Karkas is one the library would take (ADR 0106)") {
  const auto c = shop::open_shop({}, {});
  for (const auto& n : c.nodes) CHECK_MESSAGE(list(shop::lacking(c, n)) == "", n.id);
}

TEST_CASE("rules: a kit has a description and no code") {
  const Steps s;
  s.file("pair/node.ksl", "@node pair\npurpose counts, and what goes with it\nru      набор\nfind    kit\ngroup   kit\nby      ivan\ntake    steps\n");
  const auto lacks = [&s] {
    const auto c = s.read();
    REQUIRE(c.find("pair") != nullptr);
    return list(shop::lacking(c, *c.find("pair")));
  };
  s.file("pair/python/example/main.py", "import steps\n");
  CHECK(lacks() == "no description about.md");
  s.file("pair/about.md", kAbout);
  s.file("pair/about.ru.md", "# набор\n");
  CHECK(lacks() == "");
  s.file("pair/python/pair.py", "import steps\n");
  CHECK(lacks() == "pair has files and no block");
}

TEST_CASE("rules: a kit shows in a program that its blocks work together (ADR 0127)") {
  const Steps s;
  const auto block = [&](const std::string& id, const std::string& more) {
    s.file(id + "/node.ksl", "@node " + id + "\ngroup   ours\n" + more + "\n@block " + id + "\npurpose gives a number\nkind    leaf\nfn      value() -> int\n");
    s.file(id + "/python/" + id + ".py", "x = 1\n");
    s.file(id + "/javascript/" + id + ".js", "export const x = 1;\n");
  };
  block("low", "");
  block("one", "take    low\n");
  block("two", "");
  s.file("low/cpp/api/low.hpp", "int x;\n");
  s.file("one/cpp/api/one.hpp", "int x;\n");  // `two` has none: nobody can show the kit in C++
  s.file("pair/node.ksl", "@node pair\npurpose counts, and what goes with it\nru      набор\nfind    kit\ngroup   kit\nby      ivan\ntake    one two\n");
  s.file("pair/about.md", kAbout);
  s.file("pair/about.ru.md", "# набор\n");
  const auto lacks = [&s] {
    const auto c = s.read();
    REQUIRE(c.find("pair") != nullptr);
    return list(shop::lacking(c, *c.find("pair")));
  };
  CHECK(lacks() == "python: no example, the folder python/example shows how its blocks work together\njavascript: no example, the folder javascript/example shows how its blocks work together");
  s.file("pair/python/example/main.py", "import one\n\n# and two\n");
  s.file("pair/javascript/example/main.js", "import { x } from '../../one/one.js';\nimport { x as y } from '../../two/two.js';\n");
  CHECK(lacks() == "python: the example does not use two: with a stand-in nobody sees whether they fit together");
  s.file("pair/python/example/main.py", "import one\nimport two\n");
  CHECK(lacks() == "");
  s.file("pair/python/example/main.py", "import one\nimport two\nKEY = 'sk-abcdefghijklmnopqrstuvwxyz123456'\n");
  CHECK_MESSAGE(base::contains(lacks(), "python/example/main.py:3"), lacks());
}

TEST_CASE("rules: a node is measured as it is now") {
  const Steps s;
  s.file("steps/python/steps.py", "def next(): return 1\ndef set_mode(mode): ...\n");
  CHECK(base::contains(s.lacks(), "python: not measured as it is now"));
}

TEST_CASE("rules: what the code does beside computing stands in the card") {
  const Steps s;
  s.file("steps/python/steps.py", "import socket\ndef next(): ...\ndef set_mode(mode): ...\n");
  s.measure();
  CHECK(s.lacks() == "python/steps.py:1: socket needs a line `right net <why>` in the card");
  CHECK(s.lacks_with("not     prints nothing\n", "not     prints nothing\nright   net asks a server for the number\n") == "");
  CHECK(base::contains(s.lacks_with("not     prints nothing\n", "not     prints nothing\nright   net asks\nright   env reads\n"), "asks for env, its code never uses it"));
}

TEST_CASE("rules: the rights code needs, by language") {
  const Steps s;
  CHECK(s.uses("python/steps.py", "import os, subprocess\nwith open('x') as f: pass\nprint(os.environ)\n") == "process:1 subprocess, files:2 open, env:3 os.environ");
  CHECK(s.uses("python/steps.py", "# import socket\nx = 'subprocess'\nwindow.open()\ndef open(name): ...\nreopen()\n") == "");
  CHECK(s.uses("python/steps.py", "eval('1')\n") == "code:1 eval");
  CHECK(s.uses("python/steps.py", "from urllib.parse import unquote\n") == "");  // only takes an address apart
  CHECK(s.uses("python/steps.py", "import urllib.request\n") == "net:1 urllib.request");
  CHECK(s.uses("cpp/impl/steps.cpp", "#include <fstream>\n#include \"curl/curl.h\"\nint f() { return std::system(\"ls\"); }\nauto p = std::getenv(\"HOME\");\n") ==
        "files:1 fstream, net:2 curl/curl.h, process:3 system, env:4 getenv");
  CHECK(s.uses("cpp/impl/steps.cpp", "int file_system(int);\n// std::system\nstruct System {};\n") == "");
  CHECK(s.uses("javascript/steps.js", "import fs from 'node:fs';\nconst c = require(\"child_process\");\nfetch(url);\nprocess.env.HOME;\n") ==
        "files:1 fs, process:2 child_process, net:3 fetch, env:4 process.env");
  CHECK(s.uses("javascript/steps.js", "import { a } from './fs-like.js';\ncache.fetch(url);\n") == "");
}

TEST_CASE("rules: a comment and empty lines above change no line and hide no right (T-0028)") {
  const Steps s;
  const std::string head = "# counts\n# up or down\n\n\n";
  CHECK(s.uses("python/steps.py", head + "def a():\n    return open('f')\n") == "files:6 open");
  CHECK(s.uses("python/steps.py", head + "import urllib.request\n\nX = 1\n") == "net:5 urllib.request");
  CHECK(s.uses("python/steps.py", "\"\"\"Counts.\n\nimport socket\n\"\"\"\nX = 1\n") == "");
  CHECK(s.uses("javascript/steps.js", "// counts\n\n/* up\n   or down */\nimport fs from 'node:fs';\n") == "files:5 fs");
}

TEST_CASE("rules: an import is seen however it is written (T-0028)") {
  const Steps s;
  const auto js = [&](const std::string& code) { return s.uses("javascript/steps.js", code); };
  CHECK(js("import {\n  readFile,\n  writeFile,\n} from 'node:fs';\n") == "files:4 fs");
  CHECK(js("import fs\n  from\n  'node:fs';\n") == "files:3 fs");
  CHECK(js("import a from './a.js'; import fs from 'node:fs'; import net from 'node:net';\n") == "files:1 fs, net:1 net");
  CHECK(js("/* a */ import fs from 'node:fs';\n") == "files:1 fs");
  CHECK(js("import 'ws';\nexport * from 'undici';\nconst c = await import(\n  `node:child_process`\n);\n") == "net:1 ws, net:2 undici, process:4 child_process");
  CHECK(js("const s = `a ${await fetch(u)} b`;\n") == "net:1 fetch");
  CHECK(js("const cut = (s) => s.replace(/\\/*$/, '');\nfetch(u);\n") == "net:2 fetch");
  CHECK(js("const fs = module.require('node:fs');\nconst c = globalThis.require('child_process');\nconst n = require?.('net');\n") == "files:1 fs, process:2 child_process, net:3 net");
  CHECK(js("shelf.require('fs');\nmy.module.require('fs');\n") == "");
  CHECK(js("a();  // require('node:fs')\nconst s = \"import fs from 'node:fs'\";\nconst t = `import('node:fs')`;\nArray.from('fs');\n") == "");
  const auto py = [&](const std::string& code) { return s.uses("python/steps.py", code); };
  CHECK(py("from os import system\n") == "process:1 os.system");
  CHECK(py("from urllib import parse, request as r\n") == "net:1 urllib.request");
  CHECK(py("from os import (\n    path,\n    environ,  # the environment\n)\n") == "env:3 os.environ");
  CHECK(py("x = 1; from os import path, \\\n    getenv\n") == "env:2 os.getenv");
  CHECK(py("from os import path, sep\nfrom .os import system\n") == "");
  CHECK(py("from http import *\n") == "net:1 http.client");
  CHECK(py("s = f\"{open(p).read()} open(x)\"\n") == "files:1 open");
  CHECK(s.uses("cpp/impl/steps.cpp", "/* a */ #include <curl/curl.h>\n  #  include \"sqlite3.h\"\n// #include <fstream>\n") == "net:1 curl/curl.h, files:2 sqlite3.h");
}

TEST_CASE("rules: the tests and the example of a node may do what its code may not") {
  const Steps s;
  s.file("steps/python/tests/unit/test_files.py", "import tempfile\n");
  s.file("steps/python/example/main.py", "import socket\n");
  s.measure();
  CHECK(s.lacks() == "");
}

TEST_CASE("rules: what no node may have") {
  const Steps s;
  const auto with = [&](const std::string& code) {
    s.file("steps/python/steps.py", "def next(): ...\ndef set_mode(mode): ...\n" + code);
    s.measure();
    return s.lacks();
  };
  CHECK(with("") == "");
  CHECK(with("exec(text)\n") == "python/steps.py:3: exec runs code from a text, no node may do that");
  CHECK(base::contains(with("x = '" + std::string(600, 'a') + "'\n"), "python/steps.py:3: a line of 606 characters cannot be read"));
  CHECK(base::contains(with("KEY = 'sk-abcdefghijklmnopqrstuvwxyz123456'\n"), "python/steps.py:3: this looks like a key or a password"));
  CHECK(with("X = 'caf\\u0301e.\\u0438$1:2,3{salt}'  # it's no key, isn't it: 1,2,3;4,5,6;7\n") == "");
  CHECK(with("def a_long_name_of_G1_with_2_numbers_in_it(): ...\nX = 'words of a sentence with G1 and 2 numbers'\n") == "");
  CHECK(base::contains(with(std::string("x = 1\0\n", 7)), "is no text"));
  CHECK(base::contains(with("\n\nKEY = 'sk-abcdefghijklmnopqrstuvwxyz123456'\n"), "python/steps.py:5: this looks like a key or a password"));  // T-0028
  CHECK(base::contains(with("Value = str  # put the type of your project here\n"), "python/steps.py:3: asks to change its code"));
}

TEST_CASE("rules: the example of a node that takes others uses the real ones, not stand-ins (ADR 0125)") {
  const Steps s;
  const auto taken = [&](const std::string& id, const std::string& path) {
    s.file(id + "/node.ksl", "@node " + id + "\ngroup   ours\n\n@block " + id + "\npurpose gives a number\nkind    leaf\nfn      value() -> int\n");
    if (!path.empty()) s.file(id + "/" + path, "x = 1\n");
  };
  taken("one", "python/one.py");
  taken("two", "python/two.py");
  taken("three", "javascript/three.js");  // it has no code in Python: there is only a stand-in for it
  s.measure(base::replace_all(kCard, "not     prints nothing\n", "not     prints nothing\ntake    one two three\n"));
  s.file("steps/python/example/main.py", "# a stand-in for two\nimport steps\nimport one\n\n# two would do as well\n");
  CHECK(s.lacks() == "python: the example does not use two: with a stand-in nobody sees whether they fit together");
  s.file("steps/python/example/main.py", "import steps\nfrom one import value\nfrom two import value as other\n");
  CHECK(s.lacks() == "");
}
