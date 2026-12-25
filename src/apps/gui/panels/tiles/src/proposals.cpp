#include "kk/gui/proposals.hpp"

#include <imgui.h>

#include <string>

#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

void proposal_buttons(State& s, const Model* m, const std::string& id) {
  bool pending = false;
  if (m != nullptr) {
    for (const auto& p : m->proposals) pending |= p.id == id && p.status == "pending";
  }
  ImGui::PushID(id.c_str());
  if (ui::icon_button("show_p", Icon::Eye, tr("Show what the proposal changes, note by note"), false, id.c_str())) {
    s.shown.side = SideView::Changes;
    s.settings.show_side = true;
    s.req.change = id;
  }
  if (pending) {
    ui::same_line_if_fits(ui::icon_button_width(Icon::Check, tr("Approve")), 4);
    if (ui::icon_button("approve_p", Icon::Check, tr("Approve: the notes are written"), false, tr("Approve"))) s.worker.approve_proposal(id);
    ui::same_line_if_fits(ui::icon_button_width(Icon::Close, tr("Reject")), 4);
    if (ui::icon_button("reject_p", Icon::Close, tr("Reject"), false, tr("Reject"))) s.worker.reject_proposal(id);
  }
  ImGui::PopID();
}

}  // namespace kk::gui
