#include "kk/shop/account.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <nlohmann/json.hpp>
#include <system_error>
#include <utility>

#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"

namespace kk::shop {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

// A key goes over an encrypted way only, or stays on this computer.
bool is_safe(std::string_view address) {
  if (address.starts_with("https://")) return address.size() > 8;
  for (const std::string_view here : {"http://localhost", "http://127.0.0.1"}) {
    if (address.starts_with(here) && (address.size() == here.size() || address[here.size()] == ':' || address[here.size()] == '/')) return true;
  }
  return false;
}

std::string at(std::string address, std::string_view path) {
  while (address.ends_with('/')) address.pop_back();
  return address + std::string(path);
}

// The body of a good answer, or what the library says against it.
Result<json> asked(const Call& call, const Account& a, std::string_view path, const std::string& body = {}) {
  if (!is_safe(a.address)) return fail("account", fmt::format("{} is no safe address of a library: https://…", a.address));
  const auto r = call(at(a.address, path), body, a.key);
  if (!r) return std::unexpected(r.error());
  auto j = json::parse(r->body, nullptr, false);
  if (r->status >= 200 && r->status < 300) return j;
  const auto why = base::json_str(j, "error");
  if (r->status == 401) return fail("signed_out", "the library does not know this sign-in any more: sign in again");
  const auto code = base::json_str(j, "code");
  return fail(code.empty() ? "account" : code, why.empty() ? fmt::format("the library answers with {}", r->status) : why);
}

VoidResult done(const Result<json>& r) {
  if (!r) return std::unexpected(r.error());
  return {};
}

int number_of(const json& j, const char* key, int otherwise) {
  const auto at = j.is_object() ? j.find(key) : j.end();
  return at != j.end() && at->is_number_integer() ? at->get<int>() : otherwise;
}

Sent sent_of(const json& j) {
  return {.id = number_of(j, "id", 0), .name = base::json_str(j, "name"), .version = number_of(j, "version", 0), .status = base::json_str(j, "status"), .remark = base::json_str(j, "remark")};
}

std::vector<Sent> all_of(const json& list) {
  std::vector<Sent> out;
  if (!list.is_array()) return out;
  for (const auto& j : list) {
    if (j.is_object()) out.push_back(sent_of(j));
  }
  return out;
}

}  // namespace

fs::path account_file() { return base::config_home() / "karkas" / "library-account.json"; }

std::optional<Account> load_account(const fs::path& file) {
  const auto text = base::read_file(file);
  if (!text) return std::nullopt;
  const auto j = json::parse(*text, nullptr, false);
  if (!j.is_object()) return std::nullopt;
  Account a{.address = base::json_str(j, "address"), .key = base::json_str(j, "key"), .account = base::json_str(j, "account"),
            .login = base::json_str(j, "login"), .author = base::json_str(j, "author"), .moderator = j.contains("moderator") && j["moderator"] == true};
  if (a.key.empty() || a.address.empty()) return std::nullopt;
  return a;
}

VoidResult save_account(const Account& a, const fs::path& file) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  // Closed to others before the key is in it, and in its place in one step.
  auto fresh = file;
  fresh += ".new";
  fs::remove(fresh, ec);
  if (!base::create_exclusive(fresh)) return fail("account", fmt::format("{} cannot be written", fresh.string()));
  fs::permissions(fresh, fs::perms::owner_read | fs::perms::owner_write, ec);
  if (ec) return fail("account", fmt::format("{} cannot be closed to others: {}", fresh.string(), ec.message()));
  const json j = {{"address", a.address}, {"key", a.key}, {"account", a.account}, {"login", a.login}, {"author", a.author}, {"moderator", a.moderator}};
  if (const auto w = base::append_file(fresh, base::dump_json(j, 1) + "\n"); !w) return w;
  fs::rename(fresh, file, ec);
  if (ec) return fail("account", fmt::format("{}: {}", file.string(), ec.message()));
  return {};
}

VoidResult forget_account(const fs::path& file) {
  std::error_code ec;
  fs::remove(file, ec);
  if (ec) return fail("account", fmt::format("{}: {}", file.string(), ec.message()));
  return {};
}

