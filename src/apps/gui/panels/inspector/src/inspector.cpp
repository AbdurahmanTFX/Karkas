#include "kk/gui/inspector.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/edit.hpp"
#include "kk/edit/init.hpp"
#include "kk/edit/requests.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/markdown_view.hpp"
#include "kk/gui/marks.hpp"
#include "kk/gui/note_book.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/tiles.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/remarks.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/team.hpp"

namespace fs = std::filesystem;

namespace kk::gui {

namespace {

const theme::Ink kNoteColor{theme::kAccentSoft};

const theme::Ink kTopicColor{theme::kTextMuted};

}  // namespace

// --- editing in place (ADR 0033) -------------------------------------------------------------

void Inspector::card_editor(const Model& m, const analysis::BlockRow& b) {
  bool current = m.req.selected == b.id;  // the model's card is this block's
  if (card_edit_block_ == b.id && current) {
    if (m.card_text != card_edit_base_) {
      if (card_saved_) {
        card_edit_block_.clear();  // applied: the card on disk is the edited one now
      } else {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(theme::col(theme::kOrange), "%s", tr("The card changed on disk while you edit it."));
        ImGui::PopTextWrapPos();
        if (ui::icon_button("card_reload", Icon::Undo, ui::tip(tr("Reload"), tr("Drop the edits")).c_str())) {
          card_edit_buf_ = card_edit_base_ = m.card_text;
        }
      }
    }
  }
  if (card_edit_block_ != b.id) {
    if (ui::icon_button("card_edit", Icon::Pencil, tr("Edit the card")) && current) {
      card_edit_block_ = b.id;
      card_edit_buf_ = card_edit_base_ = m.card_text;
      card_saved_ = false;
    }
    ImGui::SameLine(0, 4);
    if (ui::icon_button("in_card2", Icon::Card, tr("Open card in editor"))) s_.open_file(b.dir + "/block.ksl");
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
    ImGui::BeginChild("cardtext", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    ui::ksl_text(m.card_text);
    ImGui::EndChild();
    ImGui::PopStyleColor();
    return;
  }
  int lines = 1;
  for (char c : card_edit_buf_) lines += c == '\n' ? 1 : 0;
  float h = std::clamp(static_cast<float>(lines + 2), 6.0f, 30.0f) * ImGui::GetTextLineHeight() + ImGui::GetStyle().FramePadding.y * 2;
  ImGui::PushFont(theme::mono_font());
  ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::col(theme::kEditorBg));
  // Typing again after a cancelled preview: the next change on disk is not this edit.
  if (ImGui::InputTextMultiline("##card_text", &card_edit_buf_, ImVec2(-1, h), ImGuiInputTextFlags_AllowTabInput)) card_saved_ = false;
  ImGui::PopStyleColor();
  ImGui::PopFont();
  bool changed = card_edit_buf_ != card_edit_base_;
  ImGui::BeginDisabled(!changed);
  if (ui::primary_button(with_icon(Icon::Check, tr("Check and save")))) {
    std::string id = b.id;
    std::string text = card_edit_buf_;
    s_.worker.propose([id, text](const project::Schema& s) { return edit::op_replace_card(s, id, text); });
    s_.dialog.preview = true;
    card_saved_ = true;
  }
  ImGui::EndDisabled();
  ui::same_line_if_fits(ui::button_width(tr("Cancel")));
  if (ImGui::Button(tr("Cancel"))) card_edit_block_.clear();
}

void Inspector::guarantees(const Model& m, const analysis::BlockRow& b) {
  std::vector<std::string> now;
  if (auto it = m.snap->invariants.find(b.id); it != m.snap->invariants.end()) now = it->second;
  bool can_edit = b.kind == "leaf" || b.kind == "shared";
  if (inv_edit_block_ == b.id && now != inv_edit_base_) {
    if (inv_saved_) {
      inv_edit_block_.clear();  // applied
    } else {
      inv_edit_base_ = now;  // changed on disk: the list as it is now is the base
    }
  }
  if (inv_edit_block_ != b.id) {
    if (now.empty()) ui::muted("%s", tr("None yet"));
    for (const auto& i : now) {
      ImGui::Bullet();
      ImGui::SameLine();
      ImGui::PushTextWrapPos(0);
      ImGui::TextUnformatted(i.c_str());
      ImGui::PopTextWrapPos();
    }
    if (can_edit && ui::icon_button("inv_edit", Icon::Pencil, tr("Edit guarantees"))) {
      inv_edit_block_ = b.id;
      inv_edit_ = inv_edit_base_ = now;
      if (inv_edit_.empty()) inv_edit_.emplace_back();
      inv_saved_ = false;
    }
    return;
  }
  int remove = -1;
  for (std::size_t i = 0; i < inv_edit_.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() * 1.3f);
    if (ImGui::InputTextWithHint("##inv", tr("never loses frames, push never blocks..."), &inv_edit_[i])) inv_saved_ = false;
    ImGui::SameLine(0, 4);
    if (ui::icon_button("inv_rm", Icon::Close, tr("Remove this guarantee"))) remove = static_cast<int>(i);
    ImGui::PopID();
  }
  if (remove >= 0) inv_edit_.erase(inv_edit_.begin() + remove);
  if (ui::icon_button("inv_add", Icon::Plus, tr("Add a guarantee"))) inv_edit_.emplace_back();
  std::vector<std::string> cleaned;
  for (const auto& i : inv_edit_) {
    if (!base::trim(i).empty()) cleaned.emplace_back(base::trim(i));
  }
  ImGui::BeginDisabled(cleaned == inv_edit_base_);
  if (ui::primary_button(with_icon(Icon::Check, tr("Check and save")))) {
    std::string id = b.id;
    s_.worker.propose([id, cleaned](const project::Schema& s) { return edit::op_set_invariants(s, id, cleaned); });
    s_.dialog.preview = true;
    inv_saved_ = true;
  }
  ImGui::EndDisabled();
  ui::same_line_if_fits(ui::button_width(tr("Cancel")));
  if (ImGui::Button((tr("Cancel") + std::string("##inv")).c_str())) inv_edit_block_.clear();
}

