// What a node needs from outside stands on its card (docs/adr/0125).
#include <doctest/doctest.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/shop/catalogue.hpp"

using namespace kk;

namespace {

using Files = std::map<std::string, std::string>;

std::string node_card(const std::string& lines) {
  return "@node reader\ngroup   ours\nversion 1\n" + lines + "\n@block reader\npurpose reads\nkind    leaf\nthread  any\nfn      read(text) -> text\n";
}

shop::Node node(const std::string& lines, Files files) {
  files["node.ksl"] = node_card(lines);
  auto n = shop::read_node("reader", std::move(files), "reader");
  REQUIRE_MESSAGE(n, n.error().str());
  return *n;
}

// "reader.py:1 yaml", a line each
std::string hidden(const std::string& variant, const std::string& path, const std::string& code, const std::string& lines = {}) {
  Files files{{variant + "/" + path, code}};
  if (variant == "cpp") files["cpp/api/reader.hpp"] = "#pragma once\n";
  const auto n = node(lines, std::move(files));
  std::vector<std::string> out;
  for (const auto& i : shop::hidden_imports(n, variant)) out.push_back(i.file + ":" + std::to_string(i.line) + " " + i.module);
  return base::join(out, "\n");
}

std::string problems(const std::string& lines, const Files& files) {
  shop::Catalogue c;
  return base::join(shop::check_node(c, node(lines, files)), "\n");
}

}  // namespace

TEST_CASE("needs: a library the card does not name is found in Python (ADR 0125)") {
  CHECK(hidden("python", "reader.py", "import json\nimport yaml\n") == "reader.py:2 yaml");
  CHECK(hidden("python", "reader.py", "from yaml.nodes import Node\n") == "reader.py:1 yaml");
  CHECK(hidden("python", "reader.py", "def read(t):\n    import yaml\n    return yaml.load(t)\n") == "reader.py:2 yaml");
  CHECK(hidden("python", "reader.py", "try:\n    import yaml\nexcept ImportError:\n    yaml = None\n") == "reader.py:2 yaml");
  CHECK(hidden("python", "reader.py", "import json as j, yaml as y\n") == "reader.py:1 yaml");
  CHECK(hidden("python", "reader.py", "import os; import yaml\n") == "reader.py:1 yaml");
  CHECK(hidden("python", "tests/unit/test_reader.py", "import unittest\nimport hypothesis\n") == "tests/unit/test_reader.py:2 hypothesis");
  // What is none.
  CHECK(hidden("python", "reader.py", "# import yaml\nTEXT = 'import yaml'\nMORE = \"\"\"\nimport yaml\n\"\"\"\n") == "");
  CHECK(hidden("python", "reader.py", "from . import words\nfrom .words import all\nimport os.path, reader\nimport pytest\n") == "");
  CHECK(hidden("python", "reader.py", "from pager import cut\n") == "reader.py:1 pager");
  CHECK(hidden("python", "reader.py", "from pager import cut\n", "take    pager\n") == "");
  CHECK(hidden("python", "reader.py", "import yaml\n", "install python PyYAML 6.0.3 MIT import=yaml\n") == "");
  CHECK(hidden("python", "reader.py", "import httpx\n", "install python httpx 0.28.1 BSD-3-Clause\n") == "");
  // The code on a base has its own lines: what it needs would be told to nobody else.
  CHECK(hidden("python.fast", "reader.py", "import yaml\n", "base    fast Fast: quicker\ninstall python PyYAML 6.0.3 MIT import=yaml\n") == "reader.py:1 yaml");
  CHECK(hidden("python.fast", "reader.py", "import yaml\n", "base    fast Fast: quicker\ninstall python.fast PyYAML 6.0.3 MIT import=yaml\n") == "");
}

