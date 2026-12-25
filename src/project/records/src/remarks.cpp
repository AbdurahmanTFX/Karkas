// Remarks and requests (docs/adr/0064).
#include "kk/project/remarks.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>
#include <regex>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/ksl.hpp"
#include "kk/project/model.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::project {

namespace fs = std::filesystem;

namespace {

bool one_line(std::string_view s) { return !base::trim(s).empty() && s.find('\n') == std::string_view::npos; }

bool is_date(std::string_view s) {
  static const std::regex re(R"(\d{4}-\d{2}-\d{2})");
  return std::regex_match(s.begin(), s.end(), re);
}

std::string record_id(char kind, int n) { return fmt::format("{}-{:04d}", kind, n); }

// The next free number of R-NNNN.ksl / Q-NNNN.ksl files in dir.
int next_number(const fs::path& dir, char kind) {
  int best = 0;
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return 1;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    const auto name = e.path().stem().string();
    if (name.size() < 3 || name[0] != kind || name[1] != '-') continue;
    int n = 0;
    if (std::from_chars(name.data() + 2, name.data() + name.size(), n).ec == std::errc()) best = std::max(best, n);
  }
  return best + 1;
}

// A thread line: re <date> <who>: <text>.
Result<ThreadLine> parse_thread_line(const Line& l, std::string_view file) {
  SourceLoc at{std::string(file), l.line, l.col};
  if (l.directive != "re") return fail("E12", fmt::format("a thread line starts with 're', not '{}'", l.directive), at);
  auto v = free_text(l, file);
  if (!v) return fail("E12", v.error().message, at);
  ThreadLine t;
  const auto sp = v->find(' ');
  t.date = v->substr(0, sp);
  if (!is_date(t.date) || sp == std::string::npos) return fail("E12", "a thread line is: re YYYY-MM-DD who: text", at);
  auto rest = v->substr(sp + 1);
  const auto colon = rest.find(':');
  if (colon == std::string::npos) return fail("E12", "a thread line is: re YYYY-MM-DD who: text", at);
  t.who = base::trim(rest.substr(0, colon));
  t.text = base::trim(rest.substr(colon + 1));
  return t;
}

std::string write_thread(const std::vector<ThreadLine>& thread) {
  if (thread.empty()) return {};
  std::string out = "--- thread\n";
  for (const auto& t : thread) out += format_line("re", format_free_text(fmt::format("{} {}: {}", t.date, t.who, t.text))) + "\n";
  return out;
}

Result<Record> single_record(std::string_view text, std::string_view file, std::string_view kind) {
  auto recs = parse_records(text, file);
  if (!recs) return fail("E12", recs.error().message, recs.error().loc);
  if (recs->size() != 1 || (*recs)[0].kind != kind) {
    return fail("E12", fmt::format("the file holds one @{} record", kind), SourceLoc{std::string(file), 1, 1});
  }
  return (*recs)[0];
}

fs::path record_file(const fs::path& dir, std::string_view id) { return dir / (std::string(id) + ".ksl"); }

}  // namespace

fs::path remarks_dir(const fs::path& root) { return root / ".karkas" / "remarks"; }
fs::path requests_dir(const fs::path& root) { return root / ".karkas" / "requests"; }

// --- remarks -----------------------------------------------------------------------------------------

Result<Remark> parse_remark(std::string_view text, std::string_view file) {
  auto rec = single_record(text, file, "remark");
  if (!rec) return std::unexpected(rec.error());
  Remark r;
  r.id = rec->id;
  for (const auto& l : rec->lines) {
    SourceLoc at{std::string(file), l.line, l.col};
    auto v = free_text(l, file);
    if (!v) return fail("E12", v.error().message, at);
    if (l.directive == "block") {
      r.block = *v;
    } else if (l.directive == "at") {
      r.at = *v;
    } else if (l.directive == "by") {
      r.by = *v;
    } else if (l.directive == "created") {
      r.created = *v;
    } else if (l.directive == "status") {
      if (*v != "open" && *v != "resolved" && *v != "dismissed") return fail("E12", "status is open, resolved or dismissed", at);
      r.status = *v;
    } else if (l.directive == "text") {
      r.text = *v;
    } else {
      return fail("E12", fmt::format("unknown remark directive '{}' (block, at, by, created, status, text)", l.directive), at);
    }
  }
  for (const auto& s : rec->sections) {
    if (s.name != "thread") return fail("E12", fmt::format("a remark has a thread section, not '{}'", s.name), SourceLoc{std::string(file), s.line, 1});
    for (const auto& l : s.lines) {
      auto t = parse_thread_line(l, file);
      if (!t) return std::unexpected(t.error());
      r.thread.push_back(std::move(*t));
    }
  }
  if (r.block.empty() || base::trim(r.text).empty()) return fail("E12", fmt::format("remark {} needs a block and a text", r.id), SourceLoc{std::string(file), rec->line, 1});
  return r;
}

