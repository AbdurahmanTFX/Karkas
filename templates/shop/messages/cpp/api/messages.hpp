#pragma once
// Says the texts of the program in the language of the user, with values and plurals.
//
// {"en", {{"saved", "Saved {name}"}, {"files.one", "{count} file"}, {"files.other", "{count} files"}}}
// A text with plural forms is one entry a form: one, few, many, other. The value `count` chooses.
#include <map>
#include <string>

namespace messages {

using Texts = std::map<std::string, std::map<std::string, std::string>>;  // language -> key -> text
using Values = std::map<std::string, std::string>;

// "one", "few", "many" or "other". Known: Russian, Ukrainian, Belarusian; every other language as English. For one with other forms
// (Polish, Arabic) add its rule here.
std::string plural_form(const std::string& language, long long count);

class Messages {
 public:
  Messages(std::string language, Texts texts, std::string fallback = "en");
  std::string say(const std::string& key, const Values& values = {}) const;

 private:
  const std::string* text(const std::string& language, const std::string& key, const Values& values) const;

  std::string language_, fallback_;
  Texts texts_;
};

}  // namespace messages