TEST_CASE("needs: a library the card does not name is found in JavaScript (ADR 0125)") {
  CHECK(hidden("javascript", "reader.js", "import fs from 'node:fs';\nimport { parse } from 'yaml';\n") == "reader.js:2 yaml");
  CHECK(hidden("javascript", "reader.js", "const p = require('path');\nconst y = require(\"js-yaml/lib/x\");\n") == "reader.js:2 js-yaml");
  CHECK(hidden("javascript", "reader.js", "import x from '@scope/pack/deep.js';\n") == "reader.js:1 @scope/pack");
  CHECK(hidden("javascript", "reader.js", "import x from 'https://esm.sh/yaml';\n") == "reader.js:1 https://esm.sh/yaml");
  CHECK(hidden("javascript", "reader.js", "export async function read(t) {\n  const y = await import('yaml');\n  return y.parse(t);\n}\n") == "reader.js:2 yaml");
  CHECK(hidden("javascript", "reader.js", "// import x from 'yaml';\nimport { a } from './words.js';\nimport 'fs/promises';\n") == "");
  CHECK(hidden("javascript", "reader.js", "import x from '@scope/pack/deep.js';\n", "install javascript @scope/pack 2.0.0 MIT\n") == "");
  // A text that shows code imports nothing.
  CHECK(hidden("javascript", "reader.js", "throw new Error(\"write: import { read } from 'reader'\");\n") == "");
  CHECK(hidden("javascript", "tests/unit/reader.test.js", "read(\"const a = require('lodash');\");\n") == "");
  CHECK(hidden("javascript", "reader.js", "const HELP = `\nimport x from 'yaml';\n  const y = require('lodash');\n`;\nimport z from \"zod\";\n") == "reader.js:5 zod");
}

TEST_CASE("needs: a library the card does not name is found in C++ (ADR 0125)") {
  CHECK(hidden("cpp", "impl/reader.cpp", "#include <sqlite3.h>\n#include <vector>\n") == "impl/reader.cpp:1 sqlite3.h");
  CHECK(hidden("cpp", "impl/reader.cpp", "#include \"reader.hpp\"\n#include <sys/socket.h>\n#include <windows.h>\n#include <stdint.h>\n") == "");
  CHECK(hidden("cpp", "impl/reader.cpp", "#include <SDL3/SDL.h>\n") == "impl/reader.cpp:1 SDL3/SDL.h");
  CHECK(hidden("cpp", "impl/reader.cpp", "#include <SDL3/SDL.h>\n", "link    cpp SDL3 SDL3::SDL3\n") == "");
  CHECK(hidden("cpp", "impl/reader.cpp", "#include <nlohmann/json.hpp>\n", "install cpp nlohmann-json 3.12.0 MIT import=nlohmann\n") == "");
  CHECK(hidden("cpp", "impl/reader.cpp", "#include \"pager.hpp\"\n", "take    pager\n") == "");
  // A thin layer has the name of its library often enough: that hides it from nobody.
  CHECK(hidden("cpp", "impl/reader.cpp", "#include <reader/reader.h>\n#include <reader.h>\n") == "impl/reader.cpp:1 reader/reader.h\nimpl/reader.cpp:2 reader.h");
  CHECK(hidden("cpp", "impl/reader.cpp", "#include \"../api/reader.hpp\"\n#include \"pager/pager.h\"\n", "take    pager\n") == "impl/reader.cpp:2 pager/pager.h");
}

TEST_CASE("needs: what the build links is a library too, with version and licence (ADR 0125)") {
  const Files code = {{"cpp/api/reader.hpp", "#pragma once\n"}, {"cpp/impl/reader.cpp", "#include <gsl/gsl_math.h>\n#include \"reader.hpp\"\n"}};
  const auto bare = problems("link    cpp GSL GSL::gsl\n", code);
  CHECK_MESSAGE(base::contains(bare, "link cpp GSL: the card does not say which version and licence it has: install cpp GSL <version> <licence>"), bare);
  CHECK_FALSE(base::contains(problems("link    cpp GSL GSL::gsl\ninstall cpp gsl 2.8 GPL-3.0-or-later\n", code), "GSL"));
  CHECK_FALSE(base::contains(problems("link    cpp GSL GSL::gsl\ninstall cpp libgsl-dev 2.8 GPL-3.0-or-later import=GSL\n", code), "GSL"));
  CHECK_FALSE(base::contains(problems("link    cpp Threads Threads::Threads\n", {{"cpp/api/reader.hpp", "#pragma once\n"}}), "Threads"));  // it comes with the system
}

