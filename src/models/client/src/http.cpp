#include "kk/models/http.hpp"

#include <curl/curl.h>
#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <nlohmann/json.hpp>

#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"

namespace kk::models {

using json = nlohmann::json;

namespace {

constexpr std::size_t kMaxPooledHandles = 8;

void ensure_curl_initialized() {
  static std::once_flag once;
  // Initialize libcurl once for the process lifetime; easy handles are cleaned up
  // deterministically by ~CurlTransport() without racing static/thread_local exit order.
  std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

struct BodySink {
  std::string* body = nullptr;
  std::size_t max_bytes = 0;
  bool overflow = false;
};

std::size_t on_body(char* data, std::size_t size, std::size_t n, void* user) {
  auto* sink = static_cast<BodySink*>(user);
  if (size != 0 && n > std::numeric_limits<std::size_t>::max() / size) {
    sink->overflow = true;
    return 0;
  }
  const std::size_t total = size * n;
  if (!CurlTransport::append_body_chunk(*sink->body, std::string_view(data, total), sink->max_bytes)) {
    sink->overflow = true;
    return 0;
  }
  return total;
}

std::size_t on_header(char* data, std::size_t size, std::size_t n, void* user) {
  std::string_view line(data, size * n);
  auto colon = line.find(':');
  if (colon != std::string_view::npos) {
    auto key = base::to_lower(base::trim(line.substr(0, colon)));
    auto value = std::string(base::trim(line.substr(colon + 1)));
    (*static_cast<std::map<std::string, std::string>*>(user))[key] = value;
  }
  return size * n;
}

// Called by libcurl about once a second even while waiting for the answer: a stopped
// agent (ADR 0019) aborts its request instead of waiting minutes for a long reply.
int on_progress(void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t) { return base::cancelled() ? 1 : 0; }

bool secret_header(std::string_view name) {
  auto n = base::to_lower(name);
  return n == "x-api-key" || n == "authorization" || base::contains(n, "token") || base::contains(n, "secret");
}

json body_as_json(const std::string& body) {
  try {
    return json::parse(body);
  } catch (const json::exception&) {
    return body;
  }
}

}  // namespace

CurlTransport::CurlTransport() { ensure_curl_initialized(); }

CurlTransport::~CurlTransport() {
  std::vector<void*> handles;
  {
    std::lock_guard lk(mu_);
    handles.swap(idle_);
  }
  for (void* h : handles) {
    if (h != nullptr) curl_easy_cleanup(static_cast<CURL*>(h));
  }
}

bool CurlTransport::append_body_chunk(std::string& dst, std::string_view chunk, std::size_t max_bytes) {
  if (max_bytes > 0) {
    if (dst.size() > max_bytes || chunk.size() > max_bytes - dst.size()) return false;
  }
  dst.append(chunk.data(), chunk.size());
  return true;
}

Result<HttpResponse> CurlTransport::post(const HttpRequest& req) { return perform(req, true); }

Result<HttpResponse> CurlTransport::get(const HttpRequest& req) { return perform(req, false); }

Result<HttpResponse> CurlTransport::perform(const HttpRequest& req, bool is_post) {
  if (base::cancelled()) return kk::fail("cancelled", "stopped by the user");
  CURL* h = nullptr;
  {
    std::lock_guard lk(mu_);
    if (!idle_.empty()) {
      h = static_cast<CURL*>(idle_.back());
      idle_.pop_back();
    }
  }
  if (h == nullptr) h = curl_easy_init();
  if (h == nullptr) return kk::fail("http", "curl_easy_init failed");
  bool recycle = false;
  struct ReturnHandle {
    CurlTransport* self;
    CURL* h;
    bool* recycle;
    ~ReturnHandle() {
      if (*recycle) {
        std::lock_guard lk(self->mu_);
        if (self->idle_.size() < kMaxPooledHandles) {
          self->idle_.push_back(h);
          return;
        }
      }
      curl_easy_cleanup(h);
    }
  } guard{this, h, &recycle};

  curl_easy_reset(h);
  HttpResponse resp;
  BodySink sink{&resp.body, req.max_response_bytes, false};
  curl_slist* headers = nullptr;
  for (const auto& [k, v] : req.headers) headers = curl_slist_append(headers, (k + ": " + v).c_str());
  curl_easy_setopt(h, CURLOPT_URL, req.url.c_str());
  if (is_post) {
    curl_easy_setopt(h, CURLOPT_POST, 1L);
    curl_easy_setopt(h, CURLOPT_POSTFIELDS, req.body.c_str());
    curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(req.body.size()));
    if (!req.method.empty()) curl_easy_setopt(h, CURLOPT_CUSTOMREQUEST, req.method.c_str());
  } else {
    curl_easy_setopt(h, CURLOPT_HTTPGET, 1L);
  }
  if (headers != nullptr) curl_easy_setopt(h, CURLOPT_HTTPHEADER, headers);
  if (req.timeout_ms > 0) {
    curl_easy_setopt(h, CURLOPT_TIMEOUT_MS, static_cast<long>(req.timeout_ms));
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(req.timeout_ms));
  } else {
    curl_easy_setopt(h, CURLOPT_TIMEOUT, static_cast<long>(req.timeout_s));
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 30L);
  }
  curl_easy_setopt(h, CURLOPT_TCP_KEEPALIVE, 1L);
  curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
  if (req.max_response_bytes > 0) {
    curl_easy_setopt(h, CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(req.max_response_bytes));
  }
  curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, on_body);
  curl_easy_setopt(h, CURLOPT_WRITEDATA, &sink);
  curl_easy_setopt(h, CURLOPT_HEADERFUNCTION, on_header);
  curl_easy_setopt(h, CURLOPT_HEADERDATA, &resp.headers);
  curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, on_progress);
  curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
  CURLcode rc = curl_easy_perform(h);
  curl_slist_free_all(headers);
  if (sink.overflow || rc == CURLE_FILESIZE_EXCEEDED) {
    return kk::fail("http", fmt::format("response body exceeds maximum size ({} bytes)", req.max_response_bytes));
  }
  if (rc == CURLE_ABORTED_BY_CALLBACK) return kk::fail("cancelled", "stopped by the user");
  if (rc != CURLE_OK) return kk::fail("http", fmt::format("request failed: {}", curl_easy_strerror(rc)));
  recycle = true;
  long status = 0;
  curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
  resp.status = static_cast<int>(status);
  return resp;
}

