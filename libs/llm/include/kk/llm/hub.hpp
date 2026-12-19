#pragma once
// Karkas Hub client (docs/adr/0062): login by device code, the account, and the Karkas AI provider that
// sends the turns of schema roles to the Hub. The protocol is docs/hub-protocol.md; the Hub itself is a
// separate, closed service. The token never lives in a project: ~/.config/karkas/credentials.json (0600) or
// the variable KARKAS_TOKEN.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "kk/core/error.hpp"
#include "kk/llm/http.hpp"
#include "kk/llm/provider.hpp"
#include "kk/llm/types.hpp"

namespace kk::llm {

inline constexpr int kHubProtocol = 1;

struct HubCredentials {
  std::string hub;  // the Hub the token belongs to
  std::string access_token, refresh_token;
  std::int64_t expires_at = 0;  // unix seconds, 0 = unknown
  std::string user;
};

std::filesystem::path credentials_path();  // <config home>/karkas/credentials.json
kk::Result<HubCredentials> load_credentials(const std::filesystem::path& path = credentials_path());
// Written with permissions 0600 (owner only).
kk::VoidResult save_credentials(const HubCredentials& c, const std::filesystem::path& path = credentials_path());
kk::VoidResult delete_credentials(const std::filesystem::path& path = credentials_path());
// The token to send: KARKAS_TOKEN when set, else the saved one; "" when neither.
std::string hub_token(const std::filesystem::path& path = credentials_path());

struct DeviceCode {
  std::string device_code, user_code, verify_url;
  int interval_s = 5;
  int expires_s = 600;
};
// OAuth device authorization (RFC 8628): the user confirms `user_code` at `verify_url` in a browser.
kk::Result<DeviceCode> start_device_login(IHttpTransport& http, std::string_view hub, std::string_view device_name);
// The credentials once the user confirmed; nullopt while it is still pending; an error when refused or expired.
kk::Result<std::optional<HubCredentials>> poll_device_login(IHttpTransport& http, std::string_view hub, std::string_view device_code);
kk::VoidResult logout(IHttpTransport& http, std::string_view hub, std::string_view token);
// A new access token for a refresh token (the old pair stops working).
kk::Result<HubCredentials> refresh_login(IHttpTransport& http, std::string_view hub, std::string_view refresh_token);

// A call of the Hub's API with the login (team projects, docs/adr/0066): the body of a 2xx answer, or an
// error that says what to do. method: GET, POST, PUT or DELETE; body_json "" sends no body.
kk::Result<std::string> hub_api(IHttpTransport& http, std::string_view hub, std::string_view method, std::string_view path,
                                const std::string& body_json, std::string_view token);

// The answer of `karkas hub git-credential get` (git's credential helper protocol): the login's token as the
// password when the request names the Hub's host, "" otherwise (git then asks the next helper).
std::string git_credential_answer(std::string_view request, std::string_view hub, std::string_view token);

// Karkas AI is not open to everyone yet (docs/adr/0062): without a Hub address it is "not available yet",
// and the schema roles stay with the user's own AI. A test Hub: karkas login --hub <url>.
inline constexpr const char* kKarkasAiUnavailable =
    "Karkas AI is not available yet: give the schema roles to your own AI (Project -> Who works where); a test Hub: karkas login --hub <url>";

struct HubAccount {
  std::string user, plan, status;  // status: active | trial | inactive | ...
  std::string usage_today;         // as the Hub words it
};
kk::Result<HubAccount> fetch_account(IHttpTransport& http, std::string_view hub, std::string_view token);

struct HubOptions {
  std::string hub;
  std::string token;
  std::string client = "karkas";  // X-Karkas-Client
  int timeout_s = 300;
  RetryPolicy retry;
  // The saved login: on 401 its refresh token gets a new access token once (empty: no refresh, e.g. KARKAS_TOKEN).
  std::filesystem::path credentials;
};

// The turns of a schema role answered by Karkas AI (POST <hub>/v1/ai/turn): the agent loop and its tools stay
// here, the Hub answers like a model API. 429 (fair use) and 5xx are retried with retry-after. Blocks the client
// does not know (thinking) come back as opaque blocks and go to the Hub again verbatim. A long turn's answer may
// start with spaces (keep-alive); an error after them is a 200 whose body names the real status.
class HubProvider final : public IProvider {
 public:
  HubProvider(IHttpTransport& http, HubOptions opts);
  kk::Result<Response> send(const Request& req) override;
  kk::Result<std::int64_t> count_tokens(const Request& req) override;  // local estimate
  [[nodiscard]] std::string name() const override { return "karkas_ai"; }

  static std::string request_json(const Request& req);
  static kk::Result<Response> parse_response(const std::string& body);
  // The error text of an answer that is not 200 ("" for 200).
  static std::string error_text(int status, const std::string& body);

 private:
  IHttpTransport& http_;
  HubOptions opts_;
};

// The same for who needs no more than a provider.
std::unique_ptr<IProvider> karkas_ai(IHttpTransport& http, HubOptions opts);

}  // namespace kk::llm
