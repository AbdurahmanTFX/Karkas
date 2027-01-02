#include "kk/models/metrics.hpp"

#include <fmt/format.h>

#include <csignal>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <ctime>
#include <map>
#include <nlohmann/json.hpp>
#include <set>

#include "kk/analysis/index.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/models/tokens.hpp"
#include "kk/project/config.hpp"

namespace kk::models {

using json = nlohmann::json;

// Karkas AI is a subscription (docs/adr/0062): its runs cost nothing per token here.
bool is_local_provider(std::string_view provider) { return provider == "openai_compat" || provider == "mcp" || provider == "karkas_ai"; }

VoidResult check_price(const project::Config& cfg, std::string_view provider, std::string_view model) {
  if (cfg.prices.contains(std::string(model)) || is_local_provider(provider)) return {};
  return kk::fail("price",
                  fmt::format("no price for model '{}' in [prices] of karkas.toml; fill it from the official pricing page",
                              model));
}

Result<double> cost_usd(const project::Config& cfg, std::string_view provider, std::string_view model,
                            const Tokens& t) {
  auto it = cfg.prices.find(std::string(model));
  if (it == cfg.prices.end()) {
    if (is_local_provider(provider)) return 0.0;
    auto r = check_price(cfg, provider, model);
    return std::unexpected(r.error());
  }
  const auto& p = it->second;
  double in = p.input;
  double w5 = p.cache_write_5m >= 0 ? p.cache_write_5m : in * cfg.cache_write_5m;
  double w1 = p.cache_write_1h >= 0 ? p.cache_write_1h : in * cfg.cache_write_1h;
  double rd = p.cache_read >= 0 ? p.cache_read : in * cfg.cache_read;
  double usd = static_cast<double>(t.input) * in + static_cast<double>(t.cache_write_5m) * w5 +
               static_cast<double>(t.cache_write_1h) * w1 + static_cast<double>(t.cache_read) * rd +
               static_cast<double>(t.output) * p.output;
  return usd / 1'000'000.0;
}

bool unpriced(const analysis::RunRow& r) { return r.cost_usd <= 0 && r.input_tokens + r.output_tokens + r.cache_write_tokens > 0; }

std::string short_count(std::int64_t n) {
  if (n >= 1'000'000) return fmt::format("{:.1f}M", static_cast<double>(n) / 1e6);
  return n >= 1000 ? fmt::format("{}K", (n + 500) / 1000) : std::to_string(n);
}

namespace {

std::string stamp() {
  auto now = std::chrono::system_clock::now();
  auto t = std::chrono::system_clock::to_time_t(now);
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
  std::tm tm = base::utc_tm(t);
  char buf[32];
  std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%S", &tm);
  return fmt::format("{}-{:03d}", buf, ms);
}

std::string safe(std::string s) {
  for (auto& c : s) {
    if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-')) c = '_';
  }
  return s.empty() ? "-" : s;
}

}  // namespace

Result<RunJournal> RunJournal::open(const fs::path& project_root, RunInfo info) {
  RunJournal j;
  auto dir = project_root / ".karkas" / "runs";
  std::error_code ec;
  fs::create_directories(dir / "active", ec);
  auto base = fmt::format("{}-{}-{}", stamp(), safe(info.role), safe(info.block));
  j.path_ = dir / (base + ".jsonl");
  for (int i = 2; fs::exists(j.path_); ++i) j.path_ = dir / fmt::format("{}-{}.jsonl", base, i);
  j.marker_ = dir / "active" / (j.path_.stem().string() + ".json");
  j.stop_ = dir / "active" / (j.path_.stem().string() + ".stop");
  j.info_ = std::move(info);
  json start = {{"type", "run_start"}, {"ticket", j.info_.ticket}, {"role", j.info_.role},  {"block", j.info_.block},
                {"provider", j.info_.provider}, {"model", j.info_.model}, {"tier", j.info_.tier},
                {"attempt", j.info_.attempt}, {"ts", base::unix_now()}, {"pid", base::current_pid()}};
  if (auto r = base::append_file(j.path_, base::dump_json(start) + "\n"); !r) return std::unexpected(r.error());
  json marker = start;
  marker["journal"] = j.path_.filename().string();
  if (auto r = base::write_file(j.marker_, base::dump_json(marker)); !r) return std::unexpected(r.error());
  return j;
}

RunJournal::~RunJournal() {
  if (!finished_ && !marker_.empty()) {
    std::error_code ec;
    fs::remove(marker_, ec);
    fs::remove(stop_, ec);
  }
}

bool RunJournal::stop_requested() const {
  std::error_code ec;
  return !stop_.empty() && fs::exists(stop_, ec);
}

VoidResult RunJournal::step(std::string_view kind, std::string_view payload_json) {
  json payload;
  try {
    payload = json::parse(payload_json.empty() ? "null" : payload_json);
  } catch (const json::exception&) {
    payload = std::string(payload_json);
  }
  json line = {{"type", "step"}, {"n", ++n_}, {"kind", kind}, {"ts", base::unix_now()}, {"data", payload}};
  return base::append_file(path_, base::dump_json(line) + "\n");
}

Result<analysis::RunRow> RunJournal::finish(const Tokens& t, double cost, std::int64_t duration_ms, int steps,
                                             std::string_view outcome, analysis::Index* idx) {
  analysis::RunRow r;
  r.ticket = info_.ticket;
  r.role = info_.role;
  r.block = info_.block;
  r.provider = info_.provider;
  r.model = info_.model;
  r.tier = info_.tier;
  r.attempt = info_.attempt;
  r.input_tokens = t.input;
  r.output_tokens = t.output;
  r.cache_write_tokens = t.cache_write();
  r.cache_read_tokens = t.cache_read;
  r.cost_usd = cost;
  r.duration_ms = duration_ms;
  r.steps = steps;
  r.outcome = std::string(outcome);
  r.ts = base::unix_now();
  r.journal = path_.filename().string();
  json end = {{"type", "run_end"},          {"ticket", r.ticket},
              {"role", r.role},             {"block", r.block},
              {"provider", r.provider},     {"model", r.model},
              {"tier", r.tier},             {"attempt", r.attempt},
              {"input_tokens", r.input_tokens}, {"output_tokens", r.output_tokens},
              {"cache_write_tokens", r.cache_write_tokens}, {"cache_write_1h_tokens", t.cache_write_1h},
              {"cache_read_tokens", r.cache_read_tokens}, {"cost_usd", r.cost_usd},
              {"duration_ms", r.duration_ms}, {"steps", r.steps},
              {"outcome", r.outcome},       {"ts", r.ts}};
  if (auto w = base::append_file(path_, base::dump_json(end) + "\n"); !w) return std::unexpected(w.error());
  finished_ = true;
  std::error_code ec;
  fs::remove(marker_, ec);
  fs::remove(stop_, ec);
  if (idx != nullptr) {
    if (auto ins = idx->insert_run(r); !ins) return std::unexpected(ins.error());
  }
  return r;
}

std::vector<ActiveRun> active_runs(const fs::path& project_root) {
  std::vector<ActiveRun> out;
  std::error_code ec;
  auto dir = project_root / ".karkas" / "runs" / "active";
  std::vector<fs::path> stops;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    if (e.path().extension() == ".stop") stops.push_back(e.path());
    if (e.path().extension() != ".json") continue;
    auto text = base::read_file(e.path());
    if (!text) continue;
    try {
      auto j = json::parse(*text);
      // A marker whose owner process is gone is stale: the run was killed and its
      // destructor never removed the marker. Drop it so the GUI does not show a
      // phantom "agent working".
      int pid = j.value("pid", 0);
      if (pid > 0 && !base::pid_alive(pid)) {
        fs::remove(e.path(), ec);
        continue;
      }
      ActiveRun a{j.value("role", ""), j.value("block", ""), j.value("model", ""), j.value("ticket", ""),
                  j.value("ts", std::int64_t{0}), e.path().parent_path().parent_path() / j.value("journal", "")};
      a.pid = pid;
      auto stop = e.path();
      stop.replace_extension(".stop");
      a.stopping = fs::exists(stop, ec);
      out.push_back(std::move(a));
    } catch (const json::exception&) {
    }
  }
  // A stop request whose run has ended (or was killed) means nothing any more.
  for (const auto& s : stops) {
    auto marker = s;
    marker.replace_extension(".json");
    if (!fs::exists(marker, ec)) fs::remove(s, ec);
  }
  std::sort(out.begin(), out.end(), [](const ActiveRun& a, const ActiveRun& b) {
    return a.started != b.started ? a.started < b.started : a.journal < b.journal;
  });
  return out;
}

