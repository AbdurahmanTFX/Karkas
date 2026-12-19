#pragma once
// The node editor the schema is drawn with: its context and look. Positions and sizes are not its own (14.2).
#include <memory>

namespace ax::NodeEditor {
struct EditorContext;
}  // namespace ax::NodeEditor

namespace kk::gui {

class SchemaEditor {
 public:
  SchemaEditor();

  [[nodiscard]] ax::NodeEditor::EditorContext* get() const { return context_.get(); }
  void use_colors();  // of the palette chosen now; the editor is the current one

 private:
  struct Destroy {
    void operator()(ax::NodeEditor::EditorContext* c) const;
  };
  std::unique_ptr<ax::NodeEditor::EditorContext, Destroy> context_;
  unsigned colors_ = 0;  // theme::version() it was coloured with
};

}  // namespace kk::gui