std::string write_remark(const Remark& r) {
  std::string out = "@remark " + r.id + "\n";
  out += format_line("block", r.block) + "\n";
  if (!r.at.empty()) out += format_line("at", format_free_text(r.at)) + "\n";
  out += format_line("by", format_free_text(r.by)) + "\n";
  if (!r.created.empty()) out += format_line("created", r.created) + "\n";
  out += format_line("status", r.status) + "\n";
  out += format_line("text", format_free_text(r.text)) + "\n";
  return out + write_thread(r.thread);
}

Result<std::vector<Remark>> load_remarks(const fs::path& root) {
  std::vector<Remark> out;
  std::error_code ec;
  const auto dir = remarks_dir(root);
  if (!fs::is_directory(dir, ec)) return out;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    if (e.path().extension() != ".ksl") continue;
    auto text = base::read_file(e.path());
    if (!text) return std::unexpected(text.error());
    auto r = parse_remark(*text, base::rel_str(root, e.path()));
    if (!r) return std::unexpected(r.error());
    out.push_back(std::move(*r));
  }
  std::sort(out.begin(), out.end(), [](const Remark& a, const Remark& b) { return a.id < b.id; });
  return out;
}

Result<Remark> load_remark(const fs::path& root, std::string_view id) {
  const auto path = record_file(remarks_dir(root), id);
  auto text = base::read_file(path);
  if (!text) return fail("remark", fmt::format("no remark {}", id));
  return parse_remark(*text, base::rel_str(root, path));
}

VoidResult save_remark(const fs::path& root, const Remark& r) {
  std::error_code ec;
  fs::create_directories(remarks_dir(root), ec);
  return base::write_file(record_file(remarks_dir(root), r.id), write_remark(r));
}

Result<Remark> add_remark(const fs::path& root, Remark r) {
  if (!one_line(r.text)) return fail("remark", "a remark is one line of text");
  if (base::trim(r.block).empty()) return fail("remark", "a remark names its block");
  r.id = record_id('R', next_number(remarks_dir(root), 'R'));
  if (r.created.empty()) r.created = today_date();
  if (base::trim(r.by).empty()) r.by = "me";
  r.status = "open";
  r.thread.clear();
  if (auto w = save_remark(root, r); !w) return std::unexpected(w.error());
  return r;
}

VoidResult reply_remark(const fs::path& root, std::string_view id, std::string_view who, std::string_view text, std::string_view status) {
  auto r = load_remark(root, id);
  if (!r) return std::unexpected(r.error());
  if (!base::trim(text).empty()) {
    if (text.find('\n') != std::string_view::npos) return fail("remark", "a reply is one line");
    r->thread.push_back({today_date(), base::trim(who).empty() ? "me" : std::string(who), std::string(base::trim(text))});
  }
  if (!status.empty()) {
    if (status != "open" && status != "resolved" && status != "dismissed") return fail("remark", "status is open, resolved or dismissed");
    r->status = std::string(status);
  }
  return save_remark(root, *r);
}

Result<std::string> remark_to_pin(const fs::path& root, const Schema& schema, std::string_view id, std::string_view who) {
  auto r = load_remark(root, id);
  if (!r) return std::unexpected(r.error());
  PinEntry p;
  p.text = r->text;
  p.by = base::trim(who).empty() ? r->by : std::string(who);
  const std::string block = r->block == "root" ? std::string() : r->block;
  auto pin = add_pin(schema, block, p);
  if (!pin) return std::unexpected(pin.error());
  auto ref = pin_ref(block, pin->n);
  if (auto w = reply_remark(root, id, who, "pinned as " + ref, "resolved"); !w) return std::unexpected(w.error());
  return ref;
}

