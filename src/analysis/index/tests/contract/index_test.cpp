#include <doctest/doctest.h>

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/code_files.hpp"
#include "kk/analysis/commands.hpp"
#include "kk/analysis/watch.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/test/indexed.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
namespace fs = std::filesystem;

TEST_CASE("index: tables follow the DDL of 7.1") {
  test::FixtureCopy p("wavkit");
  auto idx = open_index(p.path());
  update(*idx);
  auto& db = idx->db();
  auto count = [&](const char* sql) {
    auto s = db.q(sql);
    return s.step() ? s.i64(0) : -1;
  };
  CHECK(count("SELECT COUNT(*) FROM blocks") == 17);
  CHECK(count("SELECT COUNT(*) FROM ports WHERE block='stream.ring'") == 4);
  CHECK(count("SELECT COUNT(*) FROM links WHERE kind='call'") == 3);
  CHECK(count("SELECT COUNT(*) FROM links WHERE kind='data'") == 5);
  CHECK(count("SELECT COUNT(*) FROM invariants WHERE block='stream.ring'") == 3);
  CHECK(count("SELECT COUNT(*) FROM history WHERE block='stream.ring'") == 1);
  // Subtree with a recursive CTE (7.3).
  CHECK(count("WITH RECURSIVE sub(id) AS (SELECT 'dsp' UNION ALL SELECT b.id FROM blocks b JOIN sub ON b.parent = sub.id) "
              "SELECT COUNT(*) FROM sub") == 5);
  auto s = db.q("SELECT thread_src, thread_dst FROM links WHERE src_block='stream.pump' AND dst_block='stream.ring'");
  REQUIRE(s.step());
  CHECK(s.text(0) == "reader");
  CHECK(s.text(1) == "any");
}

TEST_CASE("index: statuses from approvals, files and test results") {
  test::FixtureCopy p("wavkit");
  test::write(p / "blocks/dsp/reverb/block.ksl",
              "@block dsp.reverb\npurpose apply Schroeder reverb to frames\nkind    leaf\nthread  main\n"
              "fn      process(Frame[]) -> void\nuse     shared.types\ninv     zero mix leaves samples unchanged\n");
  test::write(p / "blocks/dsp/reverb/api/reverb.hpp", "#pragma once\nstruct IReverb { virtual ~IReverb() = default; };\n");
  auto idx = open_index(p.path());
  update(*idx);
  auto status = [&](std::string_view id) { return idx->snapshot().block(id)->status; };
  CHECK(status("dsp.reverb") == "design");

  auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  auto files = analysis::collect_code_files(*schema);
  project::StateStore store(p.path());
  REQUIRE(store.freeze_api("dsp.reverb", analysis::block_api_hash(files, "dsp.reverb")));
  update(*idx);
  CHECK(status("dsp.reverb") == "api_frozen");

  test::write(p / "blocks/dsp/reverb/tests/contract/reverb_contract.cpp", "// tests\n");
  update(*idx);
  CHECK(status("dsp.reverb") == "tests_ready");

  test::write(p / "blocks/dsp/reverb/impl/reverb.cpp", "// karkas:skeleton\n");
  update(*idx);
  CHECK(status("dsp.reverb") == "tests_ready");
  test::write(p / "blocks/dsp/reverb/impl/reverb.cpp", "#include \"reverb.hpp\"\n");
  update(*idx);
  CHECK(status("dsp.reverb") == "implemented");

  schema = project::load_schema(p.path());
  files = analysis::collect_code_files(*schema);
  project::TestResult r;
  r.block = "dsp.reverb";
  r.code_hash = analysis::block_test_hash(*schema, files, "dsp.reverb");
  r.contract = {1, 2};
  r.failures = {"contract: zero mix leaves samples unchanged"};
  REQUIRE(store.record_tests({r}));
  update(*idx);
  CHECK(status("dsp.reverb") == "failing");
  CHECK(status("dsp") == "failing");
  CHECK(idx->snapshot().block("dsp")->failed_tests == 1);

  r.contract = {2, 2};
  r.failures.clear();
  REQUIRE(store.record_tests({r}));
  update(*idx);
  CHECK(status("dsp.reverb") == "passing");

  // Code change makes the result stale: back to implemented.
  test::write(p / "blocks/dsp/reverb/impl/reverb.cpp", "#include \"reverb.hpp\"\n// edited\n");
  update(*idx);
  CHECK(status("dsp.reverb") == "implemented");

  // A changed api after freezing; needs_review marks.
  REQUIRE(store.mark_review("dsp.chain", "api of dsp.reverb changed"));
  update(*idx);
  CHECK(status("dsp.chain") == "needs_review");
}

