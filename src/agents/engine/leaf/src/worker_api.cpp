#include "kk/agents/worker_api.hpp"

#include <algorithm>
#include <fmt/format.h>
#include <mutex>
#include <string_view>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/project/folders.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"

namespace kk::agents {

namespace {

constexpr const char* kImportedUnfrozen =
    "--- headers of this block\nunfrozen by a change approved in this ticket: bring them in line with the card (add or "
    "change exactly what the card names, keep every other declaration), then the sources. Report api=changed.\n";

// Whether an approved change of the ticket changed the card of `block` (it unfreezes that block's api).
bool ticket_changed_block(const edit::ChangeStore& changes, const std::string& tid, const std::string& block) {
  if (tid.empty()) return false;
  auto cs = changes.list();
  if (!cs) return false;
  for (const auto& c : *cs) {
    if (c.status.value != "approved") continue;
    auto from = base::split_ws(c.from.value);
    if (std::find(from.begin(), from.end(), tid) == from.end()) continue;
    for (const auto& d : c.diff) {
      if (d.text.starts_with("@block ") && base::trim(std::string_view(d.text).substr(7)) == block) return true;
    }
  }
  return false;
}

// An imported block: the headers' public part is what other blocks build on; the rest is free (ADR 0027). A change
// of this ticket already approved for the block unfreezes them, as it does an api/.
OwnApi imported_api(Desk& desk, const project::Block& card, const std::string& ticket) {
  OwnApi out;
  if (ticket_changed_block(desk.changes, ticket, card.id)) {
    out.access = ApiAccess::Full;
    out.note = kImportedUnfrozen;
  } else if (card.kind == project::BlockKind::Entry) {
    // Nothing builds on the entry block and its card lists no fn (E08): its public names are free,
    // or a new global function of a script could never be added (bugs.txt 28).
    out.access = ApiAccess::Imported;
    out.note = "--- files of this block\nthe entry block: no other block builds on it, so its public names are free (a new "
               "function, type or subcommand needs no card change).\n";
  } else {
    out.access = ApiAccess::Imported;
    out.note = "--- headers of this block (in a language without headers: its files)\ntheir public part is the contract: "
               "keep every public or protected declaration as it is. Free: private members (fields, helper methods, "
               "types), bodies, initial values, comments, new #include or import lines and new public constants (C/C++). "
               "A new or changed public function, type, field or shell subcommand is a card change: report "
               "needs_contract_change with the card line in proposal.\n";
  }
  return out;
}

}  // namespace

OwnApi own_api(Desk& desk, const project::Schema& s, const project::Block& card, const std::string& ticket, bool writes_api) {
  if (card.external()) return imported_api(desk, card, ticket);
  // Only the words written here: what the drift says of the code has the names of the project already.
  const auto own = [&s](std::string_view said) { return project::in_own_folders(said, s.project.dirs); };
  OwnApi out;
  if (ticket.empty() || !writes_api) return out;
  auto st = project::StateStore(desk.root).load();
  bool frozen = st && st->frozen_api.contains(card.id);
  bool any_frozen = st && !st->frozen_api.empty();
  bool has_api = !analysis::block_api_hash(analysis::collect_code_files(s), card.id).empty();
  const bool has_fn = std::any_of(card.ports.begin(), card.ports.end(), [](const project::Port& p) { return p.dir == project::PortDir::Fn; });
  if (!has_api && has_fn) {
    // Nobody can keep a contract that is not written: without this the worker may not write the header its card
    // asks for, and every block that uses this one guesses the declarations (Test_game, docs/adr/0085).
    out.access = ApiAccess::Full;
    out.note = own(fmt::format("--- api/ of this block\nthere is no header yet: create api/{}.hpp with the fn lines of the card (free functions "
                               "in the namespace your code uses, or {}), include it in your impl. The other blocks include it by its "
                               "file name. Report api=changed.\n",
                               project::last_segment(card.id), project::target_name(card.id)));
  } else if (frozen) {
    out.access = ApiAccess::ValuesOnly;
    out.note = own("--- api/ of this block\nfrozen: its declarations, types and signatures are the contract. Values of "
                   "constants in api/ may be changed and new constexpr constants added when the ticket asks for it "
                   "(that is not a contract change).\n");
  } else if (any_frozen && has_api) {
    out.access = ApiAccess::Full;
    bool behind = false;
    std::vector<std::string> differ;
    {
      std::lock_guard lk(desk.mu);
      auto snap = desk.idx->snapshot();
      for (const auto& d : snap.drift) {
        if (d.block != card.id || d.code != "D04") continue;
        if (d.severity == "E") behind = true;
        else differ.push_back(d.message);
      }
    }
    // Behind its card (D04 E): the worker catches up. Other parameter counts (D04 W): either
    // side may be right. Already in line: an old unfreeze, not a request; telling it "the
    // card changed" made a worker look for work that was not there.
    if (behind) {
      out.note = own("--- api/ of this block\nunfrozen and behind its card: an approved @change added declarations to the "
                     "card that api/ lacks (see the drift in the last build/test). Bring api/ in line with the card: add "
                     "or change exactly those declarations, in the style and namespace of the existing header, keep "
                     "every other declaration (new constexpr constants the ticket needs are allowed besides). Then the "
                     "impl. Report api=changed.\n");
    } else if (!differ.empty()) {
      out.note = own("--- api/ of this block\nunfrozen; api/ and the card differ: ") + base::join(differ, "; ") +
                 own(". When the card is right, change api/ to match it (report api=changed); when api/ is right (say, a parameter "
                     "with a default that keeps the old calls), keep it and report needs_contract_change with the card line in "
                     "proposal.\n");
    } else {
      // Constants are never on a card: "only what the card names" made the worker of config
      // refuse new constants a frozen api/ would take (flappy T-0014).
      out.note = own("--- api/ of this block\nunfrozen but already in line with its card: as in a frozen api/, add new "
                     "constexpr constants and change values of constants when the ticket needs them (a card never names "
                     "constants); any other declaration changes only when the ticket needs one the card names and api/ "
                     "lacks.\n");
    }
  }
  return out;
}

std::string approved_api_note(const project::Block& card, bool files_only) {
  if (files_only) return "--- the card of this block\nchanged and approved in this ticket: bring the files of the block in line with it.\n";
  if (card.external()) return kImportedUnfrozen;
  return "--- api/ of this block\nunfrozen by a change approved in this ticket: bring it in line with the card "
         "(add or change exactly what the card names, keep every other declaration), then the impl. Report "
         "api=changed.\n";
}

std::string settle_own_api(Desk& desk, const project::Block& card, ApiAccess access) {
  // The frozen hash follows the text of the api/ as it is now.
  auto refreeze = [&] {
    auto s = desk.schema();
    if (!s) return false;
    const auto h = analysis::block_api_hash(analysis::collect_code_files(*s), card.id);
    return !h.empty() && project::StateStore(desk.root).freeze_api(card.id, h).has_value();
  };
  if (access == ApiAccess::ValuesOnly) {
    // Only values changed (the tool refused anything else): the contract holds and check reports no D05.
    (void)refreeze();
    return "constants tuned or added, declarations unchanged (re-frozen)";
  }
  if (access == ApiAccess::Imported) {
    // The public part held (the tool refused anything else); a frozen block keeps being frozen
    // with the new text, a block never frozen stays so.
    const auto st = project::StateStore(desk.root).load();
    const bool refrozen = st && st->frozen_api.contains(card.id) && refreeze();
    if (card.kind == project::BlockKind::Entry) return "files of the entry block changed (no block builds on its public names)";
    return std::string("headers changed in their private part, constants or includes; public declarations unchanged") +
           (refrozen ? " (re-frozen)" : "");
  }
  if (desk.cfg.auto_approve) {
    // auto_approve: the human left approvals to the program, so it also freezes the api it
    // approved, now in line with the card; no command is left for a client to run (ADR 0029).
    return refreeze() ? "changed to the card and frozen (auto_approve)" : "changed to the card";
  }
  return "changed to the card; a human freezes it with `karkas approve api " + card.id + "` (not a step of an agent or client)";
}

}  // namespace kk::agents