Result<std::string> remark_to_ticket(const fs::path& root, std::string_view id, std::string_view who, bool bug) {
  auto r = load_remark(root, id);
  if (!r) return std::unexpected(r.error());
  std::vector<std::string> facts{fmt::format("remark {} by {}{}", r->id, r->by, r->at.empty() ? std::string() : " at " + r->at)};
  TicketStore store(root);
  auto t = store.create(bug ? TicketKind::Bug : TicketKind::Feature, "human", r->text, facts, r->block == "root" ? std::string_view() : std::string_view(r->block));
  if (!t) return std::unexpected(t.error());
  if (auto w = reply_remark(root, id, who, "ticket " + t->id, "resolved"); !w) return std::unexpected(w.error());
  return t->id;
}

// --- requests ----------------------------------------------------------------------------------------

Result<BlockRequest> parse_request(std::string_view text, std::string_view file) {
  auto rec = single_record(text, file, "request");
  if (!rec) return std::unexpected(rec.error());
  BlockRequest q;
  q.id = rec->id;
  for (const auto& l : rec->lines) {
    SourceLoc at{std::string(file), l.line, l.col};
    auto v = free_text(l, file);
    if (!v) return fail("E12", v.error().message, at);
    if (l.directive == "from") {
      q.from = *v;
    } else if (l.directive == "to") {
      q.to = *v;
    } else if (l.directive == "by") {
      q.by = *v;
    } else if (l.directive == "created") {
      q.created = *v;
    } else if (l.directive == "kind") {
      if (*v != "behaviour" && *v != "contract" && *v != "question") return fail("E12", "kind is behaviour, contract or question", at);
      q.kind = *v;
    } else if (l.directive == "status") {
      if (*v != "pending" && *v != "accepted" && *v != "rejected" && *v != "done") return fail("E12", "status is pending, accepted, rejected or done", at);
      q.status = *v;
    } else if (l.directive == "text") {
      q.text = *v;
    } else {
      return fail("E12", fmt::format("unknown request directive '{}' (from, to, by, created, kind, status, text)", l.directive), at);
    }
  }
  for (const auto& s : rec->sections) {
    if (s.name == "sketch") {
      for (const auto& l : s.lines) q.sketch.push_back(l.text.empty() ? l.directive : l.directive + " " + l.text);
    } else if (s.name == "thread") {
      for (const auto& l : s.lines) {
        auto t = parse_thread_line(l, file);
        if (!t) return std::unexpected(t.error());
        q.thread.push_back(std::move(*t));
      }
    } else if (s.name == "result") {
      for (const auto& l : s.lines) {
        if (l.directive == "ticket") q.ticket = base::trim(l.text);
        if (l.directive == "change") q.change = base::trim(l.text);
      }
    } else {
      return fail("E12", fmt::format("unknown request section '{}' (sketch, thread, result)", s.name), SourceLoc{std::string(file), s.line, 1});
    }
  }
  if (q.from.empty() || q.to.empty() || base::trim(q.text).empty()) {
    return fail("E12", fmt::format("request {} needs from, to and a text", q.id), SourceLoc{std::string(file), rec->line, 1});
  }
  return q;
}

std::string write_request(const BlockRequest& q) {
  std::string out = "@request " + q.id + "\n";
  out += format_line("from", q.from) + "\n";
  out += format_line("to", q.to) + "\n";
  out += format_line("by", format_free_text(q.by)) + "\n";
  if (!q.created.empty()) out += format_line("created", q.created) + "\n";
  out += format_line("kind", q.kind) + "\n";
  out += format_line("status", q.status) + "\n";
  out += format_line("text", format_free_text(q.text)) + "\n";
  if (!q.sketch.empty()) {
    out += "--- sketch\n";
    for (const auto& l : q.sketch) out += l + "\n";
  }
  out += write_thread(q.thread);
  if (!q.ticket.empty() || !q.change.empty()) {
    out += "--- result\n";
    if (!q.ticket.empty()) out += format_line("ticket", q.ticket) + "\n";
    if (!q.change.empty()) out += format_line("change", q.change) + "\n";
  }
  return out;
}

Result<std::vector<BlockRequest>> load_requests(const fs::path& root) {
  std::vector<BlockRequest> out;
  std::error_code ec;
  const auto dir = requests_dir(root);
  if (!fs::is_directory(dir, ec)) return out;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    if (e.path().extension() != ".ksl") continue;
    auto text = base::read_file(e.path());
    if (!text) return std::unexpected(text.error());
    auto q = parse_request(*text, base::rel_str(root, e.path()));
    if (!q) return std::unexpected(q.error());
    out.push_back(std::move(*q));
  }
  std::sort(out.begin(), out.end(), [](const BlockRequest& a, const BlockRequest& b) { return a.id < b.id; });
  return out;
}