TEST_CASE("index: a leaf that is a header alone is implemented, one that is only declared waits (T-0025)") {
  test::FixtureCopy p("wavkit");
  test::write(p / "blocks/dsp/reverb/block.ksl",
              "@block dsp.reverb\npurpose apply Schroeder reverb to frames\nkind    leaf\nthread  main\n"
              "fn      process(Frame[]) -> void\nuse     shared.types\ninv     zero mix leaves samples unchanged\n");
  test::write(p / "blocks/dsp/reverb/tests/contract/reverb_contract.cpp", "// tests\n");
  test::write(p / "blocks/dsp/reverb/api/reverb.hpp", "#pragma once\ntemplate <class F>\nvoid process(F& frames);\n");
  auto idx = open_index(p.path());
  update(*idx);
  CHECK(idx->snapshot().block("dsp.reverb")->status == "tests_ready");
  test::write(p / "blocks/dsp/reverb/api/reverb.hpp", "#pragma once\ntemplate <class F>\nvoid process(F& frames) { for (auto& f : frames) f = f; }\n");
  update(*idx);
  CHECK(idx->snapshot().block("dsp.reverb")->status == "implemented");
}

TEST_CASE("watch: inotify reports card and ticket changes after a debounce (GUI live updates)") {
  test::FixtureCopy p("wavkit");
  std::mutex mu;
  std::condition_variable cv;
  int events = 0;
  analysis::Watcher w;
  REQUIRE(w.start(p.path(), [&] {
    std::lock_guard lk(mu);
    ++events;
    cv.notify_all();
  }, std::chrono::milliseconds(50)));
  auto wait_event = [&](int n) {
    std::unique_lock lk(mu);
    return cv.wait_for(lk, std::chrono::seconds(5), [&] { return events >= n; });
  };
  test::write(p / "blocks/dsp/gain/block.ksl", test::read(p / "blocks/dsp/gain/block.ksl") + "note    edited\n");
  CHECK(wait_event(1));
  test::write(p / ".karkas/tickets/T-0001.ksl", "@ticket T-0001\nkind    bug\n");  // new folder inside the tree
  CHECK(wait_event(2));
  w.stop();
  CHECK_FALSE(w.running());
}

TEST_CASE("watch: what other programs keep in folders of their own wakes nobody") {
  test::FixtureCopy p("wavkit");
  const std::vector<std::filesystem::path> theirs = {p / ".tool/work/run.log", p / ".venv/lib/x.py", p / "blocks/dsp/gain/__pycache__/x.pyc"};
  for (const auto& f : theirs) test::write(f, "one\n");
  std::mutex mu;
  std::condition_variable cv;
  int events = 0;
  analysis::Watcher w;
  REQUIRE(w.start(p.path(), [&] {
    std::lock_guard lk(mu);
    ++events;
    cv.notify_all();
  }, std::chrono::milliseconds(20)));
  auto comes = [&](std::chrono::milliseconds within) {
    std::unique_lock lk(mu);
    return cv.wait_for(lk, within, [&] { return events > 0; });
  };
  for (const auto& f : theirs) {
    CAPTURE(f.string());
    test::write(f, "two\n");
    CHECK_FALSE(comes(std::chrono::milliseconds(200)));  // the whole project would be read for it
    std::lock_guard lk(mu);
    events = 0;
  }
  test::write(p / ".karkas/tickets/T-0001.ksl", "@ticket T-0001\nkind    bug\n");
  CHECK(comes(std::chrono::seconds(5)));
  w.stop();
}

