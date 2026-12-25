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

// A block as one file, to be handed in on the page of the library (docs/adr/0107). `library`: what the internet has, with the words of Karkas; a
// node that lacks something beside it is refused, as `release` would.
Result<std::string> bundle(const Catalogue& library, const Node& n);
// Such a file of somebody as a node in this folder of nodes; its name. A path that leads out of its folder is refused.
Result<std::string> unpack(const std::string& text, const std::filesystem::path& folder);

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

// Sends JSON to an address; the answer, or an error with what the other side said.
using Post = std::function<Result<std::string>(const std::string& url, const std::string& body)>;
struct ReleaseOptions {
  std::string address;
  std::string secret;                   // the key of the library
  std::string date;                     // "2026-12-25"
  std::filesystem::path store;          // library_store(): it is brought up to date first, an older catalogue is refused
  std::vector<std::string> nodes;       // of `c`, to publish with them
  std::vector<Withdrawn> withdraw;
  // The last word on a block a moderator approved on the page: `code` is the folder with its files, `before` the version the library has.
  std::function<bool(const Node& n, const Node* before, const std::filesystem::path& code)> agree;
};
struct Released {
  int serial = 0;
  std::vector<std::string> blocks;      // "ann/steps 1"
  std::vector<std::string> left;        // approved and not signed: "ann/steps 1: why"
};
// Signs what the moderator approved and hands the new catalogue to the address. The key and the signing stay on this computer: the server
// has only what everybody may read (docs/adr/0107).
Result<Released> release(Catalogue c, const Get& get, const Post& post, const ReleaseOptions& o);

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
