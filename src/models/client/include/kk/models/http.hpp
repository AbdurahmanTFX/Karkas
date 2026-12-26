#pragma once
// HTTP transport and record/replay (16.4). Providers talk to an IHttpTransport, so
// tests replay recorded exchanges without network or money.
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::models {

struct HttpRequest {
  std::string method;  // "" = POST for post(), GET for get(); "PUT", "DELETE", ... with post() (Karkas Hub API)
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  int timeout_s = 300;
  int timeout_ms = 0;  // when > 0, overrides timeout_s and connect timeout (for fast local probes)
  std::size_t max_response_bytes = 32ull * 1024 * 1024;  // 32 MiB cap against OOM
};

struct HttpResponse {
  int status = 0;
  std::map<std::string, std::string> headers;  // lower-case names
  std::string body;
};

class IHttpTransport {
 public:
  virtual ~IHttpTransport() = default;
  // Returns an error only for transport failures (DNS, TLS, timeout); HTTP error
  // statuses come back as responses.
  virtual Result<HttpResponse> post(const HttpRequest& req) = 0;
  // GET request (local server discovery, model listing). Default returns unsupported so
  // mock/replay transports that only implement post() keep working.
  virtual Result<HttpResponse> get(const HttpRequest& /*req*/) {
    return kk::fail("http", "GET not supported by this transport");
  }
};

// libcurl with a bounded pool of keep-alive handles owned by the transport (9.8).
class CurlTransport final : public IHttpTransport {
 public:
  CurlTransport();
  ~CurlTransport() override;
  CurlTransport(const CurlTransport&) = delete;
  CurlTransport& operator=(const CurlTransport&) = delete;
  Result<HttpResponse> post(const HttpRequest& req) override;
  Result<HttpResponse> get(const HttpRequest& req) override;
  static bool append_body_chunk(std::string& dst, std::string_view chunk, std::size_t max_bytes);

 private:
  Result<HttpResponse> perform(const HttpRequest& req, bool is_post);
  std::mutex mu_;
  std::vector<void*> idle_;
};

// Appends every exchange to a JSONL cassette. Secret headers (x-api-key,
// authorization) are never written.
class RecordingTransport final : public IHttpTransport {
 public:
  RecordingTransport(IHttpTransport& inner, std::filesystem::path cassette);
  Result<HttpResponse> post(const HttpRequest& req) override;
  Result<HttpResponse> get(const HttpRequest& req) override;

 private:
  IHttpTransport& inner_;
  std::filesystem::path cassette_;
  std::mutex mu_;
};

// Plays a cassette back in order. With `strict`, each request body must equal the
// recorded one (ignoring JSON key order and whitespace).
class ReplayTransport final : public IHttpTransport {
 public:
  explicit ReplayTransport(std::filesystem::path cassette, bool strict = false);
  Result<HttpResponse> post(const HttpRequest& req) override;
  Result<HttpResponse> get(const HttpRequest& req) override;
  [[nodiscard]] std::size_t remaining() const;
  [[nodiscard]] const std::vector<std::string>& requests() const { return seen_; }  // bodies sent

 private:
  struct Entry {
    std::string url, body;
    HttpResponse response;
    std::string transport_error;
  };
  std::vector<Entry> entries_;
  std::size_t next_ = 0;
  bool strict_ = false;
  std::string load_error_;
  std::vector<std::string> seen_;
  mutable std::mutex mu_;
};

// Global transport selection: KARKAS_LLM_REPLAY=<cassette> or KARKAS_LLM_RECORD=<cassette>
// wrap the curl transport (used by the CLI and the bench harness).
std::unique_ptr<IHttpTransport> make_transport_from_env();

// The same for who needs no more than the interface.
std::unique_ptr<IHttpTransport> web_transport();

// The text behind an address, not more than `most` bytes of it; another status than 200 is an error.
Result<std::string> fetch_text(IHttpTransport& http, const std::string& url, std::size_t most, int timeout_s = 30);

}  // namespace kk::models