void Inspector::pins_of(const std::string& block, const std::string& dir, bool group) {
  const fs::path file = block.empty() ? s_.root / "pins.ksl" : s_.root / dir / "pins.ksl";
  const std::string key = block + "|" + std::to_string(marks_.pins_version());
  if (pins_key_ != key) {
    pins_key_ = key;
    pins_shown_.clear();
    if (auto text = base::read_file(file)) {
      if (auto pins = project::parse_pins(*text, file.string())) pins_shown_ = *pins;
    }
  }
  // Every change goes through the schema (checks, limits) and refreshes the pins next to the code.
  auto change = [&](const std::function<VoidResult(const project::Schema&)>& op) {
    auto schema = project::load_schema(s_.root);
    if (!schema) {
      pins_msg_ = schema.error().str();
      return;
    }
    if (auto r = op(*schema); !r) {
      pins_msg_ = r.error().message;
      return;
    }
    (void)edit::write_block_guides(*schema);
    pins_msg_.clear();
    marks_.pins_changed();
  };
  ImGui::PushTextWrapPos(0);
  if (pins_shown_.empty()) {
    ui::muted("%s", tr("None yet"));
  }
  int remove = 0;
  for (const auto& p : pins_shown_) {
    ImGui::PushID(p.n);
    if (pin_edit_ == p.n && pin_edit_block_ == block) {
      ImGui::SetNextItemWidth(-1);
      ImGui::InputText("##pin_edit", &pin_edit_text_);
      if (ImGui::Button(with_icon(Icon::Check, tr("Save")).c_str())) {
        int n = p.n;
        std::string text = pin_edit_text_;
        change([&](const project::Schema& sc) -> VoidResult {
          auto r = project::edit_pin(sc, block, n, text);
          if (!r) return std::unexpected(r.error());
          return {};
        });
        if (pins_msg_.empty()) pin_edit_ = 0;
      }
      ui::same_line_if_fits(ui::button_width(tr("Cancel")));
      if (ImGui::Button(tr("Cancel"))) pin_edit_ = 0;
    } else {
      ImGui::TextColored(theme::col(theme::kYellow), "%s", icon(Icon::Pin));
      ImGui::SameLine();
      ImGui::TextUnformatted(p.text.c_str());
      std::string meta = fmt::format("P{} · {} · {}", p.n, p.by, p.since);
      if (p.nested) meta += std::string(" · ") + tr("also inside");
      if (!p.until.empty()) meta += " · " + fmt::format(fmt::runtime(tr("until {}")), p.until);
      ui::muted("%s", meta.c_str());
      ui::same_line_if_fits(ui::icon_button_width(Icon::Pencil, nullptr) + ui::icon_button_width(Icon::Close, nullptr) + 2);
      if (ui::icon_button("pin_edit", Icon::Pencil, tr("Change the text of this pin"))) {
        pin_edit_ = p.n;
        pin_edit_block_ = block;
        pin_edit_text_ = p.text;
      }
      ImGui::SameLine(0, 2);
      if (ui::icon_button("pin_rm", Icon::Close, tr("Unpin"))) remove = p.n;
    }
    ImGui::PopID();
  }
  if (remove > 0) {
    change([&](const project::Schema& sc) { return project::remove_pin(sc, block, remove); });
  }
  if (pins_shown_.size() < project::kMaxPins) {
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##pin_new", tr("An instruction for the agents"), &pin_new_);
    const float until_w = std::min(ImGui::GetFontSize() * 7, ImGui::GetContentRegionAvail().x);
    if (group) {
      ImGui::Checkbox(tr("also for the blocks inside"), &pin_new_nested_);
      // The field and the button go to the next line together.
      ui::same_line_if_fits(until_w + ImGui::GetStyle().ItemSpacing.x + ui::icon_button_width(Icon::Pin, nullptr));
    }
    ImGui::SetNextItemWidth(until_w);
    ImGui::InputTextWithHint("##pin_until", tr("until T-NNNN"), &pin_new_until_);
    ui::same_line_if_fits(ui::icon_button_width(Icon::Pin, nullptr));
    ImGui::BeginDisabled(base::trim(pin_new_).empty());
    if (ui::icon_button("pin_add", Icon::Pin, tr("Pin it: every agent working here reads it"))) {
      project::PinEntry p;
      p.text = pin_new_;
      p.nested = group && pin_new_nested_;
      p.until = std::string(base::trim(pin_new_until_));
      change([&](const project::Schema& sc) -> VoidResult {
        auto r = project::add_pin(sc, block, p);
        if (!r) return std::unexpected(r.error());
        return {};
      });
      if (pins_msg_.empty()) {
        pin_new_.clear();
        pin_new_until_.clear();
        pin_new_nested_ = false;
      }
    }
    ImGui::EndDisabled();
  }
  if (!pins_msg_.empty()) ImGui::TextColored(theme::col(theme::kRed), "%s", pins_msg_.c_str());
  ImGui::PopTextWrapPos();
}