TEST_CASE("index: a new ticket or run journal alone refreshes those tables without analyzing or checking the code (ADR 0029)") {
  test::FixtureCopy p("wavkit");
  auto idx = open_index(p.path());
  update(*idx);
  auto drift_before = idx->snapshot().drift.size();
  test::write(p / ".karkas/tickets/T-0002.ksl",
              "@ticket T-0002\nkind    feature\norigin  human\nstatus  open\ntask    louder\n--- trail\n");
  test::write(p / ".karkas/runs/20261114-worker-stream.ring.jsonl",
              "{\"type\":\"run_end\",\"ticket\":\"T-0002\",\"role\":\"worker\",\"block\":\"stream.ring\",\"outcome\":\"done\",\"ts\":1}\n");
  auto st = update(*idx);
  CHECK(st.changed);
  CHECK(st.service_only);
  CHECK(st.analyzed == 0);
  auto snap = idx->snapshot();
  REQUIRE(snap.tickets.size() == 1);
  CHECK(snap.tickets[0].id == "T-0002");
  CHECK(idx->runs().size() == 1);
  CHECK(snap.drift.size() == drift_before);
  // Nothing new: the fast path; a card change: the whole update again.
  CHECK_FALSE(update(*idx).changed);
  auto card = p / "blocks/stream/ring/block.ksl";
  test::write(card, test::read(card) + "\nnote    a change of the card\n");
  auto st2 = update(*idx);
  CHECK(st2.changed);
  CHECK_FALSE(st2.service_only);
}

TEST_CASE("index: a run served by a launched Claude Code session gets that session's cost (ADR 0031)") {
  test::FixtureCopy p("wavkit");
  const std::string run = "20261120-101010-001-worker-stream.ring.jsonl";
  test::write(p / ".karkas/runs" / run,
              "{\"type\":\"run_start\",\"ticket\":\"T-0001\",\"ts\":1790000000}\n"
              "{\"type\":\"run_end\",\"ticket\":\"T-0001\",\"role\":\"worker\",\"block\":\"stream.ring\",\"provider\":\"mcp\","
              "\"model\":\"claude-sonnet-5-5\",\"tier\":\"medium\",\"attempt\":1,\"input_tokens\":900,\"output_tokens\":80,"
              "\"cache_write_tokens\":4000,\"cache_write_1h_tokens\":4000,\"cache_read_tokens\":3000,\"cost_usd\":0.02,"
              "\"duration_ms\":900,\"steps\":3,\"outcome\":\"done\",\"ts\":1790000100}\n");
  // The session's result reached costs.jsonl after the run had been indexed: the row follows it.
  auto idx = open_index(p.path());
  update(*idx);
  REQUIRE(idx->runs().size() == 1);
  CHECK_FALSE(idx->runs()[0].session_cost);
  CHECK(idx->runs()[0].cache_write_1h_tokens == 4000);
  const std::string session =
      "{\"run\":\"" + run + "\",\"model\":\"claude-sonnet-5-5\",\"cost_usd\":0.0703,\"is_error\":true,\"usage\":{"
      "\"input_tokens\":6,\"cache_creation_input_tokens\":16821,\"cache_read_input_tokens\":21224,\"output_tokens\":84,"
      "\"cache_creation\":{\"ephemeral_1h_input_tokens\":16821}}}\n";
  test::write(p / ".karkas/mcp/launch/costs.jsonl", session);
  update(*idx);
  auto r = idx->runs()[0];
  CHECK(r.session_cost);
  CHECK(r.cost_usd == doctest::Approx(0.0703));
  CHECK(r.cache_write_tokens == 16821);
  CHECK(r.cache_write_1h_tokens == 16821);
  CHECK(r.cache_read_tokens == 21224);
  // A second session of the run (after a refusal) adds to it.
  test::write(p / ".karkas/mcp/launch/costs.jsonl",
              session + "{\"run\":\"" + run + "\",\"model\":\"claude-opus-5-5\",\"cost_usd\":0.5746,\"usage\":{\"input_tokens\":22,"
                        "\"cache_creation_input_tokens\":45524,\"cache_read_input_tokens\":318412,\"output_tokens\":7334}}\n");
  update(*idx);
  r = idx->runs()[0];
  CHECK(r.cost_usd == doctest::Approx(0.6449));
  CHECK(r.output_tokens == 84 + 7334);
  // A rebuild from scratch reads both again.
  idx.reset();
  fs::remove(p / ".karkas/index.db");
  auto idx2 = open_index(p.path());
  update(*idx2);
  CHECK(idx2->runs()[0].session_cost);
  CHECK(idx2->runs()[0].cost_usd == doctest::Approx(0.6449));
}

