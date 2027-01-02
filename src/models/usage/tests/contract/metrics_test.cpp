#include <doctest/doctest.h>

#include <unistd.h>

#include "kk/analysis/index.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/models/metrics.hpp"
#include "kk/models/tokens.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {
project::Config priced() {
  project::Config c;
  c.prices["claude-opus-5-5"] = {4.0, 20.0, 0.20, -1, -1};
  c.prices["claude-haiku-5-5"] = {0.10, 0.50, -1, -1, -1};
  return c;
}
}  // namespace

TEST_CASE("metrics: cost formula of 16.2") {
  auto cfg = priced();
  models::Tokens t{1'000'000, 100'000, 200'000, 0, 500'000};
  // haiku: 1M*0.10 + 0.2M*0.10*1.25 + 0.5M*0.10*0.1 + 0.1M*0.50 = 0.1 + 0.025 + 0.005 + 0.05
  auto h = models::cost_usd(cfg, "anthropic", "claude-haiku-5-5", t);
  REQUIRE(h);
  CHECK(*h == doctest::Approx(0.18));
  // opus with an absolute cache-read price and a 1h write: 1M*4 + 0.5M*0.2 + 0.1M*20 + 0.1M*4*2
  models::Tokens o{1'000'000, 100'000, 0, 100'000, 500'000};
  auto c = models::cost_usd(cfg, "anthropic", "claude-opus-5-5", o);
  REQUIRE(c);
  CHECK(*c == doctest::Approx(4.0 + 0.1 + 2.0 + 0.8));
}

TEST_CASE("metrics: unpriced cloud model is an error, local models are free") {
  auto cfg = priced();
  auto r = models::cost_usd(cfg, "anthropic", "claude-sonnet-5-5", {});
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "claude-sonnet-5-5"));
  auto l = models::cost_usd(cfg, "openai_compat", "qwen-coder", {100, 100, 0, 0, 0});
  REQUIRE(l);
  CHECK(*l == 0.0);
}

TEST_CASE("metrics: cost report recomputes money from current prices") {
  analysis::RunRow r;
  r.ticket = "T-1";
  r.role = "worker";
  r.block = "stream.ring";
  r.provider = "openai_compat";
  r.model = "deepseek-v4-pro";
  r.input_tokens = 26937;
  r.output_tokens = 15576;
  r.cache_read_tokens = 164352;
  r.cost_usd = 0.0;  // stored before the model had a price
  project::Config c;
  c.prices["deepseek-v4-pro"] = {0.66, 1.98, 0.022, 0, 0};
  auto rep = models::cost_report(c, {r}, "model");
  REQUIRE(rep);
  CHECK(base::contains(*rep, "deepseek-v4-pro"));
  // (26937*0.66 + 164352*0.022 + 15576*1.98) / 1e6 = 0.0522, not the stored 0.
  CHECK(base::contains(*rep, "0.0522"));
}

TEST_CASE("metrics: journal lines, active marker, runs row, report") {
  test::FixtureCopy p("wavkit");
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  REQUIRE((*idx)->update());
  auto j = models::RunJournal::open(p.path(), {"T-0001", "worker", "stream.ring", "anthropic", "claude-haiku-5-5", "cheap", 1});
  REQUIRE(j);
  CHECK(models::active_runs(p.path()).size() == 1);
  REQUIRE(j->step("request", R"({"tokens":10})"));
  models::Tokens t{1000, 200, 300, 0, 4000};
  auto cost = models::cost_usd(priced(), "anthropic", "claude-haiku-5-5", t);
  REQUIRE(cost);
  auto row = j->finish(t, *cost, 1500, 3, "fixed", idx->get());
  REQUIRE(row);
  CHECK(models::active_runs(p.path()).empty());
  auto text = test::read(j->path());
  CHECK(base::contains(text, "\"type\":\"run_start\""));
  CHECK(base::contains(text, "\"type\":\"step\""));
  CHECK(base::contains(text, "\"type\":\"run_end\""));
  auto runs = (*idx)->runs();
  REQUIRE(runs.size() == 1);
  CHECK(runs[0].cache_write_tokens == 300);
  // Re-indexing does not duplicate the run (journal is the key).
  REQUIRE((*idx)->update({true, nullptr}));
  CHECK((*idx)->runs().size() == 1);
  auto rep = models::cost_report(priced(), runs, "block");
  REQUIRE(rep);
  CHECK(base::contains(*rep, "stream.ring"));
  CHECK(base::contains(*rep, "total"));
  project::Config empty;
  CHECK_FALSE(models::cost_report(empty, runs, "role"));
  CHECK_FALSE(models::cost_report(priced(), runs, "colour"));
}

