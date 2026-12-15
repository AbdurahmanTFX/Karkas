// What Ctrl+K finds (palette.hpp, ADR 0071).
#include <doctest/doctest.h>

#include "palette.hpp"

using namespace kk::gui;
using Kind = PaletteItem::Kind;

namespace {
std::vector<std::string> find(std::string_view q, const std::vector<PaletteItem>& items, std::size_t limit = 10) {
  std::vector<std::string> out;
  for (auto i : palette_find(q, items, limit)) out.push_back(items[i].text);
  return out;
}
const std::vector<PaletteItem> kItems = {
    {Kind::Command, "Run the tests", "", "", 0, "test"},
    {Kind::Command, "Настройки", "", "Ctrl+,", 0, "settings"},
    {Kind::Block, "dsp.mix", "mix tracks with a gain", "", 0, "dsp.mix"},
    {Kind::Block, "dsp.mixer_state", "state of the mixer", "", 0, "dsp.mixer_state"},
    {Kind::Block, "io.remix", "reads a file", "", 0, "io.remix"},
};
}  // namespace

TEST_CASE("palette: nothing typed shows the commands in their order") {
  CHECK(find("", kItems) == std::vector<std::string>{"Run the tests", "Настройки"});
  CHECK(find("  ", kItems, 1) == std::vector<std::string>{"Run the tests"});
}

TEST_CASE("palette: a whole word beats the start of a word, that the middle") {
  CHECK(find("mix", kItems) == std::vector<std::string>{"dsp.mix", "dsp.mixer_state", "io.remix"});
}

TEST_CASE("palette: every word has to fit, the detail counts for less") {
  CHECK(find("mix gain", kItems) == std::vector<std::string>{"dsp.mix"});
  CHECK(find("file", kItems) == std::vector<std::string>{"io.remix"});
  CHECK(find("mix nothing", kItems).empty());
}

TEST_CASE("palette: case does not matter in any language, letters in order are enough") {
  CHECK(find("НАСТ", kItems) == std::vector<std::string>{"Настройки"});
  CHECK(find("mxst", kItems) == std::vector<std::string>{"dsp.mixer_state"});
  CHECK(palette_score("zzz", "dsp.mix") == 0);
}
