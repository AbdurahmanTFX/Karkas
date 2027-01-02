#include <doctest/doctest.h>
#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <thread>

#include "kk/agents/architect_tools.hpp"
#include "kk/agents/design_tools.hpp"
#include "kk/agents/leaf_tools.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/agents/tool_defs.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/text.hpp"
#include "kk/build/testing.hpp"
#include "kk/edit/header_contract.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/own_folders.hpp"
#include "kk/test/support.hpp"
#include "kk/test/scripted.hpp"

using namespace kk;

namespace {
project::Schema wav(const test::TempDir& d) {
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  return *s;
}
}  // namespace

TEST_CASE("sandbox: worker reads its block and linked api/, writes impl/ and tests/unit/") {
  test::FixtureCopy p("wavkit");
  agents::Sandbox sb(wav(p), "stream.ring", agents::Role::Worker);
  CHECK(sb.resolve_read("impl/ring.cpp"));
  CHECK(sb.resolve_read("block.ksl"));
  CHECK(sb.resolve_read("stream.pump:api/pump.hpp"));
  CHECK(sb.resolve_read("shared.types:api/types.hpp"));
  CHECK(sb.resolve_write("impl/ring.cpp"));
  CHECK(sb.resolve_write("tests/unit/new_test.cpp"));
  CHECK_FALSE(sb.resolve_write("tests/contract/x.cpp"));
  CHECK(sb.display(*sb.resolve_read("stream.pump:api/pump.hpp")) == "stream.pump:api/pump.hpp");
}

TEST_CASE("sandbox: '..' is refused") {
  test::FixtureCopy p("wavkit");
  agents::Sandbox sb(wav(p), "stream.ring", agents::Role::Worker);
  auto r = sb.resolve_read("../pump/impl/pump.cpp");
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "'..' is not allowed"));
  CHECK_FALSE(sb.resolve_write("impl/../../pump/impl/pump.cpp"));
  CHECK_FALSE(sb.resolve_read("stream.pump:api/../impl/pump.cpp"));
}

TEST_CASE("sandbox: absolute paths are refused") {
  test::FixtureCopy p("wavkit");
  agents::Sandbox sb(wav(p), "stream.ring", agents::Role::Worker);
  auto r = sb.resolve_read("/etc/passwd");
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "absolute paths are not allowed"));
  CHECK_FALSE(sb.resolve_write((p / "blocks/stream/ring/impl/x.cpp").string()));
  CHECK_FALSE(sb.resolve_read("~/.ssh/id_rsa"));
}

#ifndef _WIN32  // a symlink needs a privilege on Windows (docs/adr/0046)
TEST_CASE("sandbox: symlinks pointing outside are refused") {
  test::FixtureCopy p("wavkit");
  std::filesystem::create_directory_symlink("/etc", p / "blocks/stream/ring/impl/etc");
  std::filesystem::create_symlink(p / "blocks/stream/pump/impl/pump.cpp", p / "blocks/stream/ring/impl/peek.cpp");
  agents::Sandbox sb(wav(p), "stream.ring", agents::Role::Worker);
  auto r = sb.resolve_read("impl/etc/passwd");
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "outside the sandbox"));
  CHECK_FALSE(sb.resolve_read("impl/peek.cpp"));
  CHECK_FALSE(sb.resolve_write("impl/peek.cpp"));
}
#endif

TEST_CASE("sandbox: writing api/ is refused with a hint to report needs_contract_change") {
  test::FixtureCopy p("wavkit");
  agents::Sandbox sb(wav(p), "stream.ring", agents::Role::Worker);
  auto r = sb.resolve_write("api/ring.hpp");
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "report status=needs_contract_change"));
}

TEST_CASE("sandbox: other blocks' impl/ and unlinked api/ are not readable") {
  test::FixtureCopy p("wavkit");
  agents::Sandbox sb(wav(p), "stream.ring", agents::Role::Worker);
  CHECK_FALSE(sb.resolve_read("stream.pump:impl/pump.cpp"));
  auto r = sb.resolve_read("dsp.gain:api/gain.hpp");
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "not linked"));
}

TEST_CASE("sandbox: the tester never reads impl/ and writes only tests/contract/ and mocks/") {
  test::FixtureCopy p("wavkit");
  agents::Sandbox sb(wav(p), "stream.pump", agents::Role::Tester);
  auto r = sb.resolve_read("impl/pump.cpp");
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "impl/ is not readable"));
  CHECK(sb.resolve_read("api/pump.hpp"));
  CHECK(sb.resolve_read("mocks/io_reader_mock.hpp"));
  CHECK(sb.resolve_read("io.reader:api/reader.hpp"));
  CHECK(sb.resolve_write("tests/contract/pump_contract.cpp"));
  CHECK(sb.resolve_write("mocks/extra.hpp"));
  CHECK_FALSE(sb.resolve_write("impl/pump.cpp"));
  CHECK_FALSE(sb.resolve_write("tests/unit/x.cpp"));
}

