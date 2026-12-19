#pragma once
// A stand-in for the network: the requests of the model clients are kept, the answers come from the test.
#include <chrono>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/models/http.hpp"
#include "kk/models/provider.hpp"

namespace kk::test {

struct Sleeps {
  std::vector<long long> ms;
  models::RetryPolicy policy() {
    models::RetryPolicy p;
    p.jitter = false;
    p.sleep = [this](std::chrono::milliseconds d) { ms.push_back(d.count()); };
    return p;
  }
};

inline models::AnthropicOptions opts(Sleeps& s) {
  models::AnthropicOptions o;
  o.api_key = "sk-test-secret";
  o.retry = s.policy();
  return o;
}

// Captures requests and answers with scripted responses.
struct Capture final : models::IHttpTransport {
  std::vector<models::HttpRequest> seen;
  std::vector<models::HttpResponse> answers;
  kk::Result<models::HttpResponse> post(const models::HttpRequest& r) override {
    seen.push_back(r);
    if (answers.empty()) return models::HttpResponse{200, {}, R"({"type":"message","content":[],"stop_reason":"end_turn","usage":{}})"};
    auto a = answers.front();
    answers.erase(answers.begin());
    return a;
  }
};

struct FakeGetTransport final : models::IHttpTransport {
  std::map<std::string, models::HttpResponse> responses;
  std::vector<std::string> requested_urls;
  kk::Result<models::HttpResponse> post(const models::HttpRequest&) override { return kk::fail("http", "unexpected POST"); }
  kk::Result<models::HttpResponse> get(const models::HttpRequest& req) override {
    requested_urls.push_back(req.url);
    auto it = responses.find(req.url);
    if (it == responses.end()) return kk::fail("http", "connection refused");
    return it->second;
  }
};

}  // namespace kk::test