void Inspector::remarks_of(const std::string& block) {
  const std::string key = block + "|" + std::to_string(marks_.remarks_version());
  if (remarks_key_ != key) {
    remarks_key_ = key;
    remarks_shown_.clear();
    requests_shown_.clear();
    if (auto rs = project::load_remarks(s_.root)) {
      for (auto& r : *rs) {
        if (r.block == block && r.status == "open") remarks_shown_.push_back(std::move(r));
      }
    }
    if (auto qs = project::load_requests(s_.root)) {
      for (auto& q : *qs) {
        if ((q.to == block || q.from == block) && (q.status == "pending" || q.status == "accepted")) requests_shown_.push_back(std::move(q));
      }
    }
  }
  auto done = [&](const VoidResult& r) {
    remarks_msg_ = r ? std::string() : r.error().message;
    marks_.remarks_changed();
  };
  ImGui::PushTextWrapPos(0);
  ui::muted("%s", tr("The AI does not see these"));
  for (const auto& r : remarks_shown_) {
    ImGui::PushID(r.id.c_str());
    ImGui::TextColored(theme::col(theme::kAccentSoft), "%s", icon(Icon::Chat));
    ImGui::SameLine();
    ImGui::TextUnformatted(r.text.c_str());
    ui::muted("%s", fmt::format("{} · {} · {}{}", r.id, r.by, r.created, r.at.empty() ? std::string() : " · " + r.at).c_str());
    for (const auto& t : r.thread) ui::muted("%s", fmt::format("  {} {}: {}", t.date, t.who, t.text).c_str());
    if (remark_reply_id_ == r.id) {
      ImGui::SetNextItemWidth(-1);
      ImGui::InputTextWithHint("##reply", tr("Answer"), &remark_reply_);
      if (ImGui::SmallButton(tr("Send"))) {
        done(project::reply_remark(s_.root, r.id, "me", remark_reply_));
        remark_reply_.clear();
        remark_reply_id_.clear();
      }
      ui::same_line_if_fits(ui::button_width(tr("Cancel")));
      if (ImGui::SmallButton(tr("Cancel"))) remark_reply_id_.clear();
    } else {
      if (ImGui::SmallButton(tr("Answer"))) remark_reply_id_ = r.id;
      ui::same_line_if_fits(ui::button_width(tr("Resolve")));
      if (ImGui::SmallButton(tr("Resolve"))) done(project::reply_remark(s_.root, r.id, "me", "", "resolved"));
      ui::same_line_if_fits(ui::button_width(tr("Dismiss")));
      if (ImGui::SmallButton(tr("Dismiss"))) done(project::reply_remark(s_.root, r.id, "me", "", "dismissed"));
      // The conversions on their own line: the inspector is narrow.
      if (ImGui::SmallButton(tr("To pin"))) {
        if (auto schema = project::load_schema(s_.root)) {
          auto ref = project::remark_to_pin(s_.root, *schema, r.id, "me");
          done(ref ? VoidResult{} : VoidResult(std::unexpected(ref.error())));
          if (ref) {
            (void)edit::write_block_guides(*schema);
            marks_.pins_changed();
          }
        }
      }
      ui::same_line_if_fits(ui::button_width(tr("To ticket")));
      if (ImGui::SmallButton(tr("To ticket"))) {
        auto t = project::remark_to_ticket(s_.root, r.id, "me", false);
        done(t ? VoidResult{} : VoidResult(std::unexpected(t.error())));
      }
    }
    ImGui::PopID();
    ImGui::Spacing();
  }
  for (const auto& q : requests_shown_) {
    ImGui::PushID(q.id.c_str());
    const bool incoming = q.to == block;
    ImGui::TextColored(incoming ? theme::col(theme::kYellow) : theme::col(theme::kTextMuted), "%s", icon(incoming ? Icon::Send : Icon::ArrowUp));
    ImGui::SameLine();
    ImGui::TextUnformatted(q.text.c_str());
    ui::muted("%s", fmt::format("{} · {} · {} → {} · {} · {}", q.id, tr(q.kind.c_str()), q.from, q.to, q.by, tr(q.status.c_str())).c_str());
    for (const auto& l : q.sketch) ui::muted("  %s", l.c_str());
    for (const auto& t : q.thread) ui::muted("%s", fmt::format("  {} {}: {}", t.date, t.who, t.text).c_str());
    if (incoming && q.status == "pending") {
      if (q.kind != "question" && ImGui::SmallButton(tr("Accept"))) {
        auto a = edit::accept_request(s_.root, q.id, "me");
        done(a ? VoidResult{} : VoidResult(std::unexpected(a.error())));
      }
      const float reason_w = std::min(ImGui::GetFontSize() * 12, ImGui::GetContentRegionAvail().x);
      if (q.kind != "question") ui::same_line_if_fits(reason_w);
      ImGui::SetNextItemWidth(reason_w);
      ImGui::InputTextWithHint("##reason", q.kind == "question" ? tr("Answer") : tr("Reason to refuse"), &request_reason_);
      ui::same_line_if_fits(ui::button_width(q.kind == "question" ? tr("Answer") : tr("Refuse")));
      ImGui::BeginDisabled(base::trim(request_reason_).empty());
      if (ImGui::SmallButton(q.kind == "question" ? tr("Answer") : tr("Refuse"))) {
        done(project::reply_request(s_.root, q.id, "me", request_reason_, q.kind == "question" ? "done" : "rejected"));
        request_reason_.clear();
      }
      ImGui::EndDisabled();
    }
    ImGui::PopID();
    ImGui::Spacing();
  }
  // A new remark on this block.
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##remark_new", tr("Leave a remark for the owner of this block..."), &remark_new_);
  ImGui::BeginDisabled(base::trim(remark_new_).empty());
  if (ui::icon_button("remark_add", Icon::Chat, tr("Leave the remark (the AI does not see it)"))) {
    auto r = project::add_remark(s_.root, project::Remark{.block = block, .text = remark_new_});
    done(r ? VoidResult{} : VoidResult(std::unexpected(r.error())));
    if (r) remark_new_.clear();
  }
  ImGui::EndDisabled();
  // A new request from this block to another.
  ImGui::Spacing();
  const float kind_w = std::min(ImGui::GetFontSize() * 8, ImGui::GetContentRegionAvail().x);
  ImGui::SetNextItemWidth(std::min(ImGui::GetFontSize() * 10, ImGui::GetContentRegionAvail().x));
  ImGui::InputTextWithHint("##req_to", tr("to block"), &request_to_);
  ui::same_line_if_fits(kind_w);
  const char* kinds[] = {tr("behaviour"), tr("contract"), tr("question")};
  ImGui::SetNextItemWidth(kind_w);
  ImGui::Combo("##req_kind", &request_kind_, kinds, 3);
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##req_text", tr("What this block needs from it..."), &request_text_);
  if (request_kind_ == 1) {
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##req_sketch", tr("+ fn wanted_function(Arg) -> Result"), &request_sketch_);
  }
  ImGui::BeginDisabled(base::trim(request_text_).empty() || base::trim(request_to_).empty());
  if (ui::icon_button("request_add", Icon::Send, tr("Send the request to the owner of that block"))) {
    project::BlockRequest q{.from = block, .to = std::string(base::trim(request_to_)), .kind = std::array{"behaviour", "contract", "question"}[request_kind_],
                         .text = request_text_};
    if (request_kind_ == 1 && !base::trim(request_sketch_).empty()) q.sketch = {std::string(base::trim(request_sketch_))};
    auto schema = project::load_schema(s_.root);
    if (schema && schema->find(q.to) == nullptr && q.to != "root") {
      remarks_msg_ = fmt::format(fmt::runtime(tr("No block {} in the schema")), q.to);
    } else {
      auto a = project::add_request(s_.root, q);
      done(a ? VoidResult{} : VoidResult(std::unexpected(a.error())));
      if (a) {
        request_text_.clear();
        request_sketch_.clear();
      }
    }
  }
  ImGui::EndDisabled();
  if (!remarks_msg_.empty()) ImGui::TextColored(theme::col(theme::kRed), "%s", remarks_msg_.c_str());
  ImGui::PopTextWrapPos();
}