TEST_CASE("needs: a hidden library and one without its version or licence are refused with what is missing (ADR 0125)") {
  const Files yaml = {{"python/reader.py", "import json\nimport yaml\n"}};
  CHECK(base::contains(problems("", yaml), "python: reader.py:2 imports yaml, the card does not say so: install python <package> <version> <licence> import=yaml"));
  CHECK_FALSE(base::contains(problems("install python PyYAML 6.0.3 MIT import=yaml\n", yaml), "yaml"));
  const auto said = [&](const std::string& rest) { return problems("install python " + rest + "\n", yaml); };
  CHECK(base::contains(said("PyYAML"), "install python PyYAML: it says no version and no licence"));
  CHECK(base::contains(said("PyYAML 6.0.3"), "install python PyYAML 6.0.3: it says no licence"));
  CHECK(base::contains(said("PyYAML >=6 MIT"), "install python PyYAML >=6 MIT: the version is one, not a range"));
  CHECK(base::contains(said("PyYAML ^6.0 MIT"), "not a range"));
  CHECK(base::contains(said("PyYAML latest MIT"), "it says no version"));
  CHECK(base::contains(said("PyYAML 6.0.3 Commercial"), "nobody knows the licence Commercial"));
  // What only names the program that runs it is no library.
  CHECK_FALSE(base::contains(problems("install python Python 3.12+\n", {{"python/reader.py", "import json\n"}}), "install"));
}

TEST_CASE("needs: what a library is, as the card says it (ADR 0125)") {
  const auto n = node("install python PyYAML 6.0.3 MIT import=yaml\ninstall python argon2-cffi 25.1.0 MIT OR GPL-2.0-only from=https://github.com/hynek/argon2-cffi\ninstall python Python 3.12+\n",
                      {{"python/reader.py", "x = 1\n"}});
  REQUIRE(n.libs.size() == 2);
  CHECK(n.libs[0] == shop::Lib{"python", "PyYAML", "6.0.3", "MIT", "yaml", ""});
  CHECK(n.libs[1] == shop::Lib{"python", "argon2-cffi", "25.1.0", "MIT OR GPL-2.0-only", "", "https://github.com/hynek/argon2-cffi"});
  CHECK(shop::needs_of(n, "python") == "PyYAML 6.0.3 (MIT), argon2-cffi 25.1.0 (MIT OR GPL-2.0-only, https://github.com/hynek/argon2-cffi), Python 3.12+");
  CHECK(shop::needs_of(n, "javascript").empty());
  CHECK(shop::needs_of(node("install cpp SDL 3 (libsdl3-dev)\n", {{"cpp/api/reader.hpp", "int x;\n"}}), "cpp") == "SDL 3 (libsdl3-dev)");  // a card from before
}

TEST_CASE("needs: which licences ask that the program is given away too, however they are written (ADR 0125)") {
  for (const char* l : {"GPL-3.0-only", "GPL-2.0-or-later", "GPLv3", "GNU GPL v2", "GNU General Public License v3.0", "AGPL-3.0", "Affero GPL", "EUPL-1.2", "MIT AND GPL-2.0-only", "(MIT OR Apache-2.0) AND GPL-3.0-only",
                        "GPL-3.0-only AND (MIT OR Apache-2.0)", "MIT, GPL-3.0", "MIT & GPL-3.0", "MIT + GPL-3.0", "MIT/GPL-2.0", "GPL-2.0+", "GPL-2.0-only WITH Classpath-exception-2.0"}) CHECK_MESSAGE(shop::sharing(l) == shop::Sharing::Whole, l);
  for (const char* l : {"LGPL-2.1-or-later", "GNU Lesser General Public License", "MPL-2.0", "Mozilla Public License 2.0", "LGPL-3.0-only OR GPL-3.0-only"}) CHECK_MESSAGE(shop::sharing(l) == shop::Sharing::Files, l);
  for (const char* l : {"MIT", "MIT OR GPL-2.0-only", "GPL-2.0-only or MIT", "Apache-2.0", "Apache 2", "BSD-3-Clause", "3-Clause BSD", "ISC", "Zlib", "Unlicense", "0BSD", "BSL-1.0", "PSF-2.0", "CC0-1.0", "The MIT License (MIT)", "Apache License, Version 2.0", "BSD (3-clause)",
                        "Apache-2.0 WITH LLVM-exception", "MIT-0", "BSD-3-Clause-Clear", "zlib/libpng", "Boost Software License 1.0", "MIT/Apache-2.0", "New BSD License", "CC0 1.0 Universal", "(MIT OR GPL-3.0-only) AND ISC"}) CHECK_MESSAGE(shop::sharing(l) == shop::Sharing::Free, l);
  for (const char* l : {"Commercial", "Proprietary", "BUSL-1.1", "", "BSL 1.1", "Apache-2.0 WITH Commons-Clause", "MIT with Commons Clause", "MIT, for research only", "(MIT"}) CHECK_MESSAGE(shop::sharing(l) == shop::Sharing::Unknown, l);
  CHECK(shop::copyleft("LGPL-3.0"));
  CHECK_FALSE(shop::copyleft("MIT OR GPL-2.0-only"));
}