TEST_CASE("index: a session without a price gives its run the tokens it reported (ADR 0090)") {
  test::FixtureCopy p("wavkit");
  const std::string run = "20261219-040541-169-worker-stream.ring.jsonl";
  test::write(p / ".karkas/runs" / run,
              "{\"type\":\"run_end\",\"role\":\"worker\",\"block\":\"stream.ring\",\"provider\":\"mcp\",\"model\":\"Antigravity\","
              "\"input_tokens\":100,\"output_tokens\":78761,\"cache_write_tokens\":84682,\"cache_read_tokens\":153086,\"cost_usd\":0.0,"
              "\"steps\":5,\"outcome\":\"done\",\"ts\":1797631691}\n");
  auto idx = open_index(p.path());
  update(*idx);
  const std::string row = "{\"run\":\"" + run + "\",\"model\":\"Some Model\",\"usage\":{\"input_tokens\":16746,\"output_tokens\":470,"
                          "\"cache_read_input_tokens\":24164,\"cache_creation_input_tokens\":0}}\n";
  test::write(p / ".karkas/mcp/launch/costs.jsonl", row);
  update(*idx);
  auto r = idx->runs()[0];
  CHECK(r.session_cost);
  CHECK(r.input_tokens == 16746);
  CHECK(r.output_tokens == 470);
  CHECK(r.cache_write_tokens == 0);
  CHECK(r.cost_usd == 0);
  test::write(p / ".karkas/mcp/launch/costs.jsonl", row + row);  // the run was started again
  update(*idx);
  CHECK(idx->runs()[0].output_tokens == 940);
}

TEST_CASE("index: the facts of another index are taken, only the files that differ are read again (ADR 0099)") {
  // Its facts of a file: one name with the size of the text.
  struct Sizes : analysis::ICodeAnalyzer {
    std::vector<std::string> read;
    analysis::FileFacts analyze(const analysis::CodeFile& f, std::string_view text) override {
      read.push_back(f.path);
      analysis::FileFacts out;
      out.symbols.push_back({"n" + std::to_string(text.size()), "var", 1});
      return out;
    }
    analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override { return {}; }
  };
  const auto names = [](analysis::Index& idx) {
    std::string out;
    auto s = idx.db().q("SELECT file, name FROM symbols ORDER BY 1, 2");
    while (s.step()) out += s.text(0) + " " + s.text(1) + "\n";
    return out;
  };
  test::FixtureCopy a("wavkit"), b("wavkit");
  const std::string ring = "blocks/stream/ring/api/ring.hpp";
  test::write(b / ring, test::read(b / ring) + "\nint only_here(int n);\n");
  Sizes first, second, alone;
  auto one = open_index(a.path());
  REQUIRE(one->update({false, &first}));
  REQUIRE(first.read.size() > 3);
  auto two = open_index(b.path());
  REQUIRE(two->take_facts(a / ".karkas/index.db"));
  REQUIRE(two->update({false, &second}));
  CHECK(second.read == std::vector<std::string>{ring});
  // The answers are those of an index that read every file itself.
  auto own = analysis::Index::open_at(b.path(), b / "own.db");
  REQUIRE(own);
  REQUIRE((*own)->update({false, &alone}));
  CHECK(alone.read.size() == first.read.size());
  CHECK(names(*two) == names(**own));
  // None there: said, and none made.
  CHECK_FALSE(two->take_facts(a / "missing.db"));
  CHECK_FALSE(fs::exists(a / "missing.db"));
}

// The name says which language the code is in, the folder what other blocks see of it (docs/adr/0051).
TEST_CASE("index: two files with the same text and other names are read each by its name") {
  struct Names : analysis::ICodeAnalyzer {
    std::vector<std::string> read;
    analysis::FileFacts analyze(const analysis::CodeFile& f, std::string_view) override {
      read.push_back(f.path);
      analysis::FileFacts out;
      out.symbols.push_back({f.role + fs::path(f.path).extension().string(), "var", 1});
      return out;
    }
    analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override { return {}; }
  };
  test::FixtureCopy p("wavkit");
  const std::string ring = "blocks/stream/ring/";
  for (const char* f : {"impl/same.c", "impl/same.cpp", "api/same.h", "impl/again.c"}) test::write(p / (ring + f), "int f(int class);\n");
  Names reader;
  auto idx = open_index(p.path());
  for (const bool again : {false, true}) {
    REQUIRE(idx->update({again, &reader}));
    std::string out;
    auto s = idx->db().q("SELECT file, name FROM symbols WHERE file LIKE '%same.%' OR file LIKE '%again.%' ORDER BY 1");
    while (s.step()) out += s.text(0).substr(ring.size()) + " " + s.text(1) + "\n";
    CHECK(out == "api/same.h api.h\nimpl/again.c impl.c\nimpl/same.c impl.c\nimpl/same.cpp impl.cpp\n");
  }
  // A file that only got another name is read anew.
  fs::rename(p / (ring + "impl/again.c"), p / (ring + "impl/again.cc"));
  REQUIRE(idx->update({false, &reader}));
  auto s = idx->db().q("SELECT name FROM symbols WHERE file LIKE '%again.cc'");
  REQUIRE(s.step());
  CHECK(s.text(0) == "impl.cc");
  CHECK(idx->cached_facts(analysis::collect_code_files(*idx->schema()), &reader).facts.at(ring + "api/same.h").symbols.at(0).name == "api.h");
}

