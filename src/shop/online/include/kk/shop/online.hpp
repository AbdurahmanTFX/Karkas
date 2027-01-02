#pragma once
// The library in the internet (docs/adr/0105): a folder of plain files behind an address. One of them is the catalogue, signed with the key
// of the library; it names every block with its sum. Whoever publishes makes that folder, every Karkas brings the blocks to its own computer
// and works with them there, without the internet.
#include <chrono>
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

// Whether a new version breaks nobody (docs/adr/0125): asked for every block that is new, with the library as it will be then; an error, and
// nothing is published.
using Holds = std::function<VoidResult(const Catalogue& library, const Node& n)>;
struct PublishOptions {
  std::filesystem::path site;           // the folder behind the address; what was published before stays in it
  std::vector<std::string> nodes;       // to add, as they are in the catalogue
  std::vector<Withdrawn> withdraw;      // versions nobody shall take any more
  std::string secret;                   // the key of the library
  std::string date;                     // "2026-12-25"
  int after = 0;                        // the last number of a library that is begun anew: nobody takes an older catalogue than the one there was
  Holds holds = {};
};
struct Published {
  int serial = 0;                       // grows by one with every catalogue
  std::vector<std::string> blocks;      // new in it: "karkas/camera_2d 1"
  bool changed = false;
};
// Refused: a node that lacks something, one whose version was published with another text, one that takes what the library does not have.
Result<Published> publish(const Catalogue& c, const PublishOptions& o);

// A block as one file, a zip archive (docs/adr/0117), to be handed in on the page of the library (docs/adr/0107). `library`: what the internet has, with the words of Karkas; a
// node that lacks something beside it is refused, as `release` would.
Result<std::string> bundle(const Catalogue& library, const Node& n);
// Such a file of somebody as a node in this folder of nodes; its name. A path that leads out of its folder is refused.
Result<std::string> unpack(const std::string& archive, const std::filesystem::path& folder);

// Reads a file behind an address, not more than `most` bytes of it.
using Get = std::function<Result<std::string>(const std::string& url, std::size_t most)>;
struct UpdateOptions {
  std::string address;                  // "https://…"
  std::vector<std::string> keys;        // one of them signed the catalogue
  int at_once = 1;                      // so many blocks are read beside each other; `get` is called by as many threads
};
struct Updated {
  int serial = 0;
  std::string date;
  std::vector<std::string> added, renewed, removed;  // "camera_2d 2"
  std::vector<std::string> problems;    // blocks that could not be brought; the old ones stay
  bool operator==(const Updated&) const = default;
};
// `store`: library_store(). A failure leaves it as it was, and so does a store whose blocks somebody else put there.
Result<Updated> update(const Get& get, const std::filesystem::path& store, const UpdateOptions& o);
// The same before somebody looks into the library (docs/adr/0118), at most once in `every`; after a failure it is tried again a minute later.
// In between it says how the library stands here, or the failure again, and asks nobody.
Result<Updated> freshen(const Get& get, const std::filesystem::path& store, const UpdateOptions& o, std::chrono::seconds every = std::chrono::minutes(10));
std::string to_text(const Updated& u);
std::string to_json(const Updated& u);          // one line, for a program
Updated updated_from(std::string_view json);

// Sends JSON to an address; the answer, or an error with what the other side said.
using Post = std::function<Result<std::string>(const std::string& url, const std::string& body)>;
// A block a moderator approved on the page, before it is signed.
struct Asked {
  const Node& node;
  const Node* before;                   // the version the library has; nullptr = a new block
  const std::filesystem::path& code;    // a folder with its files
  const std::string& sha256;            // of its archive: a yes is said to this one
};
struct ReleaseOptions {
  std::string address;
  std::string secret;                   // the key of the library
  std::string date;                     // "2026-12-25"
  std::filesystem::path store;          // library_store(): it is brought up to date first, an older catalogue is refused
  std::vector<std::string> nodes;       // of `c`, to publish with them
  std::vector<Withdrawn> withdraw;
  std::function<bool(const Asked&)> agree;  // the last word
  Holds holds = {};                     // of `nodes`: what was approved is tried by who agrees
};
struct Released {
  int serial = 0;
  std::vector<std::string> blocks;      // "ann/steps 1"
  std::vector<std::string> left;        // approved and not signed: "ann/steps 1: why"
};
// Signs what the moderator approved and hands the new catalogue to the address. The key and the signing stay on this computer: the server
// has only what everybody may read (docs/adr/0107).
Result<Released> release(Catalogue c, const Get& get, const Post& post, const ReleaseOptions& o);

// What waits for the signature of the owner, looked at and tried but not signed: for the window, which asks and then signs those it got a yes for.
struct Waiting {
  struct Block {
    std::string name;                   // "ann/steps"
    int version = 0, before = 0;        // before: the one the library has, 0 = a new block
    std::string sha256, purpose, ru;
    std::vector<std::string> rights;    // "files"
    int files = 0, changed = 0;         // its files, and how many are not as in the version before
    std::string tests;                  // hold, fail, or apart: there is no way to run them apart here
    // Somebody else than its author worked on it (docs/adr/0135): who, the variants they add, and what they changed besides, which is nobody's.
    std::string by;                     // "" = nobody else
    std::vector<std::string> adds, touched;
    bool operator==(const Block&) const = default;
  };
  std::vector<Block> blocks;
  std::vector<std::string> left;        // cannot be signed: "ann/steps 1: why"
  std::vector<std::string> done;        // signed just now: "ann/steps 1"
  bool operator==(const Waiting&) const = default;
};
std::string waiting_json(const Waiting& w);     // one line, for a program
Waiting waiting_from(std::string_view json);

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
