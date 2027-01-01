// What an approved `+ fn` writes into a header that is there already: a pure virtual function where the header has an interface, else a
// free function. "= 0;" is also how a field, a constant or a counter begins.
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/edit/api_edit.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// The header of a block after `fn reset() -> void` was added to its card.
std::string with_reset(const std::string& header) {
  test::TempDir d{"declared_fn"};
  test::write(d / "project.ksl", "@project game\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\n");
  test::write(d / "blocks/ring/block.ksl", "@block ring\npurpose p\nkind leaf\nthread main\nfn reset() -> void\n");
  test::write(d / "blocks/ring/api/ring.hpp", header);
  const auto s = project::load_schema(d.path());
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  (void)edit::write_declarations(*s, {{'~', "@block ring", 1}, {'+', "fn reset() -> void", 2}});
  return test::read(d / "blocks/ring/api/ring.hpp");
}

}  // namespace

TEST_CASE("declared fn: a field that begins with 0 makes no interface") {
  CHECK(with_reset("#pragma once\nstruct State {\n  int count = 0;\n};\nvoid tick(State& s);\n") ==
        "#pragma once\nstruct State {\n  int count = 0;\n};\nvoid tick(State& s);\nvoid reset();\n");
  CHECK(with_reset("#pragma once\ninline constexpr int kFirst = 0;\nint size();\n") == "#pragma once\ninline constexpr int kFirst = 0;\nint size();\nvoid reset();\n");
  CHECK(with_reset("#pragma once\n#define RING_FN(x) virtual \\\n  void x()\nextern int spare = 0;\nint size();\n") ==
        "#pragma once\n#define RING_FN(x) virtual \\\n  void x()\nextern int spare = 0;\nint size();\nvoid reset();\n");
  CHECK(with_reset("#pragma once\nint size();\ninline int sum(int n) {\n  int s = 0;\n  for (; n > 0; --n) s += n;\n  return s;\n}\n") ==
        "#pragma once\nint size();\nvoid reset();\ninline int sum(int n) {\n  int s = 0;\n  for (; n > 0; --n) s += n;\n  return s;\n}\n");
}

TEST_CASE("declared fn: the interface takes the function, whatever else begins with 0 behind it") {
  const std::string interface = "#pragma once\nstruct IRing {\n  virtual ~IRing() = default;\n  virtual int size() const = 0;\n";
  const std::string with = interface + "  virtual void reset() = 0;\n";
  CHECK(with_reset(interface + "};\n") == with + "};\n");
  CHECK(with_reset(interface + "};\nstruct State {\n  int count = 0;\n};\n") == with + "};\nstruct State {\n  int count = 0;\n};\n");
  CHECK(with_reset(interface + "  // virtual int old() = 0;\n  int spare = 0;\n};\n") == with + "  // virtual int old() = 0;\n  int spare = 0;\n};\n");
}

TEST_CASE("declared fn: a pure virtual function over several lines, and one that is written in no line of its own") {
  CHECK(with_reset("#pragma once\nstruct IRing {\n  [[nodiscard]] virtual int size(int a,\n                                 int b) const\n      = 0;\n};\n") ==
        "#pragma once\nstruct IRing {\n  [[nodiscard]] virtual int size(int a,\n                                 int b) const\n      = 0;\n  virtual void reset() = 0;\n};\n");
  CHECK(with_reset("#pragma once\nstruct IRing { virtual int size() = 0; };\nint other();\n") ==
        "#pragma once\nstruct IRing { virtual int size() = 0; virtual void reset() = 0; };\nint other();\n");
}

TEST_CASE("declared fn: a comment behind the last pure virtual function stays whole") {
  CHECK(with_reset("struct IRing {\n  virtual int size() = 0;  // in frames\n};\n") == "struct IRing {\n  virtual int size() = 0;  // in frames\n  virtual void reset() = 0;\n};\n");
  CHECK(with_reset("struct IRing {\n  virtual int size() = 0;  /* in\n  frames */\n};\n") == "struct IRing {\n  virtual int size() = 0; virtual void reset() = 0;  /* in\n  frames */\n};\n");
  CHECK(with_reset("struct IRing {\n  virtual void each(std::function<void(int)> f = {}) = 0;\n};\n") ==
        "struct IRing {\n  virtual void each(std::function<void(int)> f = {}) = 0;\n  virtual void reset() = 0;\n};\n");
}

TEST_CASE("declared fn: which of two interfaces takes it is not the program's guess") {
  const std::string two = "#pragma once\nstruct IRing {\n  virtual int size() = 0;\n};\nstruct ITap {\n  virtual void on(int n) = 0;\n};\n";
  CHECK(with_reset(two) == two);
}