void Inspector::team_project() {
  ImGui::PushTextWrapPos(0);
  auto team = project::load_team(s_.root);
  if (!team) {
    ImGui::TextColored(theme::col(theme::kRed), "%s", team.error().message.c_str());
  } else if (!team->has_value()) {
    ui::muted("%s", tr("One person"));
    if (ImGui::Button(with_icon(Icon::Agent, tr("Start a team (team.ksl)")).c_str())) {
      project::Team t;
      auto schema = project::load_schema(s_.root);
      t.project = schema && !schema->project.name.empty() ? schema->project.name : s_.root.filename().string();
      auto r = project::save_team(s_.root, t);
      team_msg_ = r ? std::string() : r.error().message;
      marks_.remarks_changed();
    }
  } else {
    const auto& t = **team;
    ui::muted("%s", fmt::format(fmt::runtime(tr("organizer {}")), t.organizer).c_str());
    for (const auto& m : t.members) {
      std::string blocks;
      for (const auto& a : t.assignments) {
        if (a.member == m.name) blocks += (blocks.empty() ? "" : ", ") + a.block;
      }
      ImGui::TextUnformatted(fmt::format("{} {}{}", icon(Icon::Agent), m.name, m.role == "owner" ? "" : std::string(" · ") + tr("observer")).c_str());
      if (!blocks.empty()) {
        ImGui::SameLine();
        ui::muted("%s", blocks.c_str());
      }
    }
    ImGui::SetNextItemWidth(std::min(ImGui::GetFontSize() * 10, ImGui::GetContentRegionAvail().x));
    ImGui::InputTextWithHint("##member_new", tr("member's name"), &team_member_new_);
    ui::same_line_if_fits(ui::button_width(tr("Add member")));
    ImGui::BeginDisabled(base::trim(team_member_new_).empty());
    if (ImGui::SmallButton(tr("Add member"))) {
      auto copy = t;
      const std::string name(base::trim(team_member_new_));
      if (copy.member(name) != nullptr) {
        team_msg_ = name + ": " + tr("a member already");
      } else {
        copy.members.push_back({name, "owner"});
        auto r = project::save_team(s_.root, copy);
        team_msg_ = r ? std::string() : r.error().message;
        if (r) team_member_new_.clear();
      }
      marks_.remarks_changed();
    }
    ImGui::EndDisabled();
  }
  if (!team_msg_.empty()) ImGui::TextColored(theme::col(theme::kRed), "%s", team_msg_.c_str());
  ImGui::PopTextWrapPos();
}

