// A form that is right and one with five things wrong.
#include <cstdio>
#include <string>

#include "validator.hpp"

int main() {
  using Kind = validator::Field::Kind;
  const validator::Validator form({{.name = "name", .kind = Kind::Text, .least = 1, .most = 20, .test = {}},
                                   {.name = "age", .kind = Kind::Whole, .least = 0, .most = 150, .test = {}},
                                   {.name = "mail", .kind = Kind::Text, .least = {}, .most = {}, .test = [](const std::string& mail) { return mail.find('@') != std::string::npos; }},
                                   {.name = "news", .kind = Kind::YesNo, .required = false, .least = {}, .most = {}, .test = {}}});
  std::printf("right: %zu problems\n", form.check({{"name", "Ann"}, {"age", "30"}, {"mail", "ann@example.org"}}).size());
  for (const auto& p : form.check({{"name", ""}, {"age", "200"}, {"mail", "nowhere"}, {"news", "maybe"}, {"admin", "true"}})) {
    std::printf("  %s: %s\n", p.field.c_str(), p.code.c_str());
  }
}
