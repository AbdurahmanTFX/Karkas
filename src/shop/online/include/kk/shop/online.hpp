#pragma once
// The library in the internet (docs/adr/0105): a folder of plain files behind an address. One of them is the catalogue, signed with the key
// of the library; it names every block with its sum. Whoever publishes makes that folder, every Karkas brings the blocks to its own computer
// and works with them there, without the internet.
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/model.hpp"
#include "kk/shop/catalogue.hpp"

namespace kk::shop {

// The keys this Karkas believes. Two of them while one takes the place of the other.
const std::vector<std::string>& library_keys();

struct PublishOptions {
  std::filesystem::path site;           // the folder behind the address; what was published before stays in it
  std::vector<std::string> nodes;       // to add, as they are in the catalogue
  std::vector<Withdrawn> withdraw;      // versions nobody shall take any more
  std::string secret;                   // the key of the library
  std::string date;                     // "2026-12-25"
};
struct Published {
  int serial = 0;                       // grows by one with every catalogue
  std::vector<std::string> blocks;      // new in it: "karkas/camera_2d 1"
  bool changed = false;
};
// Refused: a node that lacks something, one whose version was published with another text, one that takes what the library does not have.
Result<Published> publish(const Catalogue& c, const PublishOptions& o);

// Reads a file behind an address, not more than `most` bytes of it.
using Get = std::function<Result<std::string>(const std::string& url, std::size_t most)>;
struct UpdateOptions {
  std::string address;                  // "https://…"
  std::vector<std::string> keys;        // one of them signed the catalogue
};
struct Updated {
  int serial = 0;
  std::string date;
  std::vector<std::string> added, renewed, removed;  // "camera_2d 2"
  std::vector<std::string> problems;    // blocks that could not be brought; the old ones stay
  bool operator==(const Updated&) const = default;
};
// `store`: library_store(). A failure leaves it as it was.
Result<Updated> update(const Get& get, const std::filesystem::path& store, const UpdateOptions& o);
std::string to_text(const Updated& u);
std::string to_json(const Updated& u);          // one line, for a program
Updated updated_from(std::string_view json);

// What the library says of a block a project took: there is a newer version, or the one it has was withdrawn.
struct News {
  std::string block, node;
  int version = 0;                      // the one the project has
  int newer = 0;                        // 0 = none
  std::string withdrawn;                // why; "" = it was not
  bool operator==(const News&) const = default;
};
std::vector<News> news(const std::vector<project::Block>& blocks, const Catalogue& c);
std::string to_text(const News& n);

}  // namespace kk::shop