Result<Question> ask_to_sign_in(const Call& call, const std::string& address, std::string_view computer) {
  const auto r = asked(call, {.address = address}, "/api/device/begin", json{{"name", computer}}.dump(-1, ' ', false, json::error_handler_t::replace));
  if (!r) return std::unexpected(r.error());
  if (!r->is_object()) return fail("account", "this address is no library one can sign in to");
  Question q{.code = base::json_str(*r, "code"), .shown = base::json_str(*r, "shown"), .page = base::json_str(*r, "address")};
  // The page that is opened is of this library, whatever the answer says.
  const bool plain = std::ranges::all_of(q.shown, [](char c) { return (c >= 'A' && c <= 'Z') || c == '-'; });
  if (q.code.empty() || q.shown.empty() || !plain) return fail("account", "this address is no library one can sign in to");
  q.page = at(address, "/device?code=" + q.shown);
  q.seconds = std::clamp(number_of(*r, "seconds", q.seconds), 30, 1800);
  q.every = std::clamp(number_of(*r, "every", q.every), 1, 30);
  return q;
}

Result<Account> sign_in(const Call& call, const Question& q, const std::string& address, const std::function<bool(int seconds)>& waits) {
  Account a{.address = address};
  const auto body = json{{"code", q.code}}.dump();
  int misses = 0;
  for (int gone = 0; gone < q.seconds; gone += q.every) {
    if (!waits(q.every)) return fail("cancelled", "nobody is signed in");
    const auto r = asked(call, a, "/api/device/key", body);
    if (!r) {
      if (r.error().code == "device") return fail("account", "the page said no, or the time is over: nobody is signed in");
      if (++misses > 5) return std::unexpected(r.error());  // the network may be away for a moment
      continue;
    }
    misses = 0;
    a.key = r->is_object() ? base::json_str(*r, "key") : "";
    if (!a.key.empty()) return who_is(call, a);
  }
  return fail("account", "nobody said yes on the page: nobody is signed in");
}

Result<Account> who_is(const Call& call, const Account& a) {
  const auto r = asked(call, a, "/api/me");
  if (!r) return std::unexpected(r.error());
  const auto user = r->is_object() && r->contains("user") ? (*r)["user"] : json();
  if (!user.is_object()) return fail("signed_out", "the library does not know this sign-in any more: sign in again");
  auto out = a;
  out.account = base::json_str(user, "account");
  out.login = base::json_str(user, "login");
  out.author = base::json_str(user, "author");
  out.moderator = user.contains("moderator") && user["moderator"] == true;
  return out;
}

VoidResult sign_out(const Call& call, const Account& a, bool everywhere) { return done(asked(call, a, "/auth/logout", json{{"everywhere", everywhere}}.dump())); }

VoidResult delete_account(const Call& call, const Account& a, const std::string& name) {
  if (name != a.called()) return fail("forget", fmt::format("write {} to delete the account", a.called()));
  // The library asks for the name of the author, or for the account where there is none.
  return done(asked(call, a, "/api/account/delete", json{{"name", a.author.empty() ? a.account : a.author}}.dump()));
}

VoidResult choose_author(const Call& call, const Account& a, const std::string& name) {
  return done(asked(call, a, "/api/author", json{{"author", name}}.dump(-1, ' ', false, json::error_handler_t::replace)));
}

Result<Sent> hand_in(const Call& call, const Account& a, const std::string& text) {
  const auto r = asked(call, a, "/api/submissions", text);
  if (!r) return std::unexpected(r.error());
  if (!r->is_object()) return fail("account", "the library did not say whether it has the block");
  auto s = sent_of(*r);
  s.status = "waiting";
  return s;
}

Result<std::vector<Sent>> sent(const Call& call, const Account& a) {
  const auto r = asked(call, a, "/api/submissions");
  if (!r) return std::unexpected(r.error());
  return all_of(*r);
}

VoidResult take_back(const Call& call, const Account& a, int id) { return done(asked(call, a, fmt::format("/api/submissions/{}/take-back", id), "{}")); }

std::string to_json(const Account& a, const std::vector<Sent>& sent) {
  json list = json::array();
  for (const auto& s : sent) list.push_back({{"id", s.id}, {"name", s.name}, {"version", s.version}, {"status", s.status}, {"remark", s.remark}});
  return json{{"account", a.account}, {"login", a.login}, {"author", a.author}, {"moderator", a.moderator}, {"sent", list}}.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::vector<Sent> sent_from(std::string_view text) {
  const auto j = json::parse(text, nullptr, false);
  return j.is_object() && j.contains("sent") ? all_of(j["sent"]) : std::vector<Sent>{};
}

}  // namespace kk::shop
