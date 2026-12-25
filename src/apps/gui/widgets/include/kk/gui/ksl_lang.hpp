#pragma once
// KSL cards in a tab (ADR 0073): a language definition of ImGuiColorTextEdit that colors a card as the inspector does:
// the record, the first word of a line, comments.
#include <cstdint>  // TextEditor.h uses uint8_t
#include <TextEditor.h>

namespace kk::gui {

const TextEditor::LanguageDefinition& ksl_language();

}  // namespace kk::gui
