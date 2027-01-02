#pragma once
// Does a node of the shop hold what it says (docs/adr/0096)? It is laid into an empty project, its tests run there and its code is
// changed in small wrong ways: its tests have to notice four changes of five, and those of each guarantee enough to vouch for it. Before that its
// example has to run (docs/adr/0104).
#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/build/mutants.hpp"
#include "kk/shop/catalogue.hpp"

namespace kk::shop {

struct Verified {
  std::string node, variant;                 // "cache", "python.sqlite"
  std::string code;                          // Node::hash of the files that were measured
  int tests = 0;                             // of the node, that passed
  std::vector<build::GuaranteeCheck> gives;  // those that could be measured, in their order
  std::vector<std::string> problems;         // why nobody can believe it yet; none: it holds
  [[nodiscard]] double noticed() const;      // by any of its tests; -1: nothing was measured
};

struct VerifyOptions {
  int most = 20;  // changes a guarantee
  std::chrono::seconds example_time{60};
  std::function<void(std::string_view)> on_step;
};
// One variant of the node. `folder` is empty or not there: the project is made in it, whoever asks removes it.
Result<Verified> verify(const Catalogue& c, const Node& n, std::string_view variant, const std::filesystem::path& folder, const VerifyOptions& o = {});
std::string to_text(const Verified& v);
// What this node breaks in the blocks that work with it (takers), in every language both have code in (`languages`: only in these): their tests and
// their example are run beside it as it is in `c`, nothing is changed in small wrong ways. "login python: 2 tests fail with sessions 3" and why, a text each; none: they all pass.
Result<std::vector<std::string>> verify_takers(const Catalogue& c, const Node& n, const std::filesystem::path& folder, const std::vector<std::string>& languages = {});
// The command that runs `argv` apart from this computer, for the code of somebody nobody has read yet (docs/adr/0113): without a network and
// without the folders of the person, `work` is all it can write, `read` what it sees beside the programs of the system. Nothing: this
// computer has no bubblewrap (Linux only).
std::optional<std::vector<std::string>> apart(const std::vector<std::string>& argv, const std::filesystem::path& work, const std::vector<std::filesystem::path>& read);
// Writes what was found into the node.ksl of a node that lies in a folder, in the place of what stood there for this variant:
// "checked python code=0123456789abcdef all=0.97 G1=0.85".
VoidResult keep(const Node& n, const Verified& v);

}  // namespace kk::shop
