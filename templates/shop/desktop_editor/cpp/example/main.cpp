// A note is written, one change is taken back, the note is saved; then the program starts anew and finds it all.
// The blocks of the kit at work together: undo, save_file, settings, messages, search_index and event_bus.
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "event_bus.hpp"
#include "messages.hpp"
#include "save_file.hpp"
#include "search_index.hpp"
#include "settings.hpp"
#include "undo.hpp"

namespace fs = std::filesystem;

namespace {

const messages::Texts kTexts = {
    {"en", {{"saved.one", "{name} is saved: {count} word"}, {"saved.other", "{name} is saved: {count} words"}}},
    {"ru", {{"saved.one", "{name}: сохранено {count} слово"}, {"saved.few", "{name}: сохранено {count} слова"}, {"saved.many", "{name}: сохранено {count} слов"}}},
};

struct Note {
  std::string name, text;
};

std::size_t words(const std::string& text) {
  std::istringstream in(text);
  return static_cast<std::size_t>(std::distance(std::istream_iterator<std::string>(in), {}));
}

class Editor {
 public:
  explicit Editor(fs::path folder)
      : options({{"language", {"en", [](const std::string& language) { return kTexts.contains(language); }}}, {"steps_back", {"100", {}}}}), folder_(std::move(folder)) {
    options.load(save_file::load(folder_ / "settings.txt").value_or(""));
    told_.on("saved", [this](const Note& note) { index.add(note.name, note.text); });
    told_.on("saved", [this](const Note& note) {
      status = messages::Messages(options.get("language"), kTexts).say("saved", {{"name", note.name}, {"count", std::to_string(words(note.text))}});
    });
  }

  undo::History<std::string> open(const std::string& name) {
    const auto text = save_file::load(folder_ / name).value_or("");
    index.add(name, text);
    return undo::History<std::string>(text, std::stoul(options.get("steps_back")));
  }

  void save(const std::string& name, const undo::History<std::string>& document) {
    save_file::save(folder_ / name, document.state());
    told_.emit("saved", {name, document.state()});
  }

  void choose(const std::string& setting, const std::string& value) {
    if (options.set(setting, value)) save_file::save(folder_ / "settings.txt", options.save());
  }

  settings::Settings options;
  search_index::SearchIndex<std::string> index;
  std::string status;

 private:
  fs::path folder_;
  event_bus::EventBus<Note> told_;
};

}  // namespace

int main() {
  const auto folder = fs::temp_directory_path() / ("editor_example_" + std::to_string(std::random_device{}()));
  fs::create_directories(folder);
  Editor editor(folder);
  editor.choose("language", "ru");
  editor.choose("language", "xx");  // nobody has these texts: it stays
  auto note = editor.open("shopping");
  for (const char* text : {"Buy butter", "Buy butter and bread", "Buy butter and bread and tea"}) note.push(text);
  std::vector<std::pair<std::string, std::size_t>> said;  // the status, notes with "tea"
  for (const bool back : {false, true}) {
    if (back) note.undo();
    editor.save("shopping", note);
    std::puts(editor.status.c_str());
    said.emplace_back(editor.status, editor.index.find("tea").size());
  }

  Editor again(folder);
  const auto text = again.open("shopping").state();
  const auto bread = again.index.find("bre"), tea = again.index.find("tea");
  fs::remove_all(folder);
  std::printf("after a new start: '%s', language %s, 'bre' is in %zu note, 'tea' in %zu\n", text.c_str(), again.options.get("language").c_str(), bread.size(), tea.size());
  const std::vector<std::pair<std::string, std::size_t>> expected = {{"shopping: сохранено 6 слов", 1}, {"shopping: сохранено 4 слова", 0}};
  if (said == expected && text == "Buy butter and bread" && again.options.get("language") == "ru" && bread == std::vector<std::string>{"shopping"} && tea.empty()) return 0;
  std::puts("these blocks do not fit together");
  return 1;
}
