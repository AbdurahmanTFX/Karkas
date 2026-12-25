#pragma once
// A model looks through the library for a described block (docs/adr/0103): it reads what each ready block is for, does and guarantees,
// and names those that fit with the reason. The program takes only names, variants and answers there are.
#include <string>

#include "kk/agents/advice.hpp"
#include "kk/base/error.hpp"

namespace kk::shop {
struct Catalogue;
struct Wanted;
}  // namespace kk::shop

namespace kk::agents {

struct Desk;

// `language`: what the reasons are written in, "Russian"; "" = as the description is.
Result<Advised> advise(Desk& desk, const shop::Catalogue& c, const shop::Wanted& wanted, const std::string& language = {});

}  // namespace kk::agents