VoidResult request_stop(const fs::path& project_root, const fs::path& journal) {
  auto dir = project_root / ".karkas" / "runs" / "active";
  auto stem = journal.stem().string();
  std::error_code ec;
  if (stem.empty() || !fs::exists(dir / (stem + ".json"), ec)) return kk::fail("stop", "the run is not active: " + journal.filename().string());
  return base::write_file(dir / (stem + ".stop"), fmt::format("{}\n", base::unix_now()));
}

Result<std::int64_t> parse_since(std::string_view s) {
  s = base::trim(s);
  if (s.empty()) return 0;
  const auto digits = [](std::string_view x) { return x.find_first_not_of("0123456789") == std::string_view::npos; };
  if (s.size() == 10 && s[4] == '-' && s[7] == '-' && digits(s.substr(0, 4)) && digits(s.substr(5, 2)) && digits(s.substr(8))) {
    std::tm tm{};
    tm.tm_year = std::stoi(std::string(s.substr(0, 4))) - 1900;
    tm.tm_mon = std::stoi(std::string(s.substr(5, 2))) - 1;
    tm.tm_mday = std::stoi(std::string(s.substr(8, 2)));
    const auto at = base::utc_time(tm);
    const auto day = base::utc_tm(at);  // of the 31st of April it makes the 1st of May
    if (day.tm_year != tm.tm_year || day.tm_mon != tm.tm_mon || day.tm_mday != tm.tm_mday) return kk::fail("args", fmt::format("--since: there is no day {}", s));
    return static_cast<std::int64_t>(at);
  }
  std::int64_t at = 0;
  const auto r = std::from_chars(s.data(), s.data() + s.size(), at);
  if (r.ec != std::errc() || r.ptr != s.data() + s.size()) return kk::fail("args", fmt::format("--since expects YYYY-MM-DD or a unix time, got '{}'", s));
  return at;
}