void Inspector::team_block(const std::string& block) {
  if (!marks_.has_owners() && !project::load_team(s_.root).value_or(std::nullopt)) return;  // no team: nothing to show
  auto team = project::load_team(s_.root);
  if (!team || !team->has_value()) return;
  auto t = **team;
  auto schema = project::load_schema(s_.root);
  if (!schema) return;
  ImGui::PushID("team_block");
  ImGui::PushTextWrapPos(0);
  if (const auto* a = t.assignment_of(block)) {
    ImGui::TextColored(theme::col(theme::kAccentSoft), "%s", with_icon(Icon::Agent, fmt::format(fmt::runtime(tr("Assigned to {} (team.ksl)")), a->member)).c_str());
    if (a->block == block) {
      ui::same_line_if_fits(ui::button_width(tr("Take back")));
      if (ImGui::SmallButton(tr("Take back"))) {
        std::erase_if(t.assignments, [&](const project::Assignment& x) { return x.block == block; });
        auto r = project::save_team(s_.root, t);
        team_msg_ = r ? std::string() : r.error().message;
        marks_.remarks_changed();
      }
      // What the member gets: their workspace, as karkas team export makes it.
      if (ImGui::TreeNode(fmt::format(fmt::runtime(tr("What {} gets")), a->member).c_str())) {
        auto bnd = project::boundary_of(*schema, block);
        auto p = project::projection_of(*schema, bnd);
        ui::muted("%s", fmt::format(fmt::runtime(tr("boundary {}: exported {}; relies on {}")), bnd.hash,
                                    bnd.exported.empty() ? "-" : base::join(bnd.exported, ", "), bnd.foreign.empty() ? "-" : base::join(bnd.foreign, ", "))
                            .c_str());
        for (const auto& w : p.write) ImGui::TextUnformatted((std::string(tr("writes")) + "  " + w + "/").c_str());
        for (const auto& f : p.frozen) ImGui::TextColored(theme::col(theme::kYellow), "%s", (std::string(tr("frozen")) + "  " + f + "/").c_str());
        for (const auto& r : p.read) ui::muted("%s", (std::string(tr("reads")) + "  " + r).c_str());
        ImGui::TreePop();
      }
    }
  } else {
    std::vector<std::string> owners;
    for (const auto& m : t.members) {
      if (m.role == "owner") owners.push_back(m.name);
    }
    if (!owners.empty()) {
      team_pick_ = std::clamp(team_pick_, 0, static_cast<int>(owners.size()) - 1);
      ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
      if (ImGui::BeginCombo("##assign_to", owners[static_cast<std::size_t>(team_pick_)].c_str())) {
        for (int i = 0; i < static_cast<int>(owners.size()); ++i) {
          if (ImGui::Selectable(owners[static_cast<std::size_t>(i)].c_str(), i == team_pick_)) team_pick_ = i;
        }
        ImGui::EndCombo();
      }
      ui::same_line_if_fits(ui::button_width(tr("Assign")));
      if (ImGui::SmallButton(tr("Assign"))) {
        VoidResult r;
        if (auto why = project::nested_assign_problem(s_.root, block); !why.empty()) {
          r = std::unexpected(kk::Error{"E13", why, {}});
        } else {
          r = project::assign_block(t, *schema, block, owners[static_cast<std::size_t>(team_pick_)]);
        }
        if (r) r = project::save_team(s_.root, t);
        team_msg_ = r ? std::string() : r.error().message;
        marks_.remarks_changed();
      }
    }
  }
  if (!team_msg_.empty()) ImGui::TextColored(theme::col(theme::kRed), "%s", team_msg_.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopID();
}

void Inspector::draw_empty() {
  if (!s_.settings.show_inspector) return;
  bool open = true;
  if (tiles_.begin(Tile::Inspector, tr("Inspector"), &open, theme::kSideBg, ImVec2(12, 8)) && tiles_.alone() &&
      tiles_.header(Tile::Inspector, tr("Inspector"))) {
    open = false;
  }
  ImGui::End();
  if (!open) {
    s_.settings.show_inspector = false;
    s_.settings_changed();
  }
}

void Inspector::draw(const Model& m) {
  bool open = true;
  bool visible = tiles_.begin(Tile::Inspector, tr("Inspector"), &open, theme::kSideBg, ImVec2(12, 8));
  if (visible && tiles_.alone()) {
    if (tiles_.header(Tile::Inspector, tr("Inspector"))) open = false;
    ImGui::Spacing();
  }
  if (!open) {
    s_.settings.show_inspector = false;
    s_.settings_changed();
  }
  if (!visible) {
    ImGui::End();
    return;
  }
  const auto* b = s_.req.selected.empty() ? nullptr : m.snap->block(s_.req.selected);
  if (b == nullptr) {
    // Overview of the project until a block is selected.
    const auto& snap = *m.snap;
    ImFont* big = theme::icon_font_big();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddText(big, big->FontSize, p0, ImGui::GetColorU32(kFolderColor), icon(Icon::Home));
    ImGui::SetCursorScreenPos(ImVec2(p0.x + big->FontSize + 10, p0.y - 2));
    ImGui::BeginGroup();
    ImGui::TextUnformatted(snap.project.c_str());
    ui::muted("%s", ui::ellipsize_path(s_.root.string(), ImGui::GetContentRegionAvail().x).c_str());
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", s_.root.string().c_str());
    ImGui::EndGroup();
    ImGui::Spacing();
    std::map<std::string, int> kinds, statuses;
    for (const auto& x : snap.blocks) {
      kinds[x.kind]++;
      if (x.kind != "group") statuses[x.status]++;
    }
    if (ui::section((std::string(tr("PROJECT")) + "###proj_over").c_str())) {
      for (const auto& [k, n] : kinds) {
        ImVec4 ic = k == "group" ? kFolderColor : k == "entry" ? kEntryColor : k == "shared" ? kSharedColor : theme::col(theme::kAccentSoft);
        ImGui::TextColored(ic, "%s", icon(s_.notes && k == "leaf" ? Icon::File : kind_icon(k)));
        ImGui::SameLine();
        ui::name_value(tr_kind(k), std::to_string(n));
      }
      ImGui::Spacing();
    }
    if (m.formulas && m.formulas->scope.empty() && m.formulas->marked > 0) {
      const auto title = fmt::format("{} ({}/{})###proj_formulas", tr("PARTS AND FORMULAS"), m.formulas->marked, m.formulas->all);
      if (ui::section(title.c_str())) formulas(m, "");
    }
    if (!s_.notes) {
      marks_.refresh_pins(m);
      const int pins = marks_.pins("");
      if (ui::section(ui::counted(tr("PINNED FOR THE PROJECT"), pins, "###proj_pins").c_str(), pins > 0)) pins_of("", "", true);
      marks_.refresh_remarks(m);
      if (ui::section((std::string(tr("TEAM")) + "###proj_team").c_str(), marks_.has_owners())) team_project();
    }
    if (!s_.notes && !statuses.empty() && ui::section((std::string(tr("STATUSES")) + "###proj_st").c_str())) {
      for (const auto& [st, n] : statuses) {
        ImGui::TextColored(status_color(st), "%s", icon(Icon::Dot));
        ImGui::SameLine(0, 2);
        ui::name_value(tr_status(st), std::to_string(n));
      }
    }
    ImGui::End();
    return;
  }
  if (s_.notes) {  // a note or a topic (ADR 0038)
    note_details(m, *b);
    ImGui::End();
    return;
  }
  // Header: big kind icon in the block's color, name, id.
  auto* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImFont* big = theme::icon_font_big();
  ImVec4 ic = b->kind == "group" ? kFolderColor : b->kind == "entry" ? kEntryColor : b->kind == "shared" ? kSharedColor : s_.color_of(m, b->id);
  dl->AddText(big, big->FontSize, p, ImGui::GetColorU32(ic), icon(kind_icon(b->kind)));
  ImGui::SetCursorScreenPos(ImVec2(p.x + big->FontSize + 10, p.y - 2));
  ImGui::BeginGroup();
  ImGui::PushFont(theme::title_font());
  ImGui::TextUnformatted(ui::ellipsize(project::last_segment(b->id), ImGui::GetContentRegionAvail().x).c_str());
  ImGui::PopFont();
  if (const std::string in = project::parent_id(b->id); !in.empty()) {
    ui::muted("%s", ui::ellipsize(in, ImGui::GetContentRegionAvail().x).c_str());
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", b->id.c_str());
  }
  ImGui::EndGroup();
  ImGui::Spacing();
  ui::badge(tr_kind(b->kind), with_alpha(ic, 0.25f), ic);
  ui::same_line_if_fits(ui::pill_width(tr_status(b->status)), 6);
  ui::status_pill(tr_status(b->status), s_.lit.active.contains(b->id) ? theme::col(theme::kYellow) : status_color(b->status));
  if (!b->thread.empty()) {
    const std::string thread = std::string(tr("thread")) + " " + b->thread;
    ui::same_line_if_fits(ImGui::CalcTextSize(thread.c_str()).x, 10);
    ui::muted("%s", ui::ellipsize(thread, ImGui::GetContentRegionAvail().x).c_str());
  }
  ImGui::Spacing();
  ImGui::PushTextWrapPos(0);
  if (!b->review.empty()) ImGui::TextColored(theme::col(theme::kOrange), "%s", b->review.c_str());
  ImGui::TextUnformatted(b->purpose.c_str());
  ImGui::PopTextWrapPos();
  ImGui::Spacing();
  if (ui::icon_button("in_chat", Icon::Chat, tr("Chat about this block"))) {  // the changes stay inside this block
    s_.ask_about({ChatScope::Kind::Block, b->id});
  }
  if (b->kind == "group") {
    ImGui::SameLine(0, 2);
    if (ui::icon_button("in_enter", Icon::Layers, tr("Enter"))) s_.enter(b->id);
  }
  ImGui::SameLine(0, 2);
  if (ui::icon_button("in_schema", Icon::Schema, tr("Show on the schema"))) s_.go_to(m, b->id);
  ImGui::SameLine(0, 2);
  if (ui::icon_button("in_card", Icon::Card, tr("Open card in editor"))) s_.open_file(b->dir + "/block.ksl");
  ImGui::SameLine(0, 2);
  if (ui::icon_button("in_folder", Icon::Folder, tr("Open folder"))) s_.worker.open_block_folder(b->id);
  ImGui::Spacing();
  ImGui::BeginChild("insp", ImVec2(0, 0), ImGuiChildFlags_None);
  if (ui::section((std::string(tr("CARD")) + "###card").c_str())) card_editor(m, *b);
  auto ports = m.snap->ports_of(b->id);
  if (!ports.empty() && ui::section(ui::counted(tr("PORTS"), ports.size(), "###ports").c_str())) {
    // Names whole, up to half of the width; what is cut is in the tooltip.
    const float half = ImGui::GetContentRegionAvail().x * 0.5f - ImGui::GetFontSize() * 1.6f;
    auto cut = [](const std::string& text, float width, ImU32 color) {
      const std::string shown = ui::ellipsize(text, width);
      ImGui::TextColored(theme::col(color), "%s", shown.c_str());
      return shown != text && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort);
    };
    if (ImGui::BeginTable("ports", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings)) {
      ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed);
      ImGui::TableSetupColumn("signature", ImGuiTableColumnFlags_WidthStretch);
      for (const auto* pr : ports) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImVec4 dc = pr->dir == "in" ? theme::col(theme::kTeal) : pr->dir == "out" ? theme::col(theme::kTextMuted) : theme::col(theme::kPurple);
        ImGui::TextColored(dc, "%s", icon(pr->dir == "fn" ? Icon::Play : Icon::Dot));
        ImGui::SameLine(0, 4);
        if (cut(pr->name, half, theme::kText)) ImGui::SetTooltip("%s", pr->name.c_str());
        ImGui::TableNextColumn();
        ImGui::PushFont(theme::mono_font());
        const bool tip = cut(pr->signature, ImGui::GetContentRegionAvail().x, theme::kTextMuted);
        ImGui::PopFont();
        if (tip) ImGui::SetTooltip("%s", pr->signature.c_str());
      }
      ImGui::EndTable();
    }
  }
  {
    auto it = m.snap->invariants.find(b->id);
    std::size_t n = it != m.snap->invariants.end() ? it->second.size() : 0;
    // Guarantees belong to leaves and shared blocks (3.8): shown (and editable) for them even when none is written yet.
    bool can_have = b->kind == "leaf" || b->kind == "shared";
    if ((n > 0 || can_have) && ui::section(ui::counted(tr("INVARIANTS"), n, "###inv").c_str())) guarantees(m, *b);
  }
  {
    const auto* f = m.formulas && m.formulas->scope == b->id ? m.formulas.get() : nullptr;
    const std::string title = f != nullptr && f->all > 0 ? fmt::format("{} ({}/{})", tr("PARTS AND FORMULAS"), f->marked, f->all) : std::string(tr("PARTS AND FORMULAS"));
    if (ui::section((title + "###formulas").c_str(), f != nullptr && f->marked > 0)) formulas(m, b->id);
  }
  if (!s_.notes) {
    marks_.refresh_pins(m);
    const int pins = marks_.pins(b->id);
    if (ui::section(ui::counted(tr("PINNED"), pins, "###pins").c_str(), pins > 0)) pins_of(b->id, b->dir, b->kind == "group");
    marks_.refresh_remarks(m);
    team_block(b->id);
    const int notes = marks_.remarks(b->id);
    if (ui::section(ui::counted(tr("REMARKS AND REQUESTS"), notes, "###remarks").c_str(), notes > 0)) remarks_of(b->id);
  }
  if (auto it = m.snap->history.find(b->id);
      it != m.snap->history.end() && ui::section(ui::counted(tr("HISTORY"), it->second.size(), "###hist").c_str(), false)) {
    for (const auto& [t, text] : it->second) {
      ImGui::TextColored(theme::col(theme::kAccentSoft), "%s", t.c_str());
      ImGui::SameLine();
      ImGui::TextWrapped("%s", text.c_str());
    }
  }
  if (!m.files.empty() && ui::section(ui::counted(tr("FILES"), m.files.size(), "###files").c_str())) {
    for (const auto& f : m.files) {
      const std::string shown = ui::ellipsize_path(f, ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 2.0f);
      std::string label = with_icon(f.ends_with(".ksl") ? Icon::Card : Icon::Code, shown);
      if (ImGui::Selectable((label + "##" + f).c_str(), s_.req.open_file == f)) s_.open_file(f);
      if (shown != f && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", f.c_str());
    }
  }
  s_.req.agent_view = ui::section((std::string(tr("WHAT THE AGENTS SEE")) + "###view").c_str(), false);
  if (s_.req.agent_view) {
    ImGui::PushFont(theme::mono_font());
    ImGui::TextUnformatted(m.view_text.c_str());
    ImGui::PopFont();
  }
  ImGui::EndChild();
  ImGui::End();
}

