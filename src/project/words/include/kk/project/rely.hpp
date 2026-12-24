#pragma once
// What a guarantee rests on (docs/adr/0095): needs and guarantees joined by & and |, without a not, so that losing one of
// them never makes the guarantee truer.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/claim.hpp"

namespace kk::project {

struct Rely {
  enum class Op { Ref, All, Any };
  Op op = Op::Ref;
  ClaimRef ref;            // Ref
  std::vector<Rely> args;  // All, Any

  [[nodiscard]] bool holds(const std::function<bool(const ClaimRef&)>& is_true) const;
  [[nodiscard]] std::vector<ClaimRef> refs() const;  // as they are written
};

// "A1 & (A2 | lib.fse:table.G2)". A bare A1 or G2 belongs to `part`; "<part>.G2" to another part of the same card.
Result<Rely> parse_rely(std::string_view text, std::string_view part);

}  // namespace kk::project