Result<std::string> cost_report(const project::Config& cfg, const std::vector<analysis::RunRow>& runs,
                                    std::string_view by) {
  std::set<std::string> missing;
  for (const auto& r : runs) {
    if (!check_price(cfg, r.provider, r.model)) missing.insert(r.model);
  }
  if (!missing.empty()) {
    return kk::fail("price", fmt::format("no price in [prices] for: {} (karkas cost never counts a cloud model as free)",
                                         base::join({missing.begin(), missing.end()}, ", ")));
  }
  struct Agg {
    int runs = 0;
    std::int64_t in = 0, out = 0, cw = 0, cr = 0, ms = 0;
    double usd = 0;
    void add(const analysis::RunRow& r, double cost) {
      ++runs;
      in += r.input_tokens;
      out += r.output_tokens;
      cw += r.cache_write_tokens;
      cr += r.cache_read_tokens;
      ms += r.duration_ms;
      usd += cost;
    }
  };
  std::map<std::string, Agg> groups;
  Agg total;
  int session_runs = 0;
  int no_price = 0;
  std::set<std::string> no_price_models;
  for (const auto& r : runs) {
    std::string key;
    if (by == "block") key = r.block;
    else if (by == "role") key = r.role;
    else if (by == "model") key = r.model;
    else if (by == "ticket") key = r.ticket;
    else if (by.empty() || by == "total") key = "";
    else return kk::fail("args", fmt::format("--by expects block|role|model|ticket, got '{}'", by));
    if (key.empty() && !by.empty() && by != "total") key = "-";
    // Money from the current [prices], not the value stored when the run finished:
    // prices can be filled in later (16.2), and a report must reflect them. Cache writes with a 1-hour
    // TTL cost 2x the input price, not the 5-minute 1.25x (Claude Code writes 1-hour entries). A run
    // served by a session Karkas launched costs what that session reported (docs/adr/0031).
    double cost = 0;
    if (r.session_cost) ++session_runs;
    if (r.session_cost && r.cost_usd > 0) {
      cost = r.cost_usd;
    } else {
      const auto w1 = std::min(r.cache_write_1h_tokens, r.cache_write_tokens);
      auto c = cost_usd(cfg, r.provider, r.model,
                        Tokens{r.input_tokens, r.output_tokens, r.cache_write_tokens - w1, w1, r.cache_read_tokens});
      cost = c && *c > 0 ? *c : r.cost_usd;  // a model outside [prices]: its list price when the run ended (ADR 0090)
      analysis::RunRow now = r;
      now.cost_usd = cost;
      if (unpriced(now)) {
        ++no_price;
        no_price_models.insert(r.model);
      }
    }
    if (!key.empty()) groups[key].add(r, cost);
    total.add(r, cost);
  }
  auto share = [](const Agg& a) {
    double denom = static_cast<double>(a.in + a.cw + a.cr);
    return denom > 0 ? 100.0 * static_cast<double>(a.cr) / denom : 0.0;
  };
  auto row = [&](const std::string& k, const Agg& a) {
    return fmt::format("{:<24} {:>5} {:>10} {:>9} {:>11} {:>10} {:>6.1f}% {:>10.4f}\n", k, a.runs, a.in, a.out, a.cw,
                       a.cr, share(a), a.usd);
  };
  std::string out = fmt::format("{:<24} {:>5} {:>10} {:>9} {:>11} {:>10} {:>7} {:>10}\n", by.empty() ? "" : by, "runs",
                                "input", "output", "cache_write", "cache_read", "cached", "usd");
  for (const auto& [k, a] : groups) out += row(k, a);
  out += row("total", total);
  if (session_runs > 0) {
    out += fmt::format("{} of {} run(s) by what their sessions reported{}\n", session_runs, total.runs,
                       session_runs < total.runs ? "; the others estimated from their turns" : "");
  }
  if (no_price > 0) {
    out += fmt::format("{} of {} run(s) without a known price (a subscription or a local model): their tokens are counted, their money is "
                       "not. To count it, in karkas.toml:\n  [prices]   # USD per 1M tokens\n",
                       no_price, total.runs);
    for (const auto& m : no_price_models) out += fmt::format("  \"{}\" = {{ input = 0.0, output = 0.0, cache_read = 0.0 }}\n", m);
  }
  return out;
}

}  // namespace kk::models

