#pragma once
// A stand-in for the network: the requests of the model clients are kept, the answers come from the test.
#include <chrono>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kk/core/config.hpp"
#include "kk/core/error.hpp"
#include "kk/llm/http.hpp"
#include "kk/llm/provider.hpp"

namespace kk::test {

struct Sleeps {
  std::vector<long long> ms;
  llm::RetryPolicy policy() {
    llm::RetryPolicy p;
    p.jitter = false;
    p.sleep = [this](std::chrono::milliseconds d) { ms.push_back(d.count()); };
    return p;
  }
};

inline llm::AnthropicOptions opts(Sleeps& s) {
  llm::AnthropicOptions o;
  o.api_key = "sk-test-secret";
  o.retry = s.policy();
  return o;
}

// Captures requests and answers with scripted responses.
struct Capture final : llm::IHttpTransport {
  std::vector<llm::HttpRequest> seen;
  std::vector<llm::HttpResponse> answers;
  kk::Result<llm::HttpResponse> post(const llm::HttpRequest& r) override {
    seen.push_back(r);
    if (answers.empty()) return llm::HttpResponse{200, {}, R"({"type":"message","content":[],"stop_reason":"end_turn","usage":{}})"};
    auto a = answers.front();
    answers.erase(answers.begin());
    return a;
  }
};

inline core::ModelTier tier(std::string provider, std::string model, std::string base) {
  core::ModelTier t;
  t.provider = std::move(provider);
  t.model = std::move(model);
  t.base_url = std::move(base);
  return t;
}

struct FakeGetTransport final : llm::IHttpTransport {
  std::map<std::string, llm::HttpResponse> responses;
  std::vector<std::string> requested_urls;
  kk::Result<llm::HttpResponse> post(const llm::HttpRequest&) override { return kk::fail("http", "unexpected POST"); }
  kk::Result<llm::HttpResponse> get(const llm::HttpRequest& req) override {
    requested_urls.push_back(req.url);
    auto it = responses.find(req.url);
    if (it == responses.end()) return kk::fail("http", "connection refused");
    return it->second;
  }
};

}  // namespace kk::test
