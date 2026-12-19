#pragma once
// An MCP client as the model of a run: the turn goes to the queue, the client's answer comes back (docs/adr/0024).
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "kk/base/error.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/models/types.hpp"

namespace kk::models {

class McpBridgeProvider final : public IProvider {
 public:
  McpBridgeProvider(std::filesystem::path queue_dir, int wait_s);
  Result<Response> send(const Request& req) override;
  Result<std::int64_t> count_tokens(const Request& req) override;  // local estimate
  [[nodiscard]] std::string name() const override { return "mcp"; }

 private:
  [[nodiscard]] Usage traffic_usage(const McpTurn& t) const;
  std::filesystem::path dir_;
  McpQueue queue_;
  int wait_s_;
  int seq_ = 0;
};

// The same for who needs no more than a provider.
std::unique_ptr<IProvider> mcp_bridge(std::filesystem::path queue_dir, int wait_s);

}  // namespace kk::models
