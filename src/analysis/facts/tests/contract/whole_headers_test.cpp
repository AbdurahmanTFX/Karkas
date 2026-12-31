// A C++ block that is a header alone is written, one whose header only declares is not (T-0025).
#include <doctest/doctest.h>

#include <string>

#include "kk/analysis/code_files.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// The block "ring" with this header and the functions of its card: is it whole in its headers?
bool whole(const std::string& header, const std::string& fns = "fn      push(item) -> bool\n", const std::string& more = {}) {
  test::TempDir d;
  test::write(d / "project.ksl", "@project p\nlang    cpp\n");
  test::write(d / "blocks/ring/block.ksl", "@block ring\npurpose keeps the last items\nkind    leaf\nthread  any\n" + fns);
  test::write(d / "blocks/ring/api/ring.hpp", header);
  if (!more.empty()) test::write(d / "blocks/ring/api/more.hpp", more);
  const auto s = project::load_schema(d.path());
  REQUIRE(s);
  return analysis::whole_in_headers(*s, analysis::collect_code_files(*s), "ring");
}

}  // namespace

TEST_CASE("facts: a block whose header defines every function is whole without a source file (T-0025)") {
  CHECK(whole("template <class T>\nclass Ring {\n public:\n  bool push(T item) { last_ = item; return true; }\n private:\n  T last_{};\n};\n"));
  CHECK(whole("inline bool push(int item) { return item > 0; }\n"));
  // The body stands below the class, or in another header.
  CHECK(whole("template <class T>\nstruct Ring {\n  bool push(T item);\n};\ntemplate <class T>\nbool Ring<T>::push(T) { return true; }\n"));
  CHECK(whole("bool push(int item);\n", "fn      push(item) -> bool\n", "inline bool push(int item) { return item > 0; }\n"));
  // Nobody writes a body for these.
  CHECK(whole("struct Ring {\n  Ring() = default;\n  Ring(const Ring&) = delete;\n  bool push(int) { return true; }\n};\n"));
  CHECK(whole("\n\n// empty lines count\n\nstruct Ring {\n  Ring() = default;\n  bool push(int) { return true; }\n};\n"));
  CHECK(whole("struct Listener {\n  virtual ~Listener() = default;\n  virtual void on(int) = 0;\n};\nstruct Ring {\n  bool push(int) { return true; }\n};\n"));
}

TEST_CASE("facts: a header that only declares waits for its source file (T-0025)") {
  CHECK_FALSE(whole("bool push(int item);\n"));
  CHECK_FALSE(whole("struct Ring {\n  bool push(int item);\n  int size() const { return 0; }\n};\n"));
  // The function of the card has its body, another one is only declared.
  CHECK_FALSE(whole("inline bool push(int item) { return item > 0; }\nint size();\n"));
  CHECK_FALSE(whole("bool push(int item);\nbool push(double item);\ninline bool push(int item) { return item > 0; }\n"));
  // An interface: who fulfils it is still to be written.
  CHECK_FALSE(whole("struct IRing {\n  virtual ~IRing() = default;\n  virtual bool push(int item) = 0;\n};\n"));
  CHECK_FALSE(whole("struct IRing {\n  virtual bool push(int item) = 0;\n  int size() const { return 0; }\n};\n", ""));
  // A function of the card is missing, or there is no function at all.
  CHECK_FALSE(whole("inline bool push(int item) { return item > 0; }\n", "fn      push(item) -> bool\nfn      pop() -> int\n"));
  CHECK_FALSE(whole("struct Item { int at = 0; };\n", ""));
  CHECK_FALSE(whole("// karkas:skeleton\ninline bool push(int item) { return item > 0; }\n"));
}
