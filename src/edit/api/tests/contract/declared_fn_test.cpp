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

// What a second reader found in this repair.
TEST_CASE("declared fn: an interface whose function has a head in each branch, or braces in its types") {
  CHECK(with_reset("struct IRing {\n#ifdef W\n  virtual int size(long a,\n#else\n  virtual int size(int a,\n#endif\n                   int b) = 0;\n};\n") ==
        "struct IRing {\n#ifdef W\n  virtual int size(long a,\n#else\n  virtual int size(int a,\n#endif\n                   int b) = 0;\n  virtual void reset() = 0;\n};\n");
  CHECK(with_reset("struct IRing {\n  virtual std::array<int, std::size_t{4}> all() const = 0;\n};\n") ==
        "struct IRing {\n  virtual std::array<int, std::size_t{4}> all() const = 0;\n  virtual void reset() = 0;\n};\n");
}

TEST_CASE("declared fn: a comment behind an interface of one line") {
  CHECK(with_reset("struct IRing { virtual int size() = 0; /* a */ }; /* b */\n") == "struct IRing { virtual int size() = 0; virtual void reset() = 0; /* a */ }; /* b */\n");
}

TEST_CASE("declared fn: what is compiled only sometimes takes no function that is there always") {
  const std::string always = "struct IRing {\n  virtual int size() = 0;\n", with = always + "  virtual void reset() = 0;\n";
  for (const std::string some : {"#if 0\n  virtual int old() = 0;\n#endif\n};\n", "#ifdef DEBUG\n  virtual void dump() = 0;\n#endif\n};\n", "#ifdef W\n  virtual void a() = 0;\n#else\n  virtual void b() = 0;\n#endif\n};\n"}) {
    CHECK(with_reset(always + some) == with + some);
  }
  CHECK(with_reset("#ifndef RING_H\n#define RING_H\n" + always + "};\n#endif\n") == "#ifndef RING_H\n#define RING_H\n" + with + "};\n#endif\n");
  const std::string only = "struct IRing {\n#ifdef DEBUG\n  virtual void dump() = 0;\n#endif\n};\n";
  CHECK(with_reset(only) == only);  // where it goes is not the program's guess
  CHECK(with_reset("#if 0\n" + always + "};\n#endif\nint size();\n") == "#if 0\n" + always + "};\n#endif\nint size();\nvoid reset();\n");
  CHECK(with_reset("int size();\n#ifdef DEBUG\nvoid dump();\n#endif\n") == "int size();\nvoid reset();\n#ifdef DEBUG\nvoid dump();\n#endif\n");
}

TEST_CASE("declared fn: an interface inside a class is not the one of the block") {
  const std::string nested = "class Ring {\n public:\n  int size();\n private:\n  struct Tap {\n    virtual void on(int n) = 0;\n  };\n};\n";
  CHECK(with_reset(nested) == nested);
  CHECK(with_reset("struct alignas(16) IRing {\n  virtual int size() = 0;\n};\n") == "struct alignas(16) IRing {\n  virtual int size() = 0;\n  virtual void reset() = 0;\n};\n");
  CHECK(with_reset("namespace ring {\nstruct IRing {\n  virtual int size() = 0;\n};\n}\n") == "namespace ring {\nstruct IRing {\n  virtual int size() = 0;\n  virtual void reset() = 0;\n};\n}\n");
}

TEST_CASE("declared fn: a macro over several lines with the line ends of Windows, and a function in a comment") {
  CHECK(with_reset("#define F(x) \\\r\n  virtual void x() = 0;\r\nint size();\r\n") == "#define F(x) \\\r\n  virtual void x() = 0;\r\nint size();\r\nvoid reset();\n");
  CHECK(with_reset("int size();\n/* before 2.0:\nint old_size();\n*/\n") == "int size();\nvoid reset();\n/* before 2.0:\nint old_size();\n*/\n");
}

// What a second reader found in the repair of that.
TEST_CASE("declared fn: a free function stands in no class and in no body where the header has another place") {
  const std::string threads = "#ifdef RING_THREADS\nint size();\n#endif\n", ring = "struct Ring {\n  int count() const;\n};\n";
  CHECK(with_reset(ring + threads) == ring + threads + "void reset();\n");
  const std::string guarded = "inline int count() {\n  std::lock_guard<std::mutex> lock(guard());\n  return 1;\n}\n";
  CHECK(with_reset(guarded + threads) == guarded + threads + "void reset();\n");
  CHECK(with_reset("#ifndef RING_H\n#define RING_H\nnamespace ring {\n" + threads + "}\n#endif\n") == "#ifndef RING_H\n#define RING_H\nnamespace ring {\n" + threads + "void reset();\n}\n#endif\n");
  CHECK(with_reset(guarded) == guarded);
  const std::string generic = "template <class T>\nT count(T n) {\n  std::lock_guard<std::mutex> lock(n);\n  return n;\n}\n";
  CHECK(with_reset(generic) == generic);
}

TEST_CASE("declared fn: an interface with a head in each branch, made by a macro, or with an attribute") {
  const std::string body = "  virtual int size() = 0;\n", more = body + "  virtual void reset() = 0;\n";
  for (const std::string head : {"#ifdef QT\nclass IRing : public QObject {\n#else\nclass IRing {\n#endif\n public:\n", "DECLARE_INTERFACE(IRing) {\n", "struct alignas(8) IRing final : Base {\n"}) {
    CHECK(with_reset(head + body + "};\n") == head + more + "};\n");
  }
}

// What the reader found in the third round.
TEST_CASE("declared fn: it stays in the namespace and in the include guard of the function beside it") {
  const std::string threads = "#ifdef RING_THREADS\n", reset = "void reset();\n";
  CHECK(with_reset("struct Opt;\n" + threads + "namespace ring {\nint size();\n}\n#endif\n") == "struct Opt;\n" + threads + "namespace ring {\nint size();\n" + reset + "}\n#endif\n");
  const std::string guard = "#ifndef RING_H\n#define RING_H\n", behind = "#endif  // RING_H\nint outside;\n";
  CHECK(with_reset(guard + "namespace ring {\n" + threads + "int size();\n#endif\n}\n" + behind) == guard + "namespace ring {\n" + threads + "int size();\n#endif\n" + reset + "}\n" + behind);
  CHECK(with_reset(guard + "int size();\n" + behind) == guard + "int size();\n" + reset + behind);
  const std::string defined = "#if !defined(RING_H)\n#define RING_H 1\n";
  CHECK(with_reset(defined + "int size();\n" + behind) == defined + "int size();\n" + reset + behind);
  const std::string either = "#pragma once\n#ifdef _WIN32\nint size();\n#else\nlong size();\n#endif\n";
  CHECK(with_reset(either) == either + reset);
  const std::string both = "#ifdef __cplusplus\nextern \"C\" {\n#endif\n", end = "#ifdef __cplusplus\n}\n#endif\n";
  CHECK(with_reset(both + threads + "int size();\n#endif\n" + end) == both + threads + "int size();\n#endif\n" + reset + end);
  const std::string head = "#ifdef QT\nclass IRing : public QObject {\n#else\nclass IRing {\n#endif\n", debug = "#ifdef DEBUG\n  virtual void dump() = 0;\n#endif\n};\n";
  CHECK(with_reset(head + "  virtual int size() = 0;\n" + debug) == head + "  virtual int size() = 0;\n  virtual void reset() = 0;\n" + debug);
  CHECK(with_reset("RING_NS_BEGIN {\nint size();\n}\n") == "RING_NS_BEGIN {\nint size();\n" + reset + "}\n");
}
