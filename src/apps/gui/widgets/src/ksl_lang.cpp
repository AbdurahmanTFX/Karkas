#include "kk/gui/ksl_lang.hpp"

namespace kk::gui {

namespace {

// One call is for the start of a line, the next one for what is left after its first word.
bool tokenize(const char* begin, const char* end, const char*& token_begin, const char*& token_end, TextEditor::PaletteIndex& color) {
  using Pal = TextEditor::PaletteIndex;
  if (begin == end) return false;
  token_begin = begin;
  token_end = end;
  if (*begin == '#') {
    color = Pal::Comment;
  } else if (*begin == ' ' || *begin == '\t') {
    color = Pal::Default;
  } else {
    color = *begin == '@' ? Pal::Preprocessor : Pal::Keyword;
    for (token_end = begin; token_end != end && *token_end != ' ' && *token_end != '\t';) ++token_end;
  }
  return true;
}

}  // namespace

const TextEditor::LanguageDefinition& ksl_language() {
  static const TextEditor::LanguageDefinition def = [] {
    TextEditor::LanguageDefinition d;
    d.mName = "KSL";
    d.mTokenize = &tokenize;
    // No block comments and no preprocessor lines of a programming language.
    d.mCommentStart = "\x01\x02";
    d.mCommentEnd = "\x02\x01";
    d.mSingleLineComment = "";
    d.mPreprocChar = '\x01';
    d.mAutoIndentation = true;
    d.mCaseSensitive = true;
    return d;
  }();
  return def;
}

}  // namespace kk::gui
