#include <doctest/doctest.h>

#include "messages.hpp"

namespace {

const messages::Texts kTexts = {
    {"en", {{"saved", "Saved {name} in {folder}"}, {"bye", "Goodbye"}, {"files.one", "{count} file"}, {"files.other", "{count} files"}}},
    {"ru", {{"saved", "{name} сохранён в {folder}"}, {"files.one", "{count} файл"}, {"files.few", "{count} файла"}, {"files.many", "{count} файлов"}}},
};

std::string files(const char* language, long long n) { return messages::Messages(language, kTexts).say("files", {{"count", std::to_string(n)}}); }

}  // namespace

TEST_CASE("messages.G1 a text comes with its values") {
  const messages::Values values = {{"name", "a.txt"}, {"folder", "docs"}};
  CHECK(messages::Messages("en", kTexts).say("saved", values) == "Saved a.txt in docs");
  CHECK(messages::Messages("ru", kTexts).say("saved", values) == "a.txt сохранён в docs");
}

TEST_CASE("messages.G1 a value is not read as a text") {
  CHECK(messages::Messages("en", kTexts).say("saved", {{"name", "{folder}"}, {"folder", "{name}"}}) == "Saved {folder} in {name}");
}

TEST_CASE("messages.G1 a place without a value stays") {
  CHECK(messages::Messages("en", kTexts).say("saved", {{"name", "a"}}) == "Saved a in {folder}");
  CHECK(messages::Messages("en", {{"en", {{"open", "a { b"}}}}).say("open", {{"b", "c"}}) == "a { b");
}

TEST_CASE("messages.G2 a text the language lacks comes in the fallback one") {
  CHECK(messages::Messages("ru", kTexts).say("bye") == "Goodbye");
  CHECK(messages::Messages("de", kTexts).say("bye") == "Goodbye");
  CHECK(messages::Messages("de", kTexts, "ru").say("saved") == "{name} сохранён в {folder}");
}

TEST_CASE("messages.G2 a text nobody has comes as its key") {
  CHECK(messages::Messages("ru", kTexts).say("missing") == "missing");
  CHECK(messages::Messages("ru", kTexts).say("files") == "files");  // which form is meant?
}

TEST_CASE("messages.G3 the plural forms of English") {
  CHECK(files("en", 1) == "1 file");
  for (const long long n : {0, 2, 11, 21, 101}) CHECK(files("en", n) == std::to_string(n) + " files");
}

TEST_CASE("messages.G3 a number that is not whole has the form of its language too") {
  CHECK(messages::Messages("en", kTexts).say("files", {{"count", "1.5"}}) == "1.5 files");
  const messages::Texts texts = {{"ru", {{"files.one", "{count} файл"}, {"files.other", "{count} файла"}}}};
  CHECK(messages::Messages("ru", texts).say("files", {{"count", "1.5"}}) == "1.5 файла");
}

TEST_CASE("messages.G3 the plural forms of Russian") {
  for (const long long n : {1, 21, 101}) CHECK(files("ru", n) == std::to_string(n) + " файл");
  for (const long long n : {2, 4, 22, 104}) CHECK(files("ru", n) == std::to_string(n) + " файла");
  for (const long long n : {0, 5, 11, 12, 14, 20, 111, 112, 114}) CHECK(files("ru", n) == std::to_string(n) + " файлов");
  CHECK(messages::plural_form("ru", -3) == "few");
}
