// The same messages in two languages; Russian lacks one of them.
#include <cstdio>
#include <string>

#include "messages.hpp"

int main() {
  const messages::Texts texts = {
      {"en", {{"hello", "Hello, {name}!"}, {"files.one", "{count} file"}, {"files.other", "{count} files"}, {"beta", "A trial version"}}},
      {"ru", {{"hello", "Привет, {name}!"}, {"files.one", "{count} файл"}, {"files.few", "{count} файла"}, {"files.many", "{count} файлов"}}}};
  for (const char* language : {"en", "ru"}) {
    const messages::Messages say(language, texts);
    std::puts(say.say("hello", {{"name", "{Ann}"}}).c_str());
    for (const int count : {1, 2, 5, 21}) std::printf("%s; ", say.say("files", {{"count", std::to_string(count)}}).c_str());
    std::printf("\n%s / %s\n", say.say("beta").c_str(), say.say("nobody.has.it").c_str());
  }
}
