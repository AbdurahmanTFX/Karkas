// Window titles, words of the cards and language codes.
#include <doctest/doctest.h>

#include <string>

#include "kk/gui/i18n.hpp"

using namespace kk::gui;

TEST_CASE("window titles keep a language-independent id") {
  set_lang(Lang::Ru);
  CHECK(title("Blocks") == "Блоки###Blocks");
  CHECK(std::string(tr_status("passing")) == "проходит");
  set_lang(Lang::En);
  CHECK(title("Blocks") == "Blocks###Blocks");
  CHECK(std::string(tr_kind("leaf")) == "leaf");
}

TEST_CASE("language codes") {
  CHECK(lang_from_code("ru_RU.UTF-8") == Lang::Ru);
  CHECK(lang_from_code("en_US.UTF-8") == Lang::En);
  CHECK(lang_from_code("C") == Lang::En);
}
