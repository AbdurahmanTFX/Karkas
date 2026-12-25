// Three words are typed, two undone, one brought back, another one typed.
#include <cstdio>
#include <string>

#include "undo.hpp"

int main() {
  undo::History<std::string> text("");
  const auto type = [&text](const std::string& word) {
    text.push(text.state().empty() ? word : text.state() + " " + word);
    std::printf("typed: %s\n", text.state().c_str());
  };
  for (const char* word : {"one", "two", "three"}) type(word);
  std::printf("undo:  %s\n", text.undo().value_or("nothing").c_str());
  std::printf("undo:  %s\n", text.undo().value_or("nothing").c_str());
  std::printf("redo:  %s\n", text.redo().value_or("nothing").c_str());
  type("more");
  std::printf("redo:  %s\n", text.redo().value_or("nothing, what was undone is gone").c_str());
}
