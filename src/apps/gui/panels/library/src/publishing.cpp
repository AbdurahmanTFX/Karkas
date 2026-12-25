// From one's own blocks to the library of all (docs/adr/0113): a program says what the block lacks, a moderator reads what was handed in.
#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <string>

#include "kk/base/text.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/shop/rules.hpp"
#include "library.hpp"
#include "node_look.hpp"

namespace kk::gui {

// Everything that has to be there before a moderator gets it, the first thing that is missing with the way to it.
bool Library::ready_to_send(const shop::Node& n) {
  const auto muted = theme::col(theme::kTextMuted), orange = theme::col(theme::kOrange);
  if (lacks_.first != &n) lacks_ = {&n, shop::lacking(*seen_, n)};
  const auto& who = account_.who();
  if (!who) {
    wrapped(tr("Sign in to the library to hand it in"), muted);
    if (!account_.now().signs_in && ImGui::Button(with_icon(Icon::User, tr("Sign in")).c_str())) account_.sign_in();
    return false;
  }
  if (who->author.empty()) {
    wrapped(tr("Choose your name as an author first: it stands before the names of your blocks"), muted);
    if (ImGui::Button(with_icon(Icon::Gear, tr("To the account")).c_str())) s_.open_settings(true, SettingsPage::Account);
    return false;
  }
  if (n.author != who->author) lacks_.second.erase(std::ranges::remove_if(lacks_.second, [](const auto& l) { return l.starts_with("no author"); }).begin(), lacks_.second.end());
  if (n.author != who->author) wrapped(say("Its card (node.ksl) has to say: by {}", who->author), orange);
  if (!lacks_.second.empty()) {
    constexpr std::size_t kShown = 6;
    wrapped(tr("It still lacks:"), muted);
    for (std::size_t i = 0; i < std::min(kShown, lacks_.second.size()); ++i) wrapped("· " + lacks_.second[i], orange);
    if (lacks_.second.size() > kShown) wrapped(say("and {} more: karkas shop check {}", lacks_.second.size() - kShown, n.id), muted);
  }
  return n.author == who->author && lacks_.second.empty();
}

void Library::publishing(const shop::Node& n) {
  if (n.online || !n.block || !account_.offered()) return;
  heading(tr("For everybody"));
  const auto& sent = account_.sent();
  const auto last = std::ranges::find_if(sent, [&](const auto& s) { return s.name.ends_with("/" + n.id) && s.version == n.version && s.status != "taken_back"; });
  if (last != sent.end()) {
    wrapped(fmt::format("{} {}: {}", last->name, last->version, sent_text(last->status)), theme::col(last->status == "returned" || last->status == "refused" ? theme::kOrange : theme::kTextMuted));
    if (!last->remark.empty()) wrapped(last->remark, theme::col(theme::kText));
    if (last->status != "returned") return;  // the same version comes again only then
  }
  if (ready_to_send(n)) {
    ImGui::Checkbox(tr("The code is mine or I may give it away, under the MIT license"), &agreed_);
    ImGui::BeginDisabled(!agreed_ || account_.now().runs);
    if (ImGui::Button(with_icon(Icon::Send, tr("Hand it in to the moderator")).c_str())) {
      account_.hand_in(n.id);
      handing_ = true;
    }
    ImGui::EndDisabled();
    ui::hand_on_hover();
  }
  const auto& now = account_.now();
  if (now.runs && !now.signs_in) wrapped(tr("Asking the library…"), theme::col(theme::kTextMuted));
  if (handing_ && !now.runs && !now.error.empty()) wrapped(now.error, theme::col(theme::kRed));
}

}  // namespace kk::gui