TEST_CASE("leaf tools: read, list, grep, edit with unique match, write refusals") {
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  agents::LeafToolHost host(agents::Sandbox(wav(p), "stream.ring", agents::Role::Worker), agents::Role::Worker, tests, {"stream.ring"});
  auto read = host.call({"1", "read_file", R"({"path":"impl/ring.cpp","offset":1,"limit":2})"});
  CHECK_FALSE(read.is_error);
  CHECK(base::contains(read.content, "#include \"ring.hpp\""));
  // Lines keep their indentation: they are copied into edit_file's `old`.
  auto file = test::read(p / "blocks/stream/ring/impl/ring.cpp");
  auto indented = file.find("\n  ");
  REQUIRE(indented != std::string::npos);
  int line_no = 1 + static_cast<int>(std::count(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(indented), '\n')) + 1;
  auto part = host.call({"1b", "read_file", fmt::format(R"({{"path":"impl/ring.cpp","offset":{},"limit":1}})", line_no)});
  CHECK(part.content.starts_with("  "));
  auto list = host.call({"2", "list_dir", R"({"path":"."})"});
  CHECK(base::contains(list.content, "impl/"));
  auto grep = host.call({"3", "grep", R"({"pattern":"mask_","path":"impl"})"});
  CHECK(base::contains(grep.content, "impl/ring.cpp:"));
  auto dup = host.call({"4", "edit_file", R"({"path":"impl/ring.cpp","old":"mask_","new":"m_"})"});
  CHECK(dup.is_error);
  CHECK(base::contains(dup.content, "not unique"));
  auto ed = host.call({"5", "edit_file", R"({"path":"impl/ring.cpp","old":"explicit Ring(","new":"explicit Ring /*x*/ ("})"});
  CHECK_FALSE(ed.is_error);
  auto api = host.call({"6", "write_file", R"({"path":"api/ring.hpp","content":"x"})"});
  CHECK(api.is_error);
  auto out = host.call({"7", "read_file", R"({"path":"/etc/passwd"})"});
  CHECK(out.is_error);
  auto rep = host.call({"8", "report", R"({"status":"fixed"})"});
  CHECK(rep.terminal);
  CHECK(host.reads().size() >= 2);
}

TEST_CASE("sandbox: api_shape ignores values of constants and comments, not declarations") {
  const std::string base =
      "#pragma once\n// tunables\nnamespace config {\ninline constexpr float kGapH = 185.0f;  // gap\n"
      "inline constexpr int kFps = 60;\ninline constexpr Rgb kSky{10, 20, 30};\n"
      "inline constexpr float kGroundY = static_cast<float>(kScreenH) - kGroundH;\n"
      "constexpr float twice(float x) { return x * 2; }\nvoid reset();\n}\n";
  auto shape = edit::api_shape(base);
  auto tuned = base;
  tuned.replace(tuned.find("185.0f"), 6, "222.0f");
  tuned.replace(tuned.find("{10, 20, 30}"), 12, "{1, 2, 3}");
  tuned.replace(tuned.find("// gap"), 6, "// wider gap");
  CHECK(edit::api_shape(tuned) == shape);
  auto renamed = base;
  renamed.replace(renamed.find("kFps"), 4, "kFrames");
  CHECK(edit::api_shape(renamed) != shape);
  auto added = base + "void start_slow();\n";
  CHECK(edit::api_shape(added) != shape);
  auto body = base;
  body.replace(body.find("x * 2"), 5, "x * 3");
  CHECK(edit::api_shape(body) != shape);  // a constexpr function body is code, not a value
}

TEST_CASE("leaf tools: a frozen api/ takes value changes only, an unfrozen one takes any edit") {
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  test::write(p / "blocks/stream/ring/api/limits.hpp",
              "#pragma once\nnamespace wk {\ninline constexpr int kMaxFrames = 4096;\n}\n");
  {
    agents::Sandbox sb(wav(p), "stream.ring", agents::Role::Worker);
    sb.set_api_access(agents::ApiAccess::ValuesOnly);
    agents::LeafToolHost host(std::move(sb), agents::Role::Worker, tests, {"stream.ring"});
    auto value = host.call({"1", "edit_file", R"({"path":"api/limits.hpp","old":"4096","new":"8192"})"});
    CHECK_FALSE(value.is_error);
    CHECK(host.api_written());
    CHECK(base::contains(test::read(p / "blocks/stream/ring/api/limits.hpp"), "8192"));
    auto decl = host.call({"2", "edit_file", R"({"path":"api/ring.hpp","old":"  [[nodiscard]] virtual std::size_t fill() const = 0;","new":"  [[nodiscard]] virtual std::size_t fill() const = 0;\n  virtual void reset() = 0;"})"});
    CHECK(decl.is_error);
    CHECK(base::contains(decl.content, "only values of its constants may change"));
    CHECK_FALSE(base::contains(test::read(p / "blocks/stream/ring/api/ring.hpp"), "reset"));
    auto fresh = host.call({"3", "write_file", R"({"path":"api/extra.hpp","content":"#pragma once\nvoid x();\n"})"});
    CHECK(fresh.is_error);
  }
  {
    agents::Sandbox sb(wav(p), "stream.ring", agents::Role::Worker);
    sb.set_api_access(agents::ApiAccess::Full);
    agents::LeafToolHost host(std::move(sb), agents::Role::Worker, tests, {"stream.ring"});
    auto decl = host.call({"4", "edit_file", R"({"path":"api/ring.hpp","old":"  [[nodiscard]] virtual std::size_t fill() const = 0;","new":"  [[nodiscard]] virtual std::size_t fill() const = 0;\n  virtual void reset() = 0;"})"});
    CHECK_FALSE(decl.is_error);
    CHECK(host.api_written());
  }
  // The tester never writes api/, whatever the access.
  agents::Sandbox tester(wav(p), "stream.ring", agents::Role::Tester);
  tester.set_api_access(agents::ApiAccess::Full);
  CHECK_FALSE(tester.resolve_write("api/ring.hpp"));
}

TEST_CASE("sandbox: a frozen api/ may gain constexpr constants, removed or changed declarations stay refused") {
  const std::string base =
      "#pragma once\nnamespace config {\ninline constexpr float kGapH = 185.0f;\ninline constexpr int kFps = 60;\n"
      "struct Rgb {\n  unsigned char r, g, b;\n};\nvoid reset();\n}\n";
  auto added = base;
  added.replace(added.find("inline constexpr int kFps"), 0, "inline constexpr float kSlowFactor = 0.5f;  // Slow\n");
  CHECK(edit::api_values_or_new_constants(base, added));
  auto tuned_and_added = added;
  tuned_and_added.replace(tuned_and_added.find("185.0f"), 6, "222.0f");
  CHECK(edit::api_values_or_new_constants(base, tuned_and_added));
  auto removed = base;
  removed.erase(removed.find("inline constexpr int kFps = 60;\n"), 32);
  CHECK_FALSE(edit::api_values_or_new_constants(base, removed));
  auto fn = base;
  fn.replace(fn.find("void reset();"), 0, "void start_slow();\n");
  CHECK_FALSE(edit::api_values_or_new_constants(base, fn));
  auto constexpr_fn = base;
  constexpr_fn.replace(constexpr_fn.find("void reset();"), 0, "constexpr float half(float x) { return x / 2; }\n");
  CHECK_FALSE(edit::api_values_or_new_constants(base, constexpr_fn));
  auto field = base;
  field.replace(field.find("r, g, b;"), 8, "r, g, b, a;");
  CHECK_FALSE(edit::api_values_or_new_constants(base, field));
}

TEST_CASE("sandbox: a worker reads the api/ of the blocks that use its block, without them in its neighbors") {
  test::FixtureCopy p("wavkit");
  agents::Sandbox sb(wav(p), "stream.ring", agents::Role::Worker);
  // dsp.chain takes frames from the ring (data link): it uses the ring's api.
  CHECK(std::find(sb.user_blocks().begin(), sb.user_blocks().end(), "dsp.chain") != sb.user_blocks().end());
  auto neighbors = sb.neighbor_blocks();
  CHECK(std::find(neighbors.begin(), neighbors.end(), "dsp.chain") == neighbors.end());
  CHECK(sb.resolve_read("dsp.chain:api/chain.hpp"));
  CHECK_FALSE(sb.resolve_write("dsp.chain:api/chain.hpp"));
  CHECK_FALSE(sb.resolve_read("dsp.chain:impl/chain.cpp"));
  // The tester gets no such reads.
  agents::Sandbox tester(wav(p), "stream.ring", agents::Role::Tester);
  CHECK(tester.user_blocks().empty());
}

// free-AI log: agents that only heard "not linked" / "cannot read" / "not a folder" guessed for
// 20 of 25 steps ("game:", "core:", "common:" for a header of shared.types).
TEST_CASE("sandbox: a refused block names what is readable, a group its readable blocks, a wrong name its absence") {
  test::FixtureCopy p("wavkit");
  agents::Sandbox sb(wav(p), "stream.ring", agents::Role::Worker);
  auto group = sb.resolve_read("stream:api/stream.hpp");
  REQUIRE_FALSE(group);
  CHECK(base::contains(group.error().message, "stream is a group, which has no api/; its blocks readable here: stream.pump"));
  CHECK(base::contains(group.error().message, "readable are your own folder and the api/ of: "));
  CHECK(base::contains(group.error().message, "shared.types"));
  auto none = sb.resolve_read("game:api/shared.hpp");
  REQUIRE_FALSE(none);
  CHECK(base::contains(none.error().message, "there is no block game"));
  auto other = sb.resolve_read("dsp.gain:api/gain.hpp");
  REQUIRE_FALSE(other);
  CHECK(base::contains(other.error().message, "block dsp.gain is not linked to stream.ring"));
}

TEST_CASE("leaf tools: a missing file or folder says what is there instead") {
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  agents::LeafToolHost host(agents::Sandbox(wav(p), "stream.ring", agents::Role::Worker), agents::Role::Worker, tests, {"stream.ring"});
  auto file = host.call({"1", "read_file", R"({"path":"stream.pump:api/shared.hpp"})"});
  CHECK(file.is_error);
  CHECK(base::contains(file.content, "no such file: stream.pump:api/shared.hpp; stream.pump:api has: pump.hpp"));
  auto dir = host.call({"2", "list_dir", R"({"path":"tests/integration"})"});
  CHECK(dir.is_error);
  CHECK(base::contains(dir.content, "no such folder: tests/integration; tests has: contract/, unit/"));
  auto notdir = host.call({"3", "list_dir", R"({"path":"block.ksl"})"});
  CHECK(base::contains(notdir.content, "block.ksl is a file, not a folder"));
  // The own folder of an integration tester exists only after its first file.
  agents::LeafToolHost integ(agents::Sandbox(wav(p), "stream", agents::Role::Tester), agents::Role::Tester, tests, {"stream"});
  auto empty = integ.call({"4", "list_dir", R"({"path":"."})"});
  CHECK_FALSE(empty.is_error);
  CHECK(base::contains(empty.content, "empty: nothing is written here yet"));
}

TEST_CASE("leaf tools: a build broken only in others' files says so, and no tests yet says how tests are built") {
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  std::string summary = "blocks/dsp/gain/impl/gain.cpp:3:1: error: 'x' was not declared\n"
                        "/usr/include/c++/16/bits/unique_ptr.h:1105:30: error: invalid new-expression\n";
  tests.fn = [&](const std::vector<std::string>&) { return build::TestRun{false, false, summary, {}, "build failed\n" + summary}; };
  agents::LeafToolHost host(agents::Sandbox(wav(p), "stream.ring", agents::Role::Worker), agents::Role::Worker, tests, {"stream.ring"});
  auto foreign = host.call({"1", "test", "{}"});
  CHECK(base::contains(foreign.content, "None of these errors is in a file you may change (blocks/dsp/gain/impl/gain.cpp)"));
  summary = "blocks/stream/ring/impl/ring.cpp:9:1: error: 'y' was not declared\n" + summary;
  auto own = host.call({"2", "test", "{}"});
  CHECK_FALSE(base::contains(own.content, "None of these errors"));
  // The tester's own impl/ is not its file either.
  agents::LeafToolHost tester(agents::Sandbox(wav(p), "stream.ring", agents::Role::Tester), agents::Role::Tester, tests, {"stream.ring"});
  CHECK(base::contains(tester.call({"3", "test", "{}"}).content, "None of these errors is in a file you may change"));
  summary = "CMake Error at CMakeLists.txt:149 (add_executable): No SOURCES given to target: x_tests\n";
  CHECK(base::contains(host.call({"4", "test", "{}"}).content, "CMakeLists.txt is generated by Karkas"));
  tests.fn = [](const std::vector<std::string>&) { return build::TestRun{true, false, "", {}, "tests none found\n"}; };
  auto none = host.call({"5", "test", "{}"});
  CHECK(base::contains(none.content, "No test of stream.ring exists yet"));
  CHECK(base::contains(none.content, "doctest"));
}

TEST_CASE("leaf tools: a build and the tests are no time of the agent that waits for them (ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  const std::chrono::milliseconds works{30};
  const auto slow = [&] {
    std::this_thread::sleep_for(works);
    return build::TestRun{true, true, "", {}, "tests ok\n"};
  };
  tests.fn = [&](const std::vector<std::string>&) { return slow(); };
  tests.build_fn = tests.check_fn = slow;
  agents::LeafToolHost host(agents::Sandbox(wav(p), "stream.ring", agents::Role::Worker), agents::Role::Worker, tests, {"stream.ring"});
  CHECK(host.call({"1", "test", "{}"}).held >= works);
  CHECK(host.call({"2", "build", "{}"}).held >= works);
  CHECK(host.call({"3", "read_file", R"({"path":"impl/ring.cpp"})"}).held.count() == 0);
  agents::LeafToolHost wide(agents::Sandbox::project_wide(wav(p), {}, {}, {}, false), agents::Role::Worker, tests, {});
  CHECK(wide.call({"4", "test", "{}"}).held >= works);
}

TEST_CASE("leaf tools: a build that was ended is no failed one (ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  const std::string words = "the build is not finished: it wrote nothing for 600 s\nit last wrote: [7/40] Linking gain\n";
  tests.build_fn = tests.check_fn = [&] {
    build::TestRun r{false, false, base::split(words, '\n').front(), {}, words};
    r.cut = "it wrote nothing for 600 s";
    return r;
  };
  tests.fn = [&](const std::vector<std::string>&) { return tests.build_fn(); };
  agents::LeafToolHost host(agents::Sandbox(wav(p), "stream.ring", agents::Role::Worker), agents::Role::Worker, tests, {"stream.ring"});
  agents::LeafToolHost wide(agents::Sandbox::project_wide(wav(p), {}, {}, {}, false), agents::Role::Worker, tests, {});
  for (auto* h : {&host, &wide}) {
    for (const char* tool : {"build", "test"}) {
      CAPTURE(tool);
      CHECK(h->call({"1", tool, "{}"}).content == words);
    }
  }
}

TEST_CASE("leaf tools: an agent runs the tests of its block, the tester of imported code every test of the project (ADR 0100)") {
  test::TempDir d{"every_test"};
  test::write(d / "project.ksl", "@project old\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "src/player.cpp", "int player() { return 1; }\n");
  test::write(d / "blocks/player/block.ksl", "@block player\npurpose plays\nkind leaf\nthread any\nfiles src/player.cpp\n");
  const auto schema = project::load_schema(d.path());
  REQUIRE(schema);
  test::FakeTests tests;
  agents::LeafToolHost worker(agents::Sandbox(*schema, "player", agents::Role::Worker), agents::Role::Worker, tests, {"player"});
  CHECK_FALSE(worker.call({"1", "test", "{}"}).is_error);
  CHECK(tests.calls == std::vector<std::vector<std::string>>{{"player"}});
  CHECK(tests.all_calls.empty());
  // Its test lies in the folder of the project's tests, where no block has it.
  agents::LeafToolHost tester(agents::Sandbox(*schema, "player", agents::Role::Tester), agents::Role::Tester, tests, {"player"});
  CHECK_FALSE(tester.call({"2", "test", "{}"}).is_error);
  CHECK(tests.all_calls == std::vector<std::vector<std::string>>{{"player"}});
}

TEST_CASE("leaf tools: grep refuses ReDoS patterns and safely scans huge single-line files without stack overflow") {
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  // Write a 200 KiB single-line file that would overflow libstdc++ std::regex stack on .* patterns.
  test::write(p / "blocks/stream/ring/impl/minified.cpp", "// prefix_marker " + std::string(200 * 1024, 'x') + "\n");
  agents::LeafToolHost host(agents::Sandbox(wav(p), "stream.ring", agents::Role::Worker), agents::Role::Worker, tests, {"stream.ring"});

  auto redos1 = host.call({"1", "grep", R"({"pattern":"(a+)+$","path":"impl"})"});
  CHECK(redos1.is_error);
  CHECK(base::contains(redos1.content, "ReDoS"));

  auto redos2 = host.call({"2", "grep", R"({"pattern":"(a|aa)+b","path":"impl"})"});
  CHECK(redos2.is_error);

  auto backref = host.call({"3", "grep", R"({"pattern":"([a-z]+)\\1","path":"impl"})"});
  CHECK(backref.is_error);

  auto too_long = host.call({"4", "grep", fmt::format(R"({{"pattern":"{}","path":"impl"}})", std::string(600, 'a'))});
  CHECK(too_long.is_error);

  // Huge single-line file with wildcard regex completes quickly without crashing.
  auto wildcard = host.call({"5", "grep", R"({"pattern":"prefix_marker.*x","path":"impl/minified.cpp"})"});
  CHECK_FALSE(wildcard.is_error);
  CHECK(base::contains(wildcard.content, "impl/minified.cpp:1:"));
}

TEST_CASE("architect tools: write_api refuses symlinks, backslashes and traversal outside api/") {
  test::FixtureCopy p("wavkit");
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  REQUIRE((*idx)->update());
  agents::ArchitectToolHost host(p.path(), **idx, "stream", {});

  // Normal write succeeds.
  auto ok = host.call({"1", "write_api", R"({"block":"stream.ring","file":"extra.hpp","code":"#pragma once\n"})"});
  CHECK_FALSE(ok.is_error);
  CHECK(std::filesystem::exists(p / "blocks/stream/ring/api/extra.hpp"));

  // Backslashes and '..' are refused.
  CHECK(host.call({"2", "write_api", R"({"block":"stream.ring","file":"..\\evil.hpp","code":"x"})"}).is_error);
  CHECK(host.call({"3", "write_api", R"({"block":"stream.ring","file":"sub\\evil.hpp","code":"x"})"}).is_error);
  CHECK(host.call({"4", "write_api", R"({"block":"stream.ring","file":"../evil.hpp","code":"x"})"}).is_error);

#ifndef _WIN32  // a symlink needs a privilege on Windows (docs/adr/0046)
  // Symlinked file and symlinked subdirectory inside api/ are refused.
  test::TempDir outside{"outside_api"};
  test::write(outside / "victim.hpp", "original");
  std::filesystem::create_symlink(outside / "victim.hpp", p / "blocks/stream/ring/api/link.hpp");
  std::filesystem::create_directory_symlink(outside.path(), p / "blocks/stream/ring/api/out_dir");

  auto sym_file = host.call({"5", "write_api", R"({"block":"stream.ring","file":"link.hpp","code":"overwritten"})"});
  CHECK(sym_file.is_error);
  CHECK(base::contains(sym_file.content, "symlink"));
  CHECK(test::read(outside / "victim.hpp") == "original");

  auto sym_dir = host.call({"6", "write_api", R"({"block":"stream.ring","file":"out_dir/pwned.hpp","code":"pwned"})"});
  CHECK(sym_dir.is_error);
  CHECK_FALSE(std::filesystem::exists(outside / "pwned.hpp"));
#endif
}

TEST_CASE("sandbox: the repair agent works on the whole project, and only on code its blocks own (ADR 0085)") {
  test::FixtureCopy p("wavkit");
  test::write(p / "build/generated.cpp", "int x;\n");
  test::write(p / ".karkas/secret.txt", "x\n");
  auto sb = agents::Sandbox::project_wide(wav(p), {}, {"blocks/stream/ring/tests/contract/ring_contract.cpp"}, {"stream.ring"}, false);
  CHECK(sb.resolve_read("blocks/stream/ring/impl/ring.cpp"));
  CHECK(sb.resolve_read("blocks/mix/block.ksl"));
  CHECK(sb.resolve_read("CMakeLists.txt"));
  CHECK_FALSE(sb.resolve_read("build/generated.cpp"));
  CHECK_FALSE(sb.resolve_read(".karkas/secret.txt"));
  CHECK_FALSE(sb.resolve_read("../other"));
  CHECK_FALSE(sb.resolve_read("/etc/passwd"));
  CHECK(sb.resolve_write("blocks/mix/impl/mix.cpp"));
  CHECK(sb.resolve_write("blocks/mix/impl/new_file.cpp"));
  CHECK(sb.resolve_write("blocks/stream/ring/tests/unit/new_test.cpp"));
  CHECK(sb.resolve_write("blocks/mix/api/mix.hpp"));
  CHECK(sb.resolve_write("cmake/user.cmake"));
  CHECK(sb.resolve_write("blocks/stream/ring/tests/contract/ring_contract.cpp"));  // it does not compile
  CHECK_FALSE(sb.resolve_write("blocks/mix/tests/contract/mix_contract.cpp"));
  CHECK_FALSE(sb.resolve_write("CMakeLists.txt"));
  CHECK_FALSE(sb.resolve_write("blocks/new/impl/a.cpp"));
  auto card = sb.resolve_write("blocks/mix/block.ksl");
  REQUIRE_FALSE(card);
  CHECK_MESSAGE(base::contains(card.error().message, "needs_contract_change"), card.error().message);
  CHECK(sb.display(*sb.resolve_read("stream.ring:api/ring.hpp")) == "blocks/stream/ring/api/ring.hpp");  // a worker's way to say it
  CHECK(sb.api_access_of(*sb.resolve_read("blocks/stream/ring/api/ring.hpp")) == agents::ApiAccess::ValuesOnly);
  CHECK(sb.api_access_of(*sb.resolve_read("blocks/mix/api/mix.hpp")) == agents::ApiAccess::Full);
  auto free = agents::Sandbox::project_wide(wav(p), {}, {}, {"stream.ring"}, true);
  CHECK(free.api_access_of(*free.resolve_read("blocks/stream/ring/api/ring.hpp")) == agents::ApiAccess::Full);

  // The human limited the ticket: everything is readable, only the blocks of the scope change.
  auto scoped = agents::Sandbox::project_wide(wav(p), {"stream"}, {}, {}, true);
  CHECK(scoped.resolve_read("blocks/mix/impl/mix.cpp"));
  CHECK(scoped.resolve_write("blocks/stream/pump/impl/pump.cpp"));
  auto outside = scoped.resolve_write("blocks/mix/impl/mix.cpp");
  REQUIRE_FALSE(outside);
  CHECK_MESSAGE(base::contains(outside.error().message, "stream"), outside.error().message);
  CHECK_FALSE(scoped.resolve_write("cmake/user.cmake"));
}

TEST_CASE("tools: the repair agent's build shows the errors by block, a frozen api/ keeps its declarations (ADR 0085)") {
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  tests.check_fn = [] {
    build::TestRun r;
    r.errors = {"blocks/mix/impl/mix.cpp:3:1: error: no", "blocks/stream/ring/impl/ring.cpp:4:1: error: no"};
    r.broken = {"mix", "stream.ring"};
    r.text = "build failed\n";
    return r;
  };
  agents::LeafToolHost host(agents::Sandbox::project_wide(wav(p), {}, {}, {"stream.ring"}, false), agents::Role::Worker, tests, {});
  const auto call = [&](const std::string& name, const nlohmann::json& in) { return host.call({"1", name, in.dump()}); };
  const auto build = call("build", nlohmann::json::object());
  CHECK_MESSAGE(base::contains(build.content, "== mix (1 error(s))"), build.content);
  CHECK(base::contains(build.content, "== stream.ring (1 error(s))"));
  const auto header = test::read(p / "blocks/stream/ring/api/ring.hpp");
  auto r = call("write_file", {{"path", "blocks/stream/ring/api/ring.hpp"}, {"content", header + "void other();\n"}});
  CHECK(r.is_error);
  r = call("write_file", {{"path", "blocks/mix/api/mix.hpp"}, {"content", test::read(p / "blocks/mix/api/mix.hpp") + "void other();\n"}});
  CHECK_MESSAGE(!r.is_error, r.content);
  CHECK(host.written().contains("blocks/mix/api/mix.hpp"));
  for (const auto& t : host.tools()) CHECK_MESSAGE(!base::contains(t.description, "your block"), t.name);
}

namespace {

// A web page: app uses gallery, gallery reads the texts of content, theme styles all of them (docs/adr/0086).
struct WebPage {
  test::TempDir d{"web"};
  WebPage() {
    test::write(d / "project.ksl", "@project site\nlang    html css javascript\n");
    card("app", "kind entry\nthread ui\ncall gallery:render\nuse theme\n");
    card("gallery", "kind leaf\nthread ui\ncall content:texts\nfn render(root) -> void\n");
    card("content", "kind leaf\nthread any\nfn texts() -> list\n");
    card("care", "kind leaf\nthread any\nfn topics() -> list\n");
    card("theme", "kind shared\nthread ui\nnote the stylesheet theme.css of every block\n");
    test::write(d / "blocks/app/index.html", "<main id=\"root\"></main>\n");
    test::write(d / "blocks/gallery/gallery.js", "var gallery = {};\n");
    test::write(d / "blocks/content/content.js", "var content = {};\n");
    test::write(d / "blocks/theme/theme.css", "body { margin: 0 }\n");
  }
  void card(const std::string& id, const std::string& lines) { test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose does " + id + "\n" + lines); }
  project::Schema schema() {
    auto s = project::load_schema(d.path());
    REQUIRE(s);
    return *s;
  }
};

}  // namespace

TEST_CASE("sandbox: outside C/C++ the files of a block lie in its folder (ADR 0086)") {
  WebPage w;
  agents::Sandbox sb(w.schema(), "gallery", agents::Role::Worker);
  for (const char* p : {"gallery.js", "img/pig.svg", "tests/unit/gallery.test.js", "impl/old.js"}) CHECK_MESSAGE(sb.resolve_write(p), p);
  for (const char* p : {"block.ksl", "tests/contract/gallery.test.js", "mocks/x.js", "AGENTS.md", "../content/content.js", "content:content.js"}) {
    CHECK_MESSAGE(!sb.resolve_write(p), p);
  }
  auto own = sb.resolve_read("gallery.js");
  REQUIRE(own);
  CHECK(sb.display(*own) == "gallery.js");
  auto n = sb.resolve_read("content:content.js");
  REQUIRE_MESSAGE(n, (n ? "" : n.error().str()));
  CHECK(sb.display(*n) == "content:content.js");
  CHECK(sb.resolve_read("theme:theme.css"));  // shared
  CHECK(sb.resolve_read("app:index.html"));   // it uses this block
  auto refused = sb.resolve_read("nowhere:x.js");
  REQUIRE_FALSE(refused);
  CHECK_MESSAGE(base::contains(refused.error().message, "as '<block>:<file>'"), refused.error().message);

  CHECK_FALSE(sb.resolve_read("care:care.js"));  // not linked

  agents::Sandbox tester(w.schema(), "gallery", agents::Role::Tester);
  CHECK(tester.resolve_read("gallery.js"));  // its public names are the contract
  CHECK(tester.resolve_write("tests/contract/gallery.test.js"));
  CHECK_FALSE(tester.resolve_write("gallery.js"));
}

TEST_CASE("sandbox: the block of the stylesheet reads the pages and scripts it styles (ADR 0086)") {
  WebPage w;
  agents::Sandbox sb(w.schema(), "theme", agents::Role::Worker);
  for (const char* p : {"app:index.html", "gallery:gallery.js", "content:content.js"}) CHECK_MESSAGE(sb.resolve_read(p), p);
  CHECK_FALSE(sb.resolve_write("gallery:gallery.js"));
  const auto n = sb.neighbor_blocks();
  CHECK(std::find(n.begin(), n.end(), "gallery") != n.end());
}

TEST_CASE("sandbox: the repair agent writes the files of a block outside C/C++, not its card or contract tests (ADR 0086)") {
  WebPage w;
  auto sb = agents::Sandbox::project_wide(w.schema(), {}, {}, {}, false);
  CHECK(sb.resolve_write("blocks/gallery/gallery.js"));
  CHECK(sb.resolve_write("blocks/theme/theme.css"));
  CHECK_FALSE(sb.resolve_write("blocks/gallery/block.ksl"));
  CHECK_FALSE(sb.resolve_write("blocks/gallery/tests/contract/gallery.test.js"));
  CHECK_FALSE(sb.resolve_write("blocks/block.ksl"));
}

TEST_CASE("tools: read_file gives one function by its name (ADR 0088)") {
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  test::write(p / "blocks/stream/ring/impl/extra.cpp", "int a() {\n  return 1;\n}\n\nint b() {\n  return 2;\n}\n");
  agents::LeafToolHost host(agents::Sandbox(wav(p), "stream.ring", agents::Role::Worker), agents::Role::Worker, tests, {"stream.ring"});
  auto r = host.call({"1", "read_file", R"({"path":"impl/extra.cpp","name":"b"})"});
  CHECK(r.content == "lines 5-7\nint b() {\n  return 2;\n}\n");
  r = host.call({"2", "read_file", R"({"path":"impl/extra.cpp","name":"c"})"});
  CHECK(r.is_error);
  CHECK_MESSAGE(base::contains(r.content, "no definition of c"), r.content);
}

TEST_CASE("sandbox: who tries to break a repair reads the whole project and writes nothing but tests (ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::write(p / ".karkas/secret.txt", "x\n");
  const auto sb = agents::Sandbox::tests_only(wav(p), {"stream.ring"}, "");
  for (const char* f : {"blocks/stream/ring/impl/ring.cpp", "blocks/mix/impl/mix.cpp", "blocks/stream/ring/tests/contract/ring_contract.cpp", "stream.ring:api/ring.hpp"}) {
    CHECK_MESSAGE(sb.resolve_read(f), f);
  }
  CHECK_FALSE(sb.resolve_read(".karkas/secret.txt"));
  CHECK(sb.resolve_write("blocks/stream/ring/tests/unit/wraps.cpp"));
  for (const char* f : {"blocks/stream/ring/impl/ring.cpp", "blocks/stream/ring/api/ring.hpp", "blocks/stream/ring/tests/contract/ring_contract.cpp",
                        "blocks/stream/ring/block.ksl", "blocks/mix/tests/unit/mix.cpp", "cmake/user.cmake"}) {
    CAPTURE(f);
    const auto no = sb.resolve_write(f);
    REQUIRE_FALSE(no);
    CHECK_MESSAGE(base::contains(no.error().message, "nothing but tests, as files in blocks/stream/ring/tests/unit/"), no.error().message);
  }
}

TEST_CASE("sandbox: the tests that attack imported code lie in the folder of the project's tests (ADR 0100)") {
  test::TempDir d{"attack_imported"};
  test::write(d / "project.ksl", "@project old\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\n");
  test::write(d / "src/player.cpp", "int player() { return 1; }\n");
  test::write(d / "blocks/player/block.ksl", "@block player\npurpose plays\nkind leaf\nthread any\nfiles src/player.cpp\n");
  const auto schema = project::load_schema(d.path());
  REQUIRE(schema);
  const auto sb = agents::Sandbox::tests_only(*schema, {"player"}, "tests");
  CHECK(sb.imported());
  CHECK(sb.resolve_read("src/player.cpp"));
  CHECK(sb.resolve_write("tests/player_twice.cpp"));
  for (const char* f : {"src/player.cpp", "src/new.cpp", "blocks/player/tests/unit/x.cpp", "tests"}) CHECK_MESSAGE(!sb.resolve_write(f), f);
}

TEST_CASE("sandbox: who tries to break a repair writes beside the tests that are there, not over them (ADR 0100)") {
  test::FixtureCopy p("wavkit");
  auto sb = agents::Sandbox::tests_only(wav(p), {"stream.ring"}, "");
  sb.keep({"blocks/stream/ring/tests/unit/ring_test.cpp"});
  const auto no = sb.resolve_write("blocks/stream/ring/tests/unit/ring_test.cpp");
  REQUIRE_FALSE(no);
  CHECK_MESSAGE(base::contains(no.error().message, "in a file of its own"), no.error().message);
  CHECK(sb.resolve_write("blocks/stream/ring/tests/unit/attack.cpp"));
}

TEST_CASE("sandbox: a test that shows what is still broken is not its worker's to change (ADR 0100)") {
  test::FixtureCopy p("wavkit");
  const std::string shows = "blocks/stream/ring/tests/unit/wraps.cpp";
  test::write(p / shows, "int wraps;\n");
  agents::Sandbox worker(wav(p), "stream.ring", agents::Role::Worker);
  worker.keep({shows});
  const auto no = worker.resolve_write("tests/unit/wraps.cpp");
  REQUIRE_FALSE(no);
  CHECK_MESSAGE(base::contains(no.error().message, "needs_tester"), no.error().message);
  CHECK(worker.resolve_read("tests/unit/wraps.cpp"));
  CHECK(worker.resolve_write("tests/unit/other.cpp"));
  CHECK_FALSE(worker.renewed(wav(p)).resolve_write("tests/unit/wraps.cpp"));  // also after its card changed in the run
  auto wide = agents::Sandbox::project_wide(wav(p), {}, {}, {}, false);
  wide.keep({shows});
  CHECK_FALSE(wide.resolve_write(shows));
  CHECK(wide.resolve_write("blocks/stream/ring/tests/unit/other.cpp"));
}

TEST_CASE("tools: who tries to break a repair runs the tests of its blocks, writes tests and reports done or failed (ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  agents::LeafToolHost host(agents::Sandbox::tests_only(wav(p), {"stream.ring", "mix"}, ""), agents::Role::Tester, tests, {"stream.ring", "mix"});
  CHECK_FALSE(host.call({"1", "test", "{}"}).is_error);
  CHECK(tests.calls == std::vector<std::vector<std::string>>{{"stream.ring", "mix"}});
  CHECK(tests.checks == 0);  // not the whole project: that comes before the ticket closes
  CHECK(host.call({"2", "write_file", R"({"path":"blocks/mix/impl/mix.cpp","content":"x"})"}).is_error);
  CHECK_FALSE(host.call({"3", "write_file", R"({"path":"blocks/mix/tests/unit/attack.cpp","content":"x"})"}).is_error);
  CHECK(host.written() == std::set<std::string>{"blocks/mix/tests/unit/attack.cpp"});
  for (const auto& t : host.tools()) {
    CAPTURE(t.name);
    CHECK_FALSE(base::contains(t.description + t.schema_json, "impl/ or"));
    if (t.name != "report") continue;
    CHECK_MESSAGE(base::contains(t.description, "could not break"), t.description);
    CHECK_FALSE_MESSAGE(base::contains(t.schema_json, "needs_contract_change"), t.schema_json);
  }
  CHECK(host.call({"4", "report", R"({"status":"fixed"})"}).is_error);
  CHECK_FALSE(host.call({"5", "report", R"({"status":"failed","cause":"wraps at 3 channels"})"}).is_error);
}

TEST_CASE("tools: what is left of a bug in the agent's own block is its to repair, said once (ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  const auto leaves = [](const std::string& block) { return R"({"status":"fixed","cause":"c","fix":"f","left":[{"block":")" + block + R"(","what":"pop() has the same mistake"}]})"; };
  agents::LeafToolHost worker(agents::Sandbox(wav(p), "stream.ring", agents::Role::Worker), agents::Role::Worker, tests, {"stream.ring"});
  worker.want_whole_repair();
  CHECK_FALSE(worker.call({"1", "report", leaves("stream.pump")}).is_error);  // another block's part is asked of that one
  const auto own = worker.call({"2", "report", leaves("stream.ring")});
  CHECK(own.is_error);
  CHECK_MESSAGE(base::contains(own.content, "left names stream.ring, which is yours"), own.content);
  CHECK_FALSE(worker.call({"3", "report", leaves("stream.ring")}).is_error);  // it cannot: the ticket hears it

  agents::LeafToolHost wide(agents::Sandbox::project_wide(wav(p), {"stream"}, {}, {}, false), agents::Role::Worker, tests, {});
  wide.want_whole_repair();
  CHECK_FALSE(wide.call({"4", "report", leaves("dsp.echo")}).is_error);
  CHECK(wide.call({"5", "report", leaves("stream.ring")}).is_error);

  agents::LeafToolHost feature(agents::Sandbox(wav(p), "stream.ring", agents::Role::Worker), agents::Role::Worker, tests, {"stream.ring"});
  CHECK_FALSE(feature.call({"6", "report", leaves("stream.ring")}).is_error);
}

TEST_CASE("sandbox: its answers and the tools of an agent name the folders as the project calls them (T-0019, ADR 0100)") {
  test::FixtureCopy p("wavkit");
  test::give_own_folders(p.path());
  const auto s = wav(p);
  test::FakeTests tests;
  std::string said;
  const auto told = [&](const agents::IToolHost& host) {
    for (const auto& t : host.tools()) said += t.description + " " + t.schema_json + "\n";
  };
  const auto refused = [&](agents::LeafToolHost& host, const std::string& tool, const std::string& path) {
    const auto r = host.call({"1", tool, nlohmann::json{{"path", path}, {"content", "x"}, {"old", "x"}, {"new", "y"}}.dump()});
    CHECK_MESSAGE(r.is_error, path);
    said += base::replace_all(r.content, "'" + path + "'", "that file") + "\n";  // the path that was asked for is said as it was
  };
  agents::LeafToolHost worker(agents::Sandbox(s, "stream.ring", agents::Role::Worker), agents::Role::Worker, tests, {"stream.ring"});
  told(worker);
  CHECK_MESSAGE(base::contains(said, "code/ring.cpp"), said);
  refused(worker, "edit_file", "impl/ring.cpp");
  CHECK_MESSAGE(base::contains(said, "writing is allowed only in code/, checks/unit/"), said);
  refused(worker, "write_file", "include/ring.hpp");
  CHECK_MESSAGE(base::contains(said, "include/ is the frozen contract"), said);
  refused(worker, "read_file", "stream.pump:code/pump.cpp");
  refused(worker, "read_file", "dsp:include/x.hpp");
  agents::LeafToolHost tester(agents::Sandbox(s, "stream.ring", agents::Role::Tester), agents::Role::Tester, tests, {"stream.ring"});
  told(tester);
  refused(tester, "read_file", "code/ring.cpp");
  CHECK_MESSAGE(base::contains(said, "code/ is not readable"), said);
  agents::LeafToolHost wide(agents::Sandbox::project_wide(s, {}, {}, {"stream.ring"}, false), agents::Role::Worker, tests, {});
  told(wide);
  refused(wide, "write_file", "src/stream/ring/notes.txt");
  CHECK_MESSAGE(base::contains(said, "you may write the include/, code/ and checks/unit/ of every block"), said);
  refused(wide, "write_file", "src/stream/ring/include/ring.hpp");
  told(agents::DesignToolHost(s, {}, p / ".karkas/design", "1-"));

  tests.fn = [](const std::vector<std::string>&) { return build::TestRun{true, false, "", {}, "tests none found\n"}; };
  said += worker.call({"1", "test", "{}"}).content;
  CHECK_MESSAGE(base::contains(said, "every checks/**/*.cpp of the block"), said);
  test::write(p / "page/project.ksl", "@project page\nlang    javascript\ndirs    blocks=src tests=checks\n");
  test::write(p / "page/src/list/block.ksl", "@block list\npurpose sorts\nkind leaf\nthread any\nfn sort(rows) -> rows\n");
  const auto page = project::load_schema(p / "page");
  REQUIRE(page);
  agents::LeafToolHost script(agents::Sandbox(*page, "list", agents::Role::Worker), agents::Role::Worker, tests, {"list"});
  told(script);
  said += script.call({"1", "test", "{}"}).content;
  CHECK_MESSAGE(base::contains(said, "write it in checks/unit/"), said);
  const auto usual = test::usual_folders(said);
  CHECK_MESSAGE(usual.empty(), usual);
}

TEST_CASE("tools: a folder name with a backslash or a quote leaves the schemas of the tools readable (T-0019, ADR 0100)") {
  project::Dirs dirs;
  dirs.blocks = "src\\parts";
  dirs.impl = "the \"code\"";
  const auto tools = agents::in_own_folders({agents::tool_def("read_file"), agents::tool_def("write_file")}, dirs);
  REQUIRE(tools.size() == 2);
  for (const auto& t : tools) CHECK_MESSAGE(nlohmann::json::accept(t.schema_json), t.schema_json);
  const auto schema = nlohmann::json::parse(tools[1].schema_json, nullptr, false);
  CHECK_MESSAGE(base::contains(schema.dump(), R"(the \"code\"/ring.cpp)"), schema.dump());
}

TEST_CASE("leaf tools: code that would be gone from the project is said once before it goes, and kept (bugs.txt 33)") {
  // A worker was told to remove from a file of 1157 lines what a split had brought to new blocks. It cut 800 lines; the new blocks had the
  // classes by name and hardly any of their code, no version control kept the old file, and the ticket ended as if the work were done.
  test::FixtureCopy p("wavkit");
  test::FakeTests tests;
  const auto scene = [](const std::string& name, int from, int to) {
    std::string out = "class " + name + " {\npublic:\n  void update(float dt) {\n";
    for (int i = from; i < to; ++i) out += fmt::format("    position_{0} += speed_{0} * dt;\n", i);
    return out + "  }\n};\n";
  };
  const auto menu = scene("MenuScene", 0, 20), playing = scene("PlayingScene", 100, 180), fishing = scene("FishingScene", 200, 280);
  const auto file = p / "blocks/stream/ring/impl/scene.cpp";
  test::write(file, menu + playing + fishing);
  const auto host = [&] {
    return agents::LeafToolHost(agents::Sandbox(wav(p), "stream.ring", agents::Role::Worker), agents::Role::Worker, tests, {"stream.ring"});
  };
  const auto write = [](agents::LeafToolHost& h, const std::string& path, const std::string& content) {
    return h.call({"1", "write_file", nlohmann::json{{"path", path}, {"content", content}}.dump()});
  };
  SUBCASE("refused once with what goes, then done with a copy") {
    auto h = host();
    const auto first = write(h, "impl/scene.cpp", menu);
    CHECK(first.is_error);
    CHECK_MESSAGE(base::contains(first.content, "not written yet: 162 lines of code would go from impl/scene.cpp"), first.content);
    CHECK(base::contains(first.content, "PlayingScene, FishingScene"));
    CHECK_FALSE(base::contains(first.content, "MenuScene"));
    CHECK(test::read(file) == menu + playing + fishing);
    CHECK(h.removed().empty());
    const auto second = write(h, "impl/scene.cpp", menu);
    CHECK_FALSE_MESSAGE(second.is_error, second.content);
    CHECK(test::read(file) == menu);
    REQUIRE(h.removed().size() == 1);
    CHECK(base::contains(h.removed().front(), "162 lines of code went from impl/scene.cpp"));
    CHECK(test::read(p / ".karkas/cache/removed/001/blocks/stream/ring/impl/scene.cpp") == menu + playing + fishing);
    CHECK(base::contains(second.content, ".karkas/cache/removed/001/blocks/stream/ring/impl/scene.cpp"));
    // The next run that takes code out of the same file writes over no older copy.
    test::write(file, menu + playing);
    auto later = host();
    CHECK(write(later, "impl/scene.cpp", menu).is_error);
    CHECK_FALSE(write(later, "impl/scene.cpp", menu).is_error);
    CHECK(test::read(p / ".karkas/cache/removed/001/blocks/stream/ring/impl/scene.cpp") == menu + playing + fishing);
    CHECK(test::read(p / ".karkas/cache/removed/002/blocks/stream/ring/impl/scene.cpp") == menu + playing);
  }
  SUBCASE("the new place has the names and not the code") {
    test::write(p / "blocks/stream/pump/impl/scenes.cpp", "class PlayingScene {\npublic:\n  void update(float) {}\n};\nclass FishingScene {\npublic:\n  void update(float) {}\n};\n");
    auto h = host();
    CHECK(write(h, "impl/scene.cpp", menu).is_error);
  }
  SUBCASE("code that was moved is no loss") {
    test::write(p / "blocks/stream/pump/impl/playing.cpp", "#include \"pump.hpp\"\nnamespace playing {\n" + playing + "}\n");
    auto h = host();
    CHECK_FALSE(write(h, "impl/fishing.cpp", fishing).is_error);  // by this run, in a file of its own
    const auto r = write(h, "impl/scene.cpp", menu);
    CHECK_FALSE_MESSAGE(r.is_error, r.content);
    CHECK(h.removed().empty());
  }
  SUBCASE("many small steps come to the same") {
    auto h = host();
    const auto cut = [&](int from, int to) {
      return h.call({"1", "edit_file", nlohmann::json{{"path", "impl/scene.cpp"}, {"old", scene("", from, to).substr(43)}, {"new", "  }\n};\n"}}.dump()});
    };
    CHECK_FALSE_MESSAGE(cut(140, 180).is_error, "less than what is said");
    const auto r = cut(240, 280);
    CHECK_MESSAGE(r.is_error, r.content);
    CHECK(base::contains(r.content, "80 lines of code would go"));
  }
  SUBCASE("a file that is written anew, and one of this run, go as they are") {
    auto h = host();
    CHECK_FALSE(write(h, "impl/scene.cpp", menu + scene("Playing", 300, 380) + scene("Fishing", 400, 480)).is_error);
    CHECK_FALSE(write(h, "impl/draft.cpp", scene("Draft", 500, 600)).is_error);
    CHECK_FALSE(write(h, "impl/draft.cpp", "int draft();\n").is_error);
  }
}
