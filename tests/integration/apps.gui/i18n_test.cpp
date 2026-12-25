// Every interface text of karkas-gui, in whatever block it stands, has a Russian translation.
#include <doctest/doctest.h>

#include <filesystem>
#include <regex>
#include <string>

#include "kk/base/paths.hpp"
#include "kk/gui/chat.hpp"
#include "kk/gui/i18n.hpp"

using namespace kk::gui;

TEST_CASE("every tr()/title() text in the GUI sources has a Russian translation") {
  set_lang(Lang::Ru);
  // tr("...") / title("...") with one or more adjacent literals ("a" "b" → "ab"), say("... {}", what stands there).
  std::regex call(R"re(\b(?:(?:tr|title)\(((?:\s*"(?:[^"\\]|\\.)*")+)\s*\)|say\(((?:\s*"(?:[^"\\]|\\.)*")+)\s*,))re");
  std::regex literal(R"re("((?:[^"\\]|\\.)*)")re");
  auto unescape = [](const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
      if (s[i] == '\\' && i + 1 < s.size()) ++i;
      out += s[i];
    }
    return out;
  };
  int checked = 0;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(KK_GUI_SOURCES)) {
    const auto& path = entry.path();
    const auto ext = path.extension();
    if (!entry.is_regular_file() || (ext != ".cpp" && ext != ".hpp") || path.string().contains("/tests/")) continue;
    auto text = kk::base::read_file(path);
    REQUIRE(text);
    for (std::sregex_iterator it(text->begin(), text->end(), call), end; it != end; ++it) {
      std::string lits = (*it)[1].matched ? (*it)[1].str() : (*it)[2].str();
      std::string en;
      for (std::sregex_iterator l(lits.begin(), lits.end(), literal), le; l != le; ++l) en += unescape((*l)[1].str());
      INFO(path.filename().string() << ": " << en);
      CHECK(std::string(tr(en.c_str())) != en);
      ++checked;
    }
  }
  CHECK(checked > 60);
  set_lang(Lang::En);
  CHECK(std::string(tr("Settings")) == "Settings");
}

TEST_CASE("a chat message with a part filled in is translated, the part kept (ADR 0076)") {
  set_lang(Lang::Ru);
  for (const char* f : kFilledMessages) {
    INFO(f);
    CHECK(std::string(tr(f)) != f);
  }
  CHECK(tr_filled("Antigravity starts and answers the waiting agents", kStartsMsg) ==
        "Antigravity запускается и отвечает ждущим агентам");
  CHECK(tr_filled("Claude Code, OpenCode start and answer the waiting agents", kStartMsg) ==
        "Claude Code, OpenCode запускаются и отвечают ждущим агентам");
  CHECK(tr_filled("the agents wait for Cursor: tell it there: serve the karkas agents", kWaitForMsg) ==
        "Агенты ждут Cursor: скажите ему там: serve the karkas agents");
  // A part with braces stays as it is; a text of another message is not this one.
  CHECK(tr_filled("{x} starts and answers the waiting agents", kStartsMsg) == "{x} запускается и отвечает ждущим агентам");
  CHECK(tr_filled("no agent waits for an answer now", kStartsMsg).empty());
  CHECK(tr_filled(" starts and answers the waiting agents", kStartsMsg).empty());  // nothing filled in
  set_lang(Lang::En);
  CHECK(tr_filled("Antigravity starts and answers the waiting agents", kStartsMsg) ==
        "Antigravity starts and answers the waiting agents");
}