Result<BlockRequest> load_request(const fs::path& root, std::string_view id) {
  const auto path = record_file(requests_dir(root), id);
  auto text = base::read_file(path);
  if (!text) return fail("request", fmt::format("no request {}", id));
  return parse_request(*text, base::rel_str(root, path));
}

VoidResult save_request(const fs::path& root, const BlockRequest& q) {
  std::error_code ec;
  fs::create_directories(requests_dir(root), ec);
  return base::write_file(record_file(requests_dir(root), q.id), write_request(q));
}

Result<BlockRequest> add_request(const fs::path& root, BlockRequest q) {
  if (!one_line(q.text)) return fail("request", "a request is one line of text");
  if (base::trim(q.from).empty() || base::trim(q.to).empty()) return fail("request", "a request names the block it comes from and the block it goes to");
  if (q.from == q.to) return fail("request", "a block does not send a request to itself");
  if (q.kind != "behaviour" && q.kind != "contract" && q.kind != "question") return fail("request", "kind is behaviour, contract or question");
  if (q.kind == "contract" && q.sketch.empty()) return fail("request", "a contract request carries a sketch of the wanted interface (--sketch)");
  for (const auto& l : q.sketch) {
    if (l.empty() || (l[0] != '+' && l[0] != '-' && l[0] != '~')) return fail("request", "a sketch line starts with +, - or ~: " + l);
  }
  q.id = record_id('Q', next_number(requests_dir(root), 'Q'));
  if (q.created.empty()) q.created = today_date();
  if (base::trim(q.by).empty()) q.by = "me";
  q.status = "pending";
  q.thread.clear();
  q.ticket.clear();
  q.change.clear();
  if (auto w = save_request(root, q); !w) return std::unexpected(w.error());
  return q;
}

VoidResult reply_request(const fs::path& root, std::string_view id, std::string_view who, std::string_view text, std::string_view status) {
  auto q = load_request(root, id);
  if (!q) return std::unexpected(q.error());
  if (!base::trim(text).empty()) {
    if (text.find('\n') != std::string_view::npos) return fail("request", "a reply is one line");
    q->thread.push_back({today_date(), base::trim(who).empty() ? "me" : std::string(who), std::string(base::trim(text))});
  }
  if (!status.empty()) {
    if (status != "pending" && status != "accepted" && status != "rejected" && status != "done") {
      return fail("request", "status is pending, accepted, rejected or done");
    }
    q->status = std::string(status);
  }
  return save_request(root, *q);
}

// --- counts and checks ---------------------------------------------------------------------------------

std::map<std::string, int> open_remarks_by_block(const std::vector<Remark>& remarks) {
  std::map<std::string, int> out;
  for (const auto& r : remarks) {
    if (r.status == "open") ++out[r.block];
  }
  return out;
}

std::map<std::string, int> pending_requests_by_block(const std::vector<BlockRequest>& requests) {
  std::map<std::string, int> out;
  for (const auto& q : requests) {
    if (q.status == "pending") ++out[q.to];
  }
  return out;
}

std::vector<Issue> check_remarks(const fs::path& root, const Schema& schema) {
  std::vector<Issue> out;
  auto known = [&](const std::string& b) { return b == "root" || schema.find(b) != nullptr; };
  for (const auto& [dir, kind] : {std::pair{remarks_dir(root), 'R'}, std::pair{requests_dir(root), 'Q'}}) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) continue;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
      if (e.path().extension() != ".ksl") continue;
      const auto rel = base::rel_str(root, e.path());
      auto text = base::read_file(e.path());
      if (!text) continue;
      SourceLoc loc{rel, 1, 1};
      if (kind == 'R') {
        auto r = parse_remark(*text, rel);
        if (!r) {
          out.push_back(Issue{"E12", 'E', "", r.error().message, r.error().loc.file.empty() ? loc : r.error().loc});
        } else if (!known(r->block)) {
          out.push_back(Issue{"W12", 'W', r->block, fmt::format("remark {} is on a block the schema does not have: {}", r->id, r->block), loc});
        }
      } else {
        auto q = parse_request(*text, rel);
        if (!q) {
          out.push_back(Issue{"E12", 'E', "", q.error().message, q.error().loc.file.empty() ? loc : q.error().loc});
        } else {
          for (const auto& b : {q->from, q->to}) {
            if (!known(b)) out.push_back(Issue{"W12", 'W', b, fmt::format("request {} names a block the schema does not have: {}", q->id, b), loc});
          }
        }
      }
    }
  }
  return out;
}

}  // namespace kk::project
