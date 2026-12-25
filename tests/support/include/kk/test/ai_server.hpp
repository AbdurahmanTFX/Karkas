#pragma once
// A model server on this machine that answers as the test says: chat/completions, as every compatible API has it. For tests of the program
// itself, whose requests no stand-in inside the test can take. Linux (docs/adr/0046).
#ifndef _WIN32
#include <arpa/inet.h>
#include <doctest/doctest.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <deque>
#include <mutex>
#include <nlohmann/json.hpp>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace kk::test {

class AiServer {
 public:
  AiServer() {
    listens_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof at;
    REQUIRE(::bind(listens_, reinterpret_cast<sockaddr*>(&at), size) == 0);
    REQUIRE(::listen(listens_, 8) == 0);
    REQUIRE(::getsockname(listens_, reinterpret_cast<sockaddr*>(&at), &size) == 0);
    port_ = ntohs(at.sin_port);
    serves_ = std::jthread([this](const std::stop_token& stop) { serve(stop); });
  }
  ~AiServer() {
    serves_.request_stop();
    serves_.join();
    for (const int fd : silent_) ::close(fd);
    ::close(listens_);
  }
  AiServer(const AiServer&) = delete;
  AiServer& operator=(const AiServer&) = delete;

  // [models.medium] of karkas.toml, with its price.
  [[nodiscard]] std::string config() const {
    return "[models.medium]\nprovider = \"openai_compat\"\nmodel = \"stand-in\"\nbase_url = \"http://127.0.0.1:" + std::to_string(port_) +
           "/v1\"\n[prices.\"stand-in\"]\ninput = 1.0\noutput = 2.0\n";
  }
  // The next answers, one a request. After the last one a request gets an error.
  void says(const std::string& words) { add({{"role", "assistant"}, {"content", words}}, "stop"); }
  void calls(const std::string& tool, const nlohmann::json& in, const std::string& words = "") {
    add({{"role", "assistant"},
         {"content", words},
         {"tool_calls", {{{"id", "call_1"}, {"type", "function"}, {"function", {{"name", tool}, {"arguments", in.dump()}}}}}}},
        "tool_calls");
  }
  void keeps_silent() {
    const std::lock_guard lock(mu_);
    answers_.emplace_back();
  }
  [[nodiscard]] std::vector<nlohmann::json> requests() const {
    const std::lock_guard lock(mu_);
    return requests_;
  }

 private:
  void add(const nlohmann::json& message, const std::string& finish) {
    const nlohmann::json a = {{"choices", {{{"index", 0}, {"message", message}, {"finish_reason", finish}}}}, {"usage", {{"prompt_tokens", 100}, {"completion_tokens", 10}}}};
    const std::lock_guard lock(mu_);
    answers_.push_back(a.dump());
  }
  void serve(const std::stop_token& stop) {
    while (!stop.stop_requested()) {
      pollfd p{listens_, POLLIN, 0};
      if (::poll(&p, 1, 50) <= 0) continue;
      const int fd = ::accept4(listens_, nullptr, nullptr, SOCK_CLOEXEC);
      if (fd < 0) continue;
      auto body = nlohmann::json::parse(body_of(fd), nullptr, false);
      std::string answer = R"({"error":{"message":"nothing left to say"}})";
      bool ok = false;
      {
        const std::lock_guard lock(mu_);
        requests_.push_back(std::move(body));
        if (!answers_.empty()) {
          answer = answers_.front();
          answers_.pop_front();
          ok = true;
        }
      }
      if (answer.empty()) {
        silent_.push_back(fd);
        continue;
      }
      const std::string head = std::string(ok ? "HTTP/1.1 200 OK" : "HTTP/1.1 400 Bad Request") +
                               "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " + std::to_string(answer.size()) + "\r\n\r\n";
      (void)!::write(fd, (head + answer).data(), head.size() + answer.size());
      ::close(fd);
    }
  }
  static std::string body_of(int fd) {
    std::string all;
    std::size_t body = std::string::npos;
    std::size_t size = 0;
    char buf[65536];
    while (body == std::string::npos || all.size() < body + size) {
      const auto n = ::read(fd, buf, sizeof buf);
      if (n <= 0) break;
      all.append(buf, static_cast<std::size_t>(n));
      if (body != std::string::npos) continue;
      const auto end = all.find("\r\n\r\n");
      if (end == std::string::npos) continue;
      body = end + 4;
      std::string head = all.substr(0, end);
      std::ranges::transform(head, head.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      constexpr std::string_view kSize = "content-length:";
      if (const auto at = head.find(kSize); at != std::string::npos) size = std::stoul(head.substr(at + kSize.size()));
      if (head.find("100-continue") != std::string::npos) (void)!::write(fd, "HTTP/1.1 100 Continue\r\n\r\n", 25);
    }
    return body == std::string::npos ? std::string() : all.substr(body);
  }

  int listens_ = -1;
  int port_ = 0;
  mutable std::mutex mu_;
  std::deque<std::string> answers_;  // "" = none
  std::vector<nlohmann::json> requests_;
  std::vector<int> silent_;
  std::jthread serves_;
};

}  // namespace kk::test
#endif