// --- inspector ----------------------------------------------------------------------------------------

void Inspector::note_details(const Model& m, const analysis::BlockRow& b) {
  bool topic = b.kind == "group";
  auto* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImFont* big = theme::icon_font_big();
  dl->AddText(big, big->FontSize, p, ImGui::GetColorU32(topic ? kTopicColor : kNoteColor), icon(topic ? Icon::Folder : Icon::File));
  ImGui::SetCursorScreenPos(ImVec2(p.x + big->FontSize + 10, p.y - 2));
  ImGui::BeginGroup();
  ImGui::PushTextWrapPos(0);
  ImGui::TextUnformatted(book_.title(m, b.id).c_str());
  ImGui::PopTextWrapPos();
  // Where it is: the titles of its topics.
  std::string path;
  for (auto id = project::parent_id(b.id); !id.empty(); id = project::parent_id(id)) path = book_.title(m, id) + (path.empty() ? "" : " / " + path);
  ui::muted("%s", (path.empty() ? std::string(tr_kind(b.kind)) : std::string(tr_kind(b.kind)) + " · " + path).c_str());
  ImGui::EndGroup();
  ImGui::Spacing();
  const auto* n = book_.of(m, b.id);
  if (!topic && ui::icon_button("nt_open", Icon::Pencil, tr("Edit the text in a tab"))) book_.open(m, b.id);
  if (topic && ui::icon_button("nt_enter", Icon::Layers, tr("Open this topic"))) s_.enter(b.id);
  ui::same_line_if_fits(ui::icon_button_width(Icon::Card, nullptr), 2);
  if (ui::icon_button("nt_rename", Icon::Card, tr("Change the title (links that name it follow)"))) {
    s_.note_dialog.open = "retitle";
    s_.note_dialog.target = b.id;
    s_.note_dialog.title = b.purpose;
    s_.note_dialog.focus = true;
  }
  ui::same_line_if_fits(ui::icon_button_width(Icon::Folder, nullptr), 2);
  if (ui::icon_button("nt_folder", Icon::Folder, tr("Open folder"))) s_.worker.open_block_folder(b.id);
  ui::same_line_if_fits(ui::icon_button_width(Icon::Trash, nullptr), 2);
  if (ui::icon_button("nt_remove", Icon::Trash, tr("Remove"))) {
    s_.note_dialog.open = "remove";
    s_.note_dialog.target = b.id;
  }
  ui::same_line_if_fits(ui::icon_button_width(Icon::Chat, nullptr), 2);
  if (ui::icon_button("nt_ask", Icon::Chat, tr("Ask about this note"))) {
    s_.chat_scope = {ChatScope::Kind::Block, b.id};
    s_.chat_scope_seen = s_.req.selected;
    s_.shown.chat = true;
    s_.ask.chat_box = true;
  }
  ImGui::Spacing();
  auto link_row = [&](const std::string& id, const char* key) {
    ImGui::PushID(key);
    ImGui::PushID(id.c_str());
    const auto* x = m.snap->block(id);
    bool is_topic = x != nullptr && x->kind == "group";
    ImGui::TextColored(is_topic ? kTopicColor : kNoteColor, "%s", icon(is_topic ? Icon::Folder : Icon::File));
    ImGui::SameLine();
    if (ImGui::Selectable(book_.title(m, id).c_str(), false, ImGuiSelectableFlags_AllowDoubleClick)) {
      if (ImGui::IsMouseDoubleClicked(0) && !is_topic) {
        book_.open(m, id);
      } else {
        s_.go_to(m, id);
      }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", id.c_str());
    ImGui::PopID();
    ImGui::PopID();
  };
  if (topic) {
    auto kids = m.snap->children_of(b.id);
    if (ui::section(fmt::format("{} ({})###nt_kids", tr("IN THIS TOPIC"), kids.size()).c_str())) {
      for (const auto& k : kids) link_row(k, "kid");
      if (kids.empty()) ui::muted("%s", tr("no notes yet: + Note on the toolbar"));
    }
  } else if (ui::section((std::string(tr("TEXT")) + "###nt_text").c_str())) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
    ImGui::BeginChild("nt_text", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders);
    std::string text = n != nullptr ? n->text : "";
    if (base::trim(text).empty()) {
      ui::muted("%s", tr("Nothing written yet"));
    } else if (n->markdown && n->doc) {
      // Markdown rendered (ADR 0040): links go to their notes, a double click edits that place.
      constexpr std::size_t kShownBlocks = 80;
      if (auto click = markdown_view("nt_md", *n->doc, book_.link_kind(m, n->file), kShownBlocks, 0.0f, book_.image_fn(n->file))) {
        if (click->dbl) {
          book_.open(m, b.id);
          s_.ask.note_file = n->file;
          s_.ask.note_line = click->line;
        } else {
          book_.follow(m, n->file, *click, false);
        }
      }
    } else {
      constexpr std::size_t kShown = 4000;
      ImGui::PushTextWrapPos(0);
      ImGui::TextUnformatted(text.size() > kShown ? (base::truncate_utf8(text, kShown) + " …").c_str() : text.c_str());
      ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    if (!(n != nullptr && n->markdown) && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) book_.open(m, b.id);
  }
  // Its [[links]], the ones that name nothing, and the notes that link to it.
  std::vector<std::string> out, in;
  for (const auto& l : m.snap->links) {
    if (l.kind != "ref") continue;
    if (l.src_block == b.id) out.push_back(l.dst_block);
    if (l.dst_block == b.id) in.push_back(l.src_block);
  }
  std::vector<std::string> broken;
  for (const auto& d : m.snap->drift) {
    if (d.block == b.id && d.code == "W08") broken.push_back(d.message);
  }
  if (!topic && ui::section(fmt::format("{} ({})###nt_out", tr("LINKS"), out.size() + broken.size()).c_str())) {
    for (const auto& id : out) link_row(id, "out");
    for (const auto& msg : broken) {
      ImGui::PushTextWrapPos(0);
      ImGui::TextColored(theme::col(theme::kOrange), "%s %s", icon(Icon::Warning), msg.c_str());
      ImGui::PopTextWrapPos();
    }
    if (out.empty() && broken.empty()) ui::muted("%s", tr("None yet"));
  }
  if (ui::section(fmt::format("{} ({})###nt_in", tr("LINKED FROM"), in.size()).c_str())) {
    for (const auto& id : in) link_row(id, "in");
    if (in.empty()) ui::muted("%s", tr("no note links here yet"));
  }
  // Plain words that name a title (ADR 0039): links to suggest, made in one click — no model.
  if (m.req.selected == b.id && !m.mentions.empty() &&
      ui::section(fmt::format("{} ({})###nt_ment", tr("MENTIONS WITHOUT A LINK"), m.mentions.size()).c_str())) {
    for (std::size_t i = 0; i < m.mentions.size(); ++i) {
      const auto& mn = m.mentions[i];
      ImGui::PushID(static_cast<int>(i));
      bool here = mn.src == b.id;  // this note names another one, or another note names this one
      if (ui::icon_button("ment_link", Icon::Link, tr("Make these words a [[link]]"))) s_.worker.link_mention(mn.src, mn.dst);
      ImGui::SameLine();
      ImGui::PushTextWrapPos(0);
      ImGui::TextUnformatted(here ? fmt::format(fmt::runtime(tr("names \"{}\": {}")), book_.title(m, mn.dst), mn.text).c_str()
                                  : fmt::format(fmt::runtime(tr("\"{}\" names it: {}")), book_.title(m, mn.src), mn.text).c_str());
      ImGui::PopTextWrapPos();
      ImGui::PopID();
    }
  }
  if (n != nullptr) {
    ImGui::Spacing();
    ui::muted("%s", n->file.c_str());
  }
}

}  // namespace kk::gui