namespace kk::models {

namespace {

bool ended_badly(const std::string& outcome) {
  static const std::set<std::string> bad = {"failed", "max_steps", "budget", "timeout", "error", "cancelled", "escalated"};
  return bad.contains(outcome);
}

struct Traffic {
  int turns = 0, whole = 0, seen = 0;
  std::int64_t shown = 0, whole_chars = 0, answers = 0;
};

Traffic read_traffic(const std::filesystem::path& file) {
  Traffic t;
  auto text = base::read_file(file);
  if (!text) return t;
  for (const auto& line : base::split(*text, '\n')) {
    auto j = nlohmann::json::parse(line, nullptr, false);
    if (!j.is_object()) continue;
    if (j.contains("shown")) {
      ++t.turns;
      auto n = j.value("shown", std::int64_t{0});
      t.shown += n;
      if (j.value("whole", false)) {
        ++t.whole;
        t.whole_chars += n;
      }
      if (j.value("seen", false)) ++t.seen;
    }
    if (j.contains("answer")) t.answers += j.value("answer", std::int64_t{0});
  }
  return t;
}

}  // namespace

std::string stats_report(const std::vector<analysis::RunRow>& runs, const std::string& ticket, const std::filesystem::path& project_root) {
  std::string out;
  if (ticket.empty()) {
    struct Acc {
      int runs = 0, ok = 0, steps = 0, escalated = 0;
      double usd = 0;
    };
    std::map<std::pair<std::string, std::string>, Acc> by;
    for (const auto& r : runs) {
      auto& a = by[{r.role, r.tier}];
      ++a.runs;
      a.ok += ended_badly(r.outcome) ? 0 : 1;
      a.steps += r.steps;
      a.usd += r.cost_usd;
      a.escalated += r.attempt > 1 ? 1 : 0;
    }
    out += fmt::format("{:<20} {:<16} {:>5} {:>9} {:>6} {:>9} {:>9}\n", "role", "tier", "runs", "ended ok", "steps", "usd", "retries");
    for (const auto& [k, a] : by) {
      out += fmt::format("{:<20} {:<16} {:>5} {:>8}% {:>6.1f} {:>9.4f} {:>9}\n", k.first, k.second, a.runs,
                         a.runs == 0 ? 0 : 100 * a.ok / a.runs, a.runs == 0 ? 0.0 : static_cast<double>(a.steps) / a.runs, a.usd,
                         a.escalated);
    }
    return out;
  }
  int n = 0, steps = 0;
  double usd = 0;
  Traffic total;
  std::map<std::string, int> by_role;
  for (const auto& r : runs) {
    if (r.ticket != ticket) continue;
    ++n;
    steps += r.steps;
    usd += r.cost_usd;
    ++by_role[r.role];
    auto stem = r.journal;
    if (auto slash = stem.find_last_of('/'); slash != std::string::npos) stem = stem.substr(slash + 1);
    if (stem.ends_with(".jsonl")) stem.resize(stem.size() - 6);
    auto t = read_traffic(project_root / ".karkas" / "mcp" / "traffic" / (stem + ".jsonl"));
    total.turns += t.turns;
    total.whole += t.whole;
    total.seen += t.seen;
    total.shown += t.shown;
    total.whole_chars += t.whole_chars;
    total.answers += t.answers;
    out += fmt::format("{:<14} {:<16} {:<14} steps={:<3} {:<22} usd={:.4f}{}\n", r.role, r.block.empty() ? "root" : r.block, r.tier, r.steps,
                       r.outcome, r.cost_usd,
                       t.turns > 0 ? fmt::format("  turns={} whole={} chars={}", t.turns, t.whole, t.shown) : std::string());
  }
  if (n == 0) return "no runs of " + ticket + "\n";
  std::vector<std::string> roles;
  for (const auto& [role, c] : by_role) roles.push_back(fmt::format("{} {}", c, role));
  out += fmt::format("total: {} runs ({}), {} steps, usd={:.4f}\n", n, base::join(roles, ", "), steps, usd);
  if (total.turns > 0) {
    out += fmt::format("mcp traffic: {} turns, {} of them whole ({} shorter by seen), {} chars shown ({}% in whole turns), {} chars "
                       "answered\n",
                       total.turns, total.whole, total.seen, total.shown, total.shown == 0 ? 0 : 100 * total.whole_chars / total.shown,
                       total.answers);
  }
  return out;
}

}  // namespace kk::models