// Its language comes from the build, which may change while the file does not (docs/adr/0133).
TEST_CASE("index: a file is read again when the build says something else of it, and only then") {
  struct Langs : analysis::ICodeAnalyzer {
    std::vector<std::string> read;
    analysis::FileFacts analyze(const analysis::CodeFile& f, std::string_view) override {
      read.push_back(f.path);
      analysis::FileFacts out;
      out.symbols.push_back({"lang_" + (f.build ? f.build->lang : ""), "var", 1});
      return out;
    }
    analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override { return {}; }
  };
  test::FixtureCopy p("wavkit");
  const std::string ring = "blocks/stream/ring/";
  test::write(p / (ring + "impl/low.c"), "#include \"low.h\"\n");
  test::write(p / (ring + "impl/low.h"), "int low(int n);\n");
  Langs reader;
  auto idx = open_index(p.path());
  const auto header = [&] {
    auto s = idx->db().q("SELECT name FROM symbols WHERE file LIKE '%impl/low.h'");
    return s.step() ? s.text(0) : std::string();
  };
  const auto compile = [&](const std::string& with) {
    test::write(p / "build/compile_commands.json", "[{\"directory\": \"" + p.path().generic_string() + "\", \"file\": \"" + ring + "impl/low.c\", \"command\": \"" + with + " -c " + ring + "impl/low.c\"}]");
  };
  REQUIRE(idx->update({false, &reader}));
  CHECK(header() == "lang_");
  reader.read.clear();
  compile("cc");
  REQUIRE(idx->update({false, &reader}));
  CHECK(header() == "lang_c");
  CHECK(reader.read == std::vector<std::string>{ring + "impl/low.h"});  // the name of low.c says it already
  reader.read.clear();
  compile("cc -O2 -DLEVEL=3");  // nothing that changes how it is read
  REQUIRE(idx->update({false, &reader}));
  CHECK(reader.read.empty());
  compile("c++");
  REQUIRE(idx->update({false, &reader}));
  CHECK(header() == "lang_cpp");
  fs::remove(p / "build/compile_commands.json");
  REQUIRE(idx->update({false, &reader}));
  CHECK(header() == "lang_");
}

TEST_CASE("index: corrupted index.db is recreated automatically and Db::q never aborts on bad SQL") {
  test::FixtureCopy p("wavkit");
  {
    auto idx = open_index(p.path());
    update(*idx);
    auto bad = idx->db().q("SELECT * FROM missing_table_xyz");
    CHECK_FALSE(bad.error().empty());
    CHECK_FALSE(bad.step());
    CHECK_FALSE(bad.run());
  }
  test::write(p / ".karkas/index.db", std::string("corrupted-not-a-sqlite-header\0\xff\xfe", 32));
  auto reopened = open_index(p.path());
  auto st = update(*reopened);
  CHECK(st.changed);
  CHECK(st.blocks == 17);
}

