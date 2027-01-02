// Settings: the account at the library in the internet (docs/adr/0110).
#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <string>

#include "kk/base/text.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/library_account.hpp"
#include "kk/gui/settings_ui.hpp"
#include "kk/gui/settings_window.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"

namespace kk::gui {

namespace {

ImU32 status_color(const std::string& status) {
  if (status == "published") return theme::kGreen;
  return status == "returned" || status == "refused" ? theme::kOrange : 0;
}

template <class... A>
std::string in_words(const char* text, const A&... of) { return fmt::format(fmt::runtime(tr(text)), of...); }

void says(const std::string& text, ImU32 color) {
  if (text.empty()) return;
  ImGui::PushTextWrapPos(0);
  ImGui::TextColored(theme::col(color), "%s", text.c_str());
  ImGui::PopTextWrapPos();
}

}  // namespace

void SettingsWindow::account_page() {
  if (!account_.offered()) {
    ui::muted("%s", tr("The library in the internet is switched off for this project: [shop] library of karkas.toml is empty."));
    return;
  }
  sign_in_rows();
  says(account_.now().error, theme::kOrange);
  if (!account_.who()) return;
  signature_rows();
  sent_rows();
  end_of_account();
}

void SettingsWindow::sign_in_rows() {
  const auto now = account_.now();
  const auto& a = account_.who();
  ui::group_begin(tr("Account"));
  if (now.signs_in) {
    const char* cancel = tr("Cancel");
    ui::row({.name = now.code.empty() ? tr("Asking the library…") : now.code, .note = tr("Say yes on the page in the browser. It has to show this code."),
             .control = ui::button_width(cancel), .icon = Icon::Key});
    if (ImGui::Button(cancel)) account_.stop();
    if (!now.code.empty()) {
      const char* again = tr("Open");
      ui::row({.name = tr("The page did not open"), .control = ui::button_width(again), .icon = Icon::Globe});
      if (ImGui::Button(again)) account_.open_page();
    }
  } else if (!a) {
    const char* in = tr("Sign in");
    ui::row({.name = tr("Nobody is signed in"), .note = tr("The library opens after you sign in."),
             .control = ui::button_width(in), .icon = Icon::User});
    ImGui::BeginDisabled(now.runs);
    if (ImGui::Button(in)) account_.sign_in();
    ImGui::EndDisabled();
  } else {
    const auto from = a->account.starts_with("google:") ? std::string("Google") : a->login.empty() ? std::string("GitHub") : "GitHub: " + a->login;
    const char* out = tr("Sign out");
    ImGui::BeginDisabled(now.runs);
    ui::row({.name = a->called(), .note = from + (a->moderator ? std::string(" · ") + tr("moderator") : ""), .control = ui::button_width(out), .icon = Icon::User});
    if (ImGui::Button(out)) account_.sign_out(false);
    const char* all = tr("Sign out everywhere");
    ui::row({.name = tr("Other computers and browsers"), .note = tr("Ends the sign-in on all of them, here too"), .control = ui::button_width(all), .icon = Icon::Globe});
    if (ImGui::Button(all)) account_.sign_out(true);
    if (a->author.empty()) {
      const char* choose = tr("Choose");
      const float field = ImGui::GetFontSize() * 10;
      ui::row({.name = tr("Name as an author"), .note = tr("Stands before the names of your blocks: ann/steps. It is never changed."),
               .control = field + ui::button_width(choose) + ImGui::GetStyle().ItemSpacing.x, .icon = Icon::Pencil});
      ImGui::SetNextItemWidth(field);
      const bool enter = ImGui::InputText("##author", &author_, ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::SameLine();
      if (ImGui::Button(choose) || enter) account_.choose_author(author_);
    }
    ImGui::EndDisabled();
  }
  ui::group_end();
}

void SettingsWindow::sent_rows() {
  const auto sent = account_.sent();
  if (sent.empty()) return;
  const float refresh = ui::icon_button_width(Icon::Refresh, nullptr);
  const bool runs = account_.now().runs;
  ImGui::BeginDisabled(runs);
  ui::group_title(tr("Blocks you handed in"), 0, refresh);
  if (ui::icon_button("ask_again", Icon::Refresh, tr("Ask the library again"))) account_.ask();
  ui::group_begin("");
  for (const auto& s : sent) {
    const char* back = tr("Withdraw");
    const bool may = s.status == "waiting" || s.status == "returned";
    ImGui::PushID(s.id);
    ui::row({.name = fmt::format("{} {}", s.name, s.version), .note = sent_text(s.status) + (s.remark.empty() ? std::string() : ": " + s.remark),
             .control = may ? ui::button_width(back) : 0.0f, .icon = Icon::Cube, .note_color = status_color(s.status)});
    if (may && ImGui::Button(back)) account_.take_back(s.id);
    ImGui::PopID();
  }
  ui::group_end();
  ImGui::EndDisabled();
}

// For the owner of the library: what moderators approved is tried here once more and signed with the key of this computer (docs/adr/0117).
void SettingsWindow::signature_rows() {
  auto& signature = account_.signature();
  if (!signature.offered()) return;
  const auto& now = signature.now();
  const bool russian = lang() == Lang::Ru;
  ui::group_begin(tr("Signature of the library"));
  if (now.runs) {
    const char* stop = tr("Cancel");
    ui::row({.name = now.signs ? tr("Signing…") : tr("Trying the approved blocks…"), .note = now.signs || now.block.empty() ? now.block : in_words("{}, about a minute a block", now.block), .control = ui::button_width(stop), .icon = Icon::Key});
    if (ImGui::Button(stop)) signature.stop();
    ui::group_end();
    return;
  }
  const char* look = now.looked ? tr("Look again") : tr("Look");
  ui::row({.name = !now.looked ? tr("Approved blocks") : now.waits.blocks.empty() ? tr("Nothing waits for your signature") : tr("Tick what you sign"),
           .note = tr("Nobody gets a block before you sign it. Its tests run here first."), .control = ui::button_width(look), .icon = Icon::Key});
  if (ImGui::Button(look)) signature.look();
  for (const auto& b : now.waits.blocks) {
    const bool holds = b.tests == "hold";
    std::string note = holds ? tr("its tests hold") : b.tests == "fail" ? tr("its tests DO NOT hold") : tr("its tests cannot run apart on this computer");
    note += ", " + (b.before == 0 ? std::string(tr("a new block")) : in_words("after version {}: {} of {} files are others", b.before, b.changed, b.files));
    if (!b.rights.empty()) note += ", " + in_words("it asks for: {}", base::join(b.rights, ", "));
    if (!b.by.empty()) note += ", " + (b.touched.empty() ? in_words("{} adds {}, nothing else is changed", b.by, base::join(b.adds, ", ")) : in_words("{} adds {} AND CHANGED BESIDES: {}", b.by, base::join(b.adds, ", "), base::join(b.touched, ", ")));
    note += ". " + (russian && !b.ru.empty() ? b.ru : b.purpose);  // the least needed last: what does not fit stands in the tooltip
    ImGui::PushID(b.sha256.c_str());
    ui::row({.name = fmt::format("{} {}", b.name, b.version), .note = note, .control = ImGui::GetFrameHeight(), .icon = Icon::Cube, .note_color = holds && b.touched.empty() ? 0 : theme::kOrange});
    bool on = signature.ticked.contains(b.sha256);
    if (ImGui::Checkbox("##yes", &on)) on ? static_cast<void>(signature.ticked.insert(b.sha256)) : static_cast<void>(signature.ticked.erase(b.sha256));
    ImGui::PopID();
  }
  if (const auto n = signature.ticked.size(); n > 0) {
    const auto sign = n == 1 ? std::string(tr("Sign one block")) : in_words("Sign {} blocks", n);
    ui::row({.name = tr("Everybody gets them after that"), .note = tr("A version that is signed cannot be changed, only withdrawn."), .control = ui::button_width(sign.c_str()), .icon = Icon::Check});
    if (ImGui::Button(sign.c_str())) signature.sign();
  }
  ui::group_end();
  if (!now.done.empty()) says(in_words("In the library now: {}", base::join(now.done, ", ")), theme::kGreen);
  for (const auto& l : now.waits.left) says(in_words("Not signed: {}", l), theme::kOrange);
  says(now.error, theme::kOrange);
}

// Everything of the person that is not published goes; confirmed by writing the name, not by one click.
void SettingsWindow::end_of_account() {
  const auto called = account_.who()->called();
  ui::group_begin(tr("Delete the account"));
  const float w = ui::row_free_begin();
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
  ui::muted("%s", tr("The library forgets the account, every sign-in and the blocks that are not published. Published blocks stay under the name of their author: others have taken them."));
  ImGui::TextUnformatted(fmt::format(fmt::runtime(tr("Write {} to confirm")), called).c_str());
  ImGui::PopTextWrapPos();
  const char* end = tr("Delete for good");
  ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 6, std::min(w - ui::button_width(end) - ImGui::GetStyle().ItemSpacing.x, ImGui::GetFontSize() * 16)));
  ImGui::InputText("##forget", &forget_);
  ui::same_line_if_fits(ui::button_width(end));
  ImGui::BeginDisabled(forget_ != called || account_.now().runs);
  ImGui::PushStyleColor(ImGuiCol_Text, theme::col(theme::kRed));
  if (ImGui::Button(end)) {
    account_.forget(forget_);
    forget_.clear();
  }
  ImGui::PopStyleColor();
  ImGui::EndDisabled();
  ui::row_free_end();
  ui::group_end();
}

}  // namespace kk::gui
