#pragma once
// Does a node of the shop hold what it says (docs/adr/0096)? It is laid into an empty project, its tests run there and its code is
// changed in small wrong ways: its tests have to notice four changes of five, those of one guarantee half of the changes in its code.
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/build/mutants.hpp"
#include "kk/shop/catalogue.hpp"

namespace kk::shop {

// The share of the small wrong changes the tests of a node notice before others may believe it, and those of one guarantee: some of the
// changes in its code break another promise.
inline constexpr double kEnough = 0.8, kEnoughAlone = 0.5;

struct Verified {
  std::string node, language;
  std::string code;                          // Node::hash of the files that were measured
  int tests = 0;                             // of the node, that passed
  std::vector<build::GuaranteeCheck> gives;  // those that could be measured, in their order
  std::vector<std::string> problems;         // why nobody can believe it yet; none: it holds
  [[nodiscard]] double noticed() const;      // by any of its tests; -1: nothing was measured
};

struct VerifyOptions {
  int most = 20;  // changes a guarantee
  std::function<void(std::string_view)> on_step;
};
// `folder` is empty or not there: the project is made in it, whoever asks removes it.
Result<Verified> verify(const Catalogue& c, const Node& n, std::string_view language, const std::filesystem::path& folder, const VerifyOptions& o = {});
std::string to_text(const Verified& v);
// Writes what was found into the node.ksl of a node that lies in a folder, in the place of what stood there for this language:
// "checked python code=0123456789abcdef all=0.97 G1=0.85".
VoidResult keep(const Node& n, const Verified& v);

}  // namespace kk::shop