TEST_CASE("needs: code whose library asks something of the program is offered to nobody who has not named it (ADR 0125)") {
  shop::Catalogue c;
  const Files code = {{"python/reader.py", "x = 1\n"}, {"python.fast/reader.py", "x = 2\n"}};
  const auto add = [&](const std::string& id, const std::string& lines, const Files& files) {
    auto all = files;
    all["node.ksl"] = base::replace_all(node_card(lines), "reader", id);
    auto n = shop::read_node(id, std::move(all), id);
    REQUIRE_MESSAGE(n, n.error().str());
    c.nodes.push_back(std::move(*n));
  };
  add("free", "base    fast Fast: quicker\ninstall python.fast quick 1.2 GPL-3.0-only\ninstall python plain 1.0 MIT\n", code);
  add("strict", "install python quick 1.2 GPL-3.0-only\n", {{"python/strict.py", "x = 1\n"}});
  add("mild", "install python soft 2.0 LGPL-3.0-only\n", {{"python/mild.py", "x = 1\n"}});
  add("odd", "install python shut 2.0 Commercial\n", {{"python/odd.py", "x = 1\n"}});
  add("older", "install python argon2-cffi\n", {{"python/older.py", "x = 1\n"}});
  add("above", "take    strict\n", {{"python/above.py", "x = 1\n"}});
  add("empty", "", {});
  std::ranges::sort(c.nodes, {}, &shop::Node::id);
  const auto offers = [&](const char* id, const char* language = "", const char* base = "") { return shop::offered(c, *c.find(id), language, base); };
  CHECK(offers("free"));
  CHECK(offers("free", "python"));
  CHECK_FALSE(offers("free", "python", "fast"));
  CHECK_FALSE(offers("strict"));
  CHECK_FALSE(offers("mild"));
  CHECK(offers("odd"));  // a block of one's own: whoever takes it is told
  CHECK_FALSE(offers("above"));  // it comes along
  CHECK(offers("older"));        // its card is from before, it says no licence
  CHECK(offers("empty"));        // no code yet
  const auto note = [&](const char* id, const char* variant) { return shop::licence_note(*c.find(id), variant); };
  CHECK(note("free", "python") == "");
  CHECK(note("free", "python.fast") == "licence GPL-3.0-only of quick: your program has to be given away under it too");
  CHECK(note("mild", "python") == "licence LGPL-3.0-only of soft: what you change in the library itself has to be given away under it");
  CHECK(note("odd", "python") == "licence Commercial of shut: nobody here knows what it asks, read it first");
  CHECK(note("older", "python") == "");
}

TEST_CASE("needs: who works with a block, also through others (ADR 0125)") {
  shop::Catalogue c;
  for (const auto& [id, lines] : std::vector<std::pair<std::string, std::string>>{{"below", ""}, {"above", "take    below\n"}, {"top", "take    above\n"}, {"alone", ""}}) {
    auto n = shop::read_node(id, {{"node.ksl", base::replace_all(node_card(lines), "reader", id)}}, id);
    REQUIRE_MESSAGE(n, n.error().str());
    c.nodes.push_back(std::move(*n));
  }
  auto kit = shop::read_node("kit", {{"node.ksl", "@node kit\nru      оба\ngroup   kit\ntake    above alone\n"}}, "kit");
  REQUIRE_MESSAGE(kit, kit.error().str());
  c.nodes.push_back(std::move(*kit));
  std::ranges::sort(c.nodes, {}, &shop::Node::id);
  const auto names = [&](const char* id) {
    std::vector<std::string> out;
    for (const auto* n : shop::takers(c, id)) out.push_back(n->id);
    return base::join(out, " ");
  };
  CHECK(names("below") == "above top");
  CHECK(names("above") == "top");
  CHECK(names("alone") == "");  // a kit without an example is no code
  auto shown = shop::read_node("shown", {{"node.ksl", "@node shown\nru      оба\ngroup   kit\ntake    above alone\n"}, {"python/example/main.py", "import above, alone\n"}}, "shown");
  REQUIRE_MESSAGE(shown, shown.error().str());
  CHECK(shown->examples() == std::vector<std::string>{"python"});
  CHECK(shown->variants().empty());  // it has no code of its own
  CHECK(shown->languages().empty());
  c.nodes.push_back(std::move(*shown));
  CHECK(names("alone") == "shown");
  CHECK(names("below") == "above top shown");
}

