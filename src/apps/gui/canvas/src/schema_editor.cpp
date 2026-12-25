#include "schema_editor.hpp"

#include <imgui_node_editor.h>

#include "kk/gui/theme_colors.hpp"

namespace ed = ax::NodeEditor;

namespace kk::gui {

SchemaEditor::SchemaEditor() {
  ed::Config cfg;
  cfg.SettingsName = nullptr;  // positions and sizes live in .karkas/layout (14.2), not imgui.ini
  context_.reset(ed::CreateEditor(&cfg));
  ed::SetCurrentEditor(context_.get());
  auto& st = ed::GetStyle();
  st.NodeRounding = 7.0f;
  st.NodeBorderWidth = 1.0f;
  st.HoveredNodeBorderWidth = 2.0f;
  st.SelectedNodeBorderWidth = 2.0f;
  st.PinRounding = 4.0f;
  st.LinkStrength = 120.0f;
  colors_ = theme::version() + 1;
  use_colors();
  ed::SetCurrentEditor(nullptr);
}

void SchemaEditor::Destroy::operator()(ed::EditorContext* c) const { ed::DestroyEditor(c); }

void SchemaEditor::use_colors() {
  if (colors_ == theme::version()) return;
  colors_ = theme::version();
  auto& st = ed::GetStyle();
  st.Colors[ed::StyleColor_Bg] = theme::col(theme::kEditorBg);
  st.Colors[ed::StyleColor_Grid] = ImColor(0, 0, 0, 0);  // dots instead of lines, drawn by the canvas
  st.Colors[ed::StyleColor_HovNodeBorder] = theme::col(theme::kAccentSoft, 0.55f);
  st.Colors[ed::StyleColor_SelNodeBorder] = theme::col(theme::kAccentSoft);
  st.Colors[ed::StyleColor_HovLinkBorder] = theme::col(theme::kAccentSoft, 0.5f);
  st.Colors[ed::StyleColor_SelLinkBorder] = theme::col(theme::kAccentSoft);
  st.Colors[ed::StyleColor_NodeSelRect] = theme::col(theme::kAccentSoft, 0.12f);
  st.Colors[ed::StyleColor_NodeSelRectBorder] = theme::col(theme::kAccentSoft, 0.5f);
}

OverSchema::OverSchema() {
  ed::Suspend();
  text_.emplace();
}

OverSchema::~OverSchema() {
  text_.reset();
  ed::Resume();
}

}  // namespace kk::gui