TEST_CASE("metrics: a marker whose owner process is gone is dropped") {
  test::FixtureCopy p("wavkit");
  auto idx = analysis::Index::open(p.path());
  REQUIRE(idx);
  REQUIRE((*idx)->update());
  auto j = models::RunJournal::open(p.path(), {"T-0001", "worker", "stream.ring", "anthropic", "claude-haiku-5-5", "cheap", 1});
  REQUIRE(j);
  CHECK(models::active_runs(p.path()).size() == 1);
  // Simulate a killed run: overwrite the marker's pid with one that does not exist.
  auto marker = j->path().parent_path() / "active" / (j->path().stem().string() + ".json");
  auto text = test::read(marker);
  REQUIRE(base::contains(text, "\"pid\""));
  auto dead = text.substr(0, text.rfind("\"pid\"")) + "\"pid\": 2147483647}";
  test::write(marker, dead);
  CHECK(models::active_runs(p.path()).empty());
}

TEST_CASE("metrics: --since parsing") {
  CHECK(models::parse_since("2026-11-07").value() == 1794009600);
  CHECK(models::parse_since("1730000000").value() == 1730000000);
  CHECK_FALSE(models::parse_since("yesterday"));
  CHECK_FALSE(models::parse_since("abcd-ef-gh"));
  CHECK_FALSE(models::parse_since("2026-1x-07"));
  // A day no calendar has is no day near it.
  CHECK(models::parse_since("2028-02-29").value() == 1835395200);
  for (const char* none : {"2026-13-45", "2026-00-00", "0000-00-00", "9999-99-99", "2026-02-29", "2026-04-31", "2026-11-00"}) {
    CAPTURE(none);
    CHECK_FALSE(models::parse_since(none));
  }
}

TEST_CASE("metrics: a stop request reaches its run only, and goes away with it (ADR 0019)") {
  test::FixtureCopy p("wavkit");
  auto a = models::RunJournal::open(p.path(), {"T-0001", "worker", "stream.ring", "anthropic", "claude-haiku-5-5", "cheap", 1});
  auto b = models::RunJournal::open(p.path(), {"T-0001", "tester", "stream.ring", "anthropic", "claude-haiku-5-5", "cheap", 1});
  REQUIRE(a);
  REQUIRE(b);
  CHECK_FALSE(a->stop_requested());
  REQUIRE(models::request_stop(p.path(), a->path().filename()));
  CHECK(a->stop_requested());
  CHECK_FALSE(b->stop_requested());
  auto act = models::active_runs(p.path());
  REQUIRE(act.size() == 2);
  for (const auto& r : act) {
    CHECK(r.pid == ::getpid());
    CHECK(r.stopping == (r.journal.filename() == a->path().filename()));
  }
  REQUIRE(a->finish({}, 0, 1, 1, "cancelled"));
  auto stop = a->path().parent_path() / "active" / (a->path().stem().string() + ".stop");
  CHECK_FALSE(std::filesystem::exists(stop));
  CHECK(models::active_runs(p.path()).size() == 1);
  // Not active any more: nothing to stop.
  CHECK_FALSE(models::request_stop(p.path(), a->path()));
  // An orphaned stop file (the run was killed) is cleaned up.
  REQUIRE(base::write_file(stop, "1\n"));
  (void)models::active_runs(p.path());
  CHECK_FALSE(std::filesystem::exists(stop));
}