TEST_CASE("index: a closed box is of others, its files are listed and have no facts (ADR 0124)") {
  test::TempDir d{"idx_box"};
  test::write(d / "project.ksl", "@project old\nlang    cpp\n");
  test::write(d / "a.c", "int mine(void) { return 1; }\n");
  test::write(d / "libs/win/win.c", "int window(void) { return 1; }\n");
  test::write(d / "blocks/code/block.ksl", "@block code\npurpose old code\nkind leaf\nthread any\nfiles ./\nbox open\n");
  test::write(d / "blocks/win/block.ksl", "@block win\npurpose windows\nkind leaf\nthread any\nfiles libs/win/\nbox closed\n");
  struct Read : analysis::ICodeAnalyzer {
    std::vector<std::string> files;
    analysis::FileFacts analyze(const analysis::CodeFile& f, std::string_view) override {
      files.push_back(f.path);
      analysis::FileFacts out;
      out.symbols.push_back({"one", "function", 1});
      return out;
    }
    analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override { return {}; }
  } read;
  auto idx = open_index(d.path());
  REQUIRE(idx->update({false, &read}));
  CHECK(read.files == std::vector<std::string>{"a.c"});
  CHECK(idx->snapshot().block("code")->status == "implemented");
  CHECK(idx->snapshot().block("win")->status == "foreign");
  auto count = [&](const char* sql) {
    auto s = idx->db().q(sql);
    return s.step() ? s.i64(0) : -1;
  };
  CHECK(count("SELECT COUNT(*) FROM files WHERE block='win'") == 1);
  CHECK(count("SELECT COUNT(*) FROM symbols WHERE block='win'") == 0);
  CHECK(count("SELECT COUNT(*) FROM symbols WHERE block='code'") == 1);
  CHECK(count("SELECT COUNT(*) FROM drift") == 0);
}

TEST_CASE("index: what a function writes and whether other files see it is kept with its facts (ADR 0124)") {
  struct Once : analysis::ICodeAnalyzer {
    int read = 0;
    analysis::FileFacts analyze(const analysis::CodeFile&, std::string_view) override {
      ++read;
      analysis::DefFact d{.name = "up", .kind = "function", .from = 1, .to = 2, .hash = "h"};
      d.writes = {"g_n"};
      d.hidden = true;
      analysis::FileFacts out;
      out.defs = {d};
      return out;
    }
    analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts&) override { return {}; }
  };
  test::TempDir d("index_writes");
  test::write(d / "project.ksl", "@project x\nlang    cpp\n");
  test::write(d / "a.c", "int x;\n");
  test::write(d / "blocks/code/block.ksl", "@block code\npurpose all\nkind    leaf\nthread  any\nfiles   ./\nbox     open\n");
  Once first, second;
  REQUIRE(open_index(d.path())->update({false, &first}));
  const auto s = project::load_schema(d.path());
  REQUIRE(s);
  const auto facts = open_index(d.path())->cached_facts(analysis::collect_code_files(*s), &second);
  CHECK(first.read == 1);
  CHECK(second.read == 0);  // from the file of the index
  const auto& up = facts.facts.at("a.c").defs.at(0);
  CHECK(up.writes == std::vector<std::string>{"g_n"});
  CHECK(up.hidden);
}

TEST_CASE("index: bytes that are no UTF-8 in the names of a file end nothing, and a later run reads what the first one used") {
  struct Once : analysis::ICodeAnalyzer {
    std::string checked;  // the name the checks were given
    analysis::FileFacts analyze(const analysis::CodeFile&, std::string_view) override {
      analysis::FileFacts out;
      out.symbols.push_back({"caf\xe9", "var", 1});
      out.refs.push_back({1, "include", "\xc3.h"});
      out.defs.push_back({.name = "caf\xe9", .kind = "data", .from = 1, .to = 1, .hash = "h"});
      return out;
    }
    analysis::CheckOutput check(const project::Schema&, const analysis::IndexFacts& f) override {
      checked = f.facts.at("a.c").symbols.at(0).name;
      return {};
    }
  } first, second;
  test::TempDir d("index_bytes");
  test::write(d / "project.ksl", "@project x\nlang    cpp\n");
  test::write(d / "a.c", "int x;\n");
  test::write(d / "blocks/code/block.ksl", "@block code\npurpose all\nkind    leaf\nthread  any\nfiles   ./\nbox     open\n");
  REQUIRE(open_index(d.path())->update({false, &first}));
  test::write(d / "blocks/code/block.ksl", "@block code\npurpose the whole code\nkind    leaf\nthread  any\nfiles   ./\nbox     open\n");
  REQUIRE(open_index(d.path())->update({false, &second}));  // from the file of the index
  CHECK(first.checked == "caf\xef\xbf\xbd");
  CHECK(second.checked == first.checked);
}
