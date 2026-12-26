#pragma once
// Which code of a ready block is shown and taken in this project, and whether it is on its way already (docs/adr/0103).
#include <optional>
#include <string>
#include <vector>

#include "kk/gui/worker.hpp"

namespace kk::gui {

// The project has this language, or it chooses one later (lang auto).
bool takes_language(const ShopInfo& project, const std::string& language);
// The languages a block or a kit has code in, and among them those that all that comes along has code in too.
struct Languages {
  std::vector<std::string> own, whole;
};
// The one to show: what somebody wished, the first that is there, else one of the project, a whole one before others.
std::string language_to_show(const ShopInfo& project, const Languages& have, const std::vector<std::string>& wished);
// Those somebody can choose from: of the languages it has the ones the project takes, and the one that is shown. Where the project takes none: all.
std::vector<std::string> languages_to_offer(const ShopInfo& project, std::vector<std::string> have, const std::string& shown);
// ... and the one to take it in. "": the project has none of them, the cards come without code.
std::string language_to_take(const ShopInfo& project, const std::string& shown);
// The variant of a block in this language: of the bases somebody chose the first it has code for.
std::string variant_to_show(const shop::Node& n, const std::string& language, const std::vector<std::string>& bases);
// The bases that are chosen once this one is too: one block stands on one base, what comes along with it may stand on others.
std::vector<std::string> with_base(const shop::Node& n, std::vector<std::string> bases, const std::string& base);
// What the project has of a block and of all that comes along with it; of a kit, once it has all of it.
struct AsTaken {
  std::string block;               // "": a kit is none
  std::string language;            // "": not known, or not one
  std::vector<std::string> bases;  // that any of them stands on
  bool whole = true;               // nothing of what comes along is missing
  bool operator==(const AsTaken&) const = default;
};
std::optional<AsTaken> as_taken(const ShopInfo& project, const shop::Node& n, const std::vector<const shop::Node*>& all);
// The change that waits for its approval and brings a block, and which variant of it.
struct Waiting {
  const project::Change* change;
  project::ShopOrigin from;
};
std::optional<Waiting> waiting_for(const std::vector<project::Change>& changes, const std::string& node);

}  // namespace kk::gui