RecordingTransport::RecordingTransport(IHttpTransport& inner, std::filesystem::path cassette)
    : inner_(inner), cassette_(std::move(cassette)) {}

Result<HttpResponse> RecordingTransport::post(const HttpRequest& req) {
  auto r = inner_.post(req);
  json safe_headers = json::object();
  for (const auto& [k, v] : req.headers) {
    if (!secret_header(k)) safe_headers[base::to_lower(k)] = v;
  }
  json entry = {{"url", req.url}, {"request_headers", safe_headers}, {"request", body_as_json(req.body)}};
  if (r) {
    entry["status"] = r->status;
    json hs = json::object();
    for (const auto& [k, v] : r->headers) {
      if (!secret_header(k)) hs[k] = v;
    }
    entry["headers"] = hs;
    entry["body"] = r->body;
  } else {
    entry["error"] = r.error().message;
  }
  std::lock_guard lk(mu_);
  (void)base::append_file(cassette_, base::dump_json(entry) + "\n");
  return r;
}

Result<HttpResponse> RecordingTransport::get(const HttpRequest& req) { return inner_.get(req); }

ReplayTransport::ReplayTransport(std::filesystem::path cassette, bool strict) : strict_(strict) {
  auto text = base::read_file(cassette);
  if (!text) {
    load_error_ = text.error().message;
    return;
  }
  for (const auto& line : base::split(*text, '\n')) {
    if (base::trim(line).empty() || base::trim(line)[0] == '#') continue;
    try {
      auto j = json::parse(line);
      Entry e;
      e.url = j.value("url", "");
      if (j.contains("request")) e.body = j["request"].is_string() ? j["request"].get<std::string>() : j["request"].dump();
      e.response.status = j.value("status", 0);
      if (j.contains("headers")) {
        for (const auto& [k, v] : j["headers"].items()) e.response.headers[base::to_lower(k)] = v.get<std::string>();
      }
      if (j.contains("body")) {
        e.response.body = j["body"].is_string() ? j["body"].get<std::string>() : j["body"].dump();
      }
      e.transport_error = j.value("error", "");
      entries_.push_back(std::move(e));
    } catch (const json::exception& ex) {
      load_error_ = fmt::format("bad cassette line in {}: {}", cassette.string(), ex.what());
      return;
    }
  }
}

std::size_t ReplayTransport::remaining() const {
  std::lock_guard lk(mu_);
  return entries_.size() - next_;
}

Result<HttpResponse> ReplayTransport::post(const HttpRequest& req) {
  std::lock_guard lk(mu_);
  if (!load_error_.empty()) return kk::fail("replay", load_error_);
  seen_.push_back(req.body);
  if (next_ >= entries_.size()) return kk::fail("replay", "cassette exhausted: unexpected request to " + req.url);
  const auto& e = entries_[next_++];
  if (strict_ && !e.body.empty()) {
    bool same = false;
    try {
      same = json::parse(e.body) == json::parse(req.body);
    } catch (const json::exception&) {
      same = e.body == req.body;
    }
    if (!same) return kk::fail("replay", fmt::format("request {} differs from the cassette", next_));
  }
  if (!e.transport_error.empty()) return kk::fail("http", e.transport_error);
  return e.response;
}

Result<HttpResponse> ReplayTransport::get(const HttpRequest& req) { return post(req); }

std::unique_ptr<IHttpTransport> make_transport_from_env() {
  struct Owning final : IHttpTransport {
    std::unique_ptr<IHttpTransport> inner;
    std::unique_ptr<IHttpTransport> outer;
    Result<HttpResponse> post(const HttpRequest& r) override { return outer ? outer->post(r) : inner->post(r); }
    Result<HttpResponse> get(const HttpRequest& r) override { return outer ? outer->get(r) : inner->get(r); }
  };
  auto t = std::make_unique<Owning>();
  if (const char* replay = std::getenv("KARKAS_LLM_REPLAY"); replay != nullptr && *replay != '\0') {
    spdlog::info("llm: replaying {}", replay);
    t->inner = std::make_unique<ReplayTransport>(replay, false);
    return t;
  }
  t->inner = std::make_unique<CurlTransport>();
  if (const char* rec = std::getenv("KARKAS_LLM_RECORD"); rec != nullptr && *rec != '\0') {
    spdlog::info("llm: recording to {}", rec);
    t->outer = std::make_unique<RecordingTransport>(*t->inner, rec);
  }
  return t;
}

std::unique_ptr<IHttpTransport> web_transport() { return std::make_unique<CurlTransport>(); }

Result<std::string> fetch_text(IHttpTransport& http, const std::string& url, std::size_t most, int timeout_s) {
  HttpRequest req;
  req.url = url;
  req.timeout_s = timeout_s;
  req.max_response_bytes = most;
  auto r = http.get(req);
  if (!r) return std::unexpected(r.error());
  if (r->status != 200) return kk::fail("http", fmt::format("{} answers with {}", url, r->status));
  return std::move(r->body);
}

}  // namespace kk::models
