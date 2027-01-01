#pragma once
// A block whose work a person gave to another of their AIs than the one they talk to (docs/adr/0131): [blocks] of karkas.toml,
// shop = "claude:sonnet" or shop = "codex", for the block and everything inside it.
#include <optional>
#include <string>
#include <string_view>

namespace kk::project {

struct Config;

struct BlockAi {
  std::string client;         // "claude", "opencode": the id of an AI with a chat of its own
  std::string model, effort;  // "" = what it runs by itself
  std::string block;          // where it was chosen: the block itself or one above it
};
std::optional<BlockAi> block_ai(const Config& cfg, std::string_view block);

}  // namespace kk::project