TEST_CASE("metrics: stats per role and tier, and the runs and MCP traffic of a ticket (ADR 0026)") {
  kk::test::TempDir d{"stats"};
  std::vector<kk::analysis::RunRow> runs(3);
  runs[0].ticket = "T-0001";
  runs[0].role = "orchestrator";
  runs[0].tier = "strong";
  runs[0].steps = 1;
  runs[0].outcome = "dispatch";
  runs[0].journal = "20261113-100000-000-orchestrator-root.jsonl";
  runs[1] = runs[0];
  runs[1].role = "worker";
  runs[1].block = "stream.ring";
  runs[1].tier = "cheap";
  runs[1].steps = 4;
  runs[1].outcome = "max_steps";
  runs[1].journal = "20261113-100010-000-worker-stream.ring.jsonl";
  runs[2] = runs[1];
  runs[2].outcome = "done";
  runs[2].attempt = 2;
  kk::test::write(d.path() / ".karkas/mcp/traffic/20261113-100010-000-worker-stream.ring.jsonl",
                  "{\"turn\":\"x-001\",\"shown\":20000,\"whole\":true,\"seen\":false}\n{\"turn\":\"x-001\",\"answer\":300}\n"
                  "{\"turn\":\"x-002\",\"shown\":1000,\"whole\":false,\"seen\":false}\n");
  auto all = kk::models::stats_report(runs, "", d.path());
  CHECK(kk::base::contains(all, "worker               cheap                2       50%"));
  auto one = kk::models::stats_report(runs, "T-0001", d.path());
  CHECK(kk::base::contains(one, "total: 3 runs (1 orchestrator, 2 worker), 9 steps"));
  CHECK(kk::base::contains(one, "mcp traffic: 4 turns, 2 of them whole (0 shorter by seen), 42000 chars shown (95% in whole turns)"));
}

TEST_CASE("metrics: cost report prices 1-hour cache writes at 2x and takes a session's own cost (ADR 0031)") {
  project::Config c;
  c.prices["claude-opus-5-5"] = {4.0, 20.0, 0.20, -1, -1};
  analysis::RunRow est;
  est.ticket = "T-1";
  est.role = "orchestrator";
  est.provider = "mcp";
  est.model = "claude-opus-5-5";
  est.input_tokens = 10;
  est.output_tokens = 2248;
  est.cache_write_tokens = 14883;
  est.cache_write_1h_tokens = 14883;
  est.cache_read_tokens = 37458;
  auto rep = models::cost_report(c, {est}, "");
  REQUIRE(rep);
  // 10*4 + 14883*8 + 37458*0.20 + 2248*20 = 171,567 / 1e6 (the session reported $0.1716); at 1.25x it was 0.1270.
  CHECK_MESSAGE(base::contains(*rep, "0.1716"), *rep);
  analysis::RunRow s = est;
  s.session_cost = true;
  s.cost_usd = 0.2;
  rep = models::cost_report(c, {est, s}, "");
  REQUIRE(rep);
  CHECK_MESSAGE(base::contains(*rep, "0.3716"), *rep);
  CHECK(base::contains(*rep, "1 of 2 run(s) by what their sessions reported"));
}

TEST_CASE("metrics: a run without a price shows its tokens and is not called free (ADR 0090)") {
  project::Config c;
  analysis::RunRow r;
  r.role = "worker";
  r.provider = "mcp";
  r.model = "Antigravity";
  r.input_tokens = 16746;
  r.output_tokens = 470;
  r.cache_read_tokens = 24164;
  CHECK(models::unpriced(r));
  auto rep = models::cost_report(c, {r}, "model");
  REQUIRE(rep);
  CHECK_MESSAGE(base::contains(*rep, "1 of 1 run(s) without a known price"), *rep);
  CHECK(base::contains(*rep, "\"Antigravity\" = { input ="));  // the line that gives it one

  // [prices] prices it, also when its session reported the tokens.
  c.prices["Antigravity"] = {1.5, 7.5, 0.075, -1, -1};
  r.session_cost = true;
  rep = models::cost_report(c, {r}, "model");
  REQUIRE(rep);
  // (16746*1.5 + 470*7.5 + 24164*0.075) / 1e6
  CHECK_MESSAGE(base::contains(*rep, "0.0305"), *rep);
  CHECK_FALSE(base::contains(*rep, "without a known price"));

  // A price known when the run ended (the model's list price) is kept without a line in [prices].
  r.cost_usd = 0.0305;
  r.session_cost = false;
  CHECK_FALSE(models::unpriced(r));
  rep = models::cost_report(project::Config{}, {r}, "model");
  REQUIRE(rep);
  CHECK(base::contains(*rep, "0.0305"));

  analysis::RunRow failed;  // a session that never started spent nothing
  failed.provider = "mcp";
  CHECK_FALSE(models::unpriced(failed));

  CHECK(models::short_count(812) == "812");
  CHECK(models::short_count(48823) == "49K");
  CHECK(models::short_count(1532599) == "1.5M");
}