TEST_CASE("needs: a function whose C++ gives nothing at times says when (ADR 0127)") {
  const auto said = [](const std::string& answer, const std::string& header, const std::string& note = {}) {
    auto card = base::replace_all(node_card(""), "-> text\n", "-> " + answer + "\n" + note);
    auto n = shop::read_node("reader", {{"node.ksl", std::move(card)}, {"cpp/api/reader.hpp", header}}, "reader");
    REQUIRE_MESSAGE(n, n.error().str());
    std::vector<std::string> out;
    for (const auto& l : shop::check_node(shop::dictionary(), *n)) {
      if (base::contains(l, "nobody says when")) out.push_back(l);
    }
    return base::join(out, "\n");
  };
  const std::string wanted = "read gives text, in C++ nothing as well: nobody says when (note read: … )";
  CHECK(said("text", "std::optional<std::string> read(const std::string& text);\n") == wanted);
  CHECK(said("text", "  [[nodiscard]] std::optional<std::vector<std::pair<int, int>>>\n  read(const std::string& text) const;\n") == wanted);
  CHECK(said("text", "inline optional<Text> read(const std::string& text);\n") == wanted);
  CHECK(said("text", "std::optional<std::string> read(const std::string& text);\n", "note    read: the text, nothing when there is none\n").empty());
  CHECK(said("optional<text>", "std::optional<std::string> read(const std::string& text);\n").empty());
  CHECK(said("text", "std::string read(const std::optional<int>& text);\n").empty());
  CHECK(said("text", "std::optional<int> reads();\nstd::string read(int text);\n").empty());
  CHECK(said("text", "// std::optional<std::string> read(int text) was the old one\nstd::string read(int text);\n").empty());
  CHECK(said("text", "std::optional<std::string> last_;\nstd::string read(int text);\n").empty());
}

TEST_CASE("needs: a function that gives back more than a plain value says what is inside (ADR 0125)") {
  // What the check says of the answers of one function.
  const auto said = [](const std::string& answer, const std::string& note = {}, const std::string& lines = {}) {
    auto card = base::replace_all(node_card(lines), "-> text\n", "-> " + answer + "\n" + note);
    auto n = shop::read_node("reader", {{"node.ksl", std::move(card)}}, "reader");
    REQUIRE_MESSAGE(n, n.error().str());
    std::vector<std::string> out;
    for (const auto& l : shop::check_node(shop::dictionary(), *n)) {
      if (base::contains(l, "what is inside")) out.push_back(l);
    }
    return base::join(out, "\n");
  };
  CHECK(said("answer") == "read gives answer: nobody says what is inside (note answer: { … })");
  CHECK(said("answer[]") == "read gives answer: nobody says what is inside (note answer: { … })");
  CHECK(said("Result<vector<Row>>") == "read gives Row: nobody says what is inside (note Row: { … })");
  CHECK(said("dict") == "read gives dict: nobody says what is inside (note read: { … })");
  // The name of the word or of the function, whatever the note is about else.
  CHECK(said("answer", "note    answer: { token, wait }\n").empty());
  CHECK(said("answer", "note    read: { token, wait }\n").empty());
  // The card of a project in C++ has the types of the header.
  CHECK(said("optional<Answer>", "note    answer: { token, wait }\n").empty());
  CHECK(said("optional<Taken<Job>>", "note    job: { id, attempt, job }\n").empty());
  CHECK_FALSE(said("answer", "note    the answer is short\n").empty());
  CHECK_FALSE(said("answer", "note    answers: { token }\n").empty());
  CHECK_FALSE(said("answer", "note    answer:\n").empty());
  // Plain ones, and the types all blocks speak.
  for (const char* plain : {"text", "bool", "int", "float", "void", "string", "bytes", "string[]", "seconds", "Result<optional<string>>", "vector<int>", "std::vector<std::string>"}) CHECK_MESSAGE(said(plain).empty(), plain);
  CHECK(said("Vec2", "", "out     read point_down\n").empty());
  CHECK(said("place", "", "turn    point_down point_share read\n").empty());
}
