#include <doctest/doctest.h>

#include "validator.hpp"

namespace {

using validator::Field;
using Problems = std::vector<validator::Problem>;

Field field(std::string name, Field::Kind kind, std::optional<double> least = {}, std::optional<double> most = {}) {
  Field f;
  f.name = std::move(name);
  f.kind = kind;
  f.least = least;
  f.most = most;
  return f;
}

validator::Validator users() {
  auto mail = field("mail", Field::Kind::Text);
  mail.required = false;
  mail.test = [](const std::string& text) { return text.find('@') != std::string::npos; };
  return validator::Validator({field("name", Field::Kind::Text, 1, 5), field("age", Field::Kind::Whole, 0, 150),
                               field("height", Field::Kind::Number, 0.5, 2.5), field("news", Field::Kind::YesNo), mail});
}

validator::Record ann() { return {{"name", "Ann"}, {"age", "30"}, {"height", "1.7"}, {"news", "false"}, {"mail", "a@b"}}; }

std::string code(const std::string& name, const std::string& value) {
  auto r = ann();
  r[name] = value;
  const auto p = users().check(r);
  return p.empty() ? "" : p[0].code;
}

}  // namespace

TEST_CASE("validator.G1 a right record passes") {
  CHECK(users().check(ann()).empty());
  CHECK(code("news", "true") == "");
}

TEST_CASE("validator.G1 limits hold to the last value") {
  CHECK(code("age", "0") == "");
  CHECK(code("age", "-1") == "small");
  CHECK(code("age", "150") == "");
  CHECK(code("age", "151") == "large");
  CHECK(code("height", "2.5") == "");
  CHECK(code("height", "2.51") == "large");
  CHECK(code("name", "") == "small");
  CHECK(code("name", "Алиса") == "");  // letters are counted, not bytes
  CHECK(code("name", "Alisia") == "large");
}

TEST_CASE("validator.G1 a value of another kind is refused") {
  CHECK(code("age", "30.5") == "kind");
  CHECK(code("age", "30x") == "kind");
  CHECK(code("age", "") == "kind");
  CHECK(code("height", "nan") == "kind");
  CHECK(code("height", "tall") == "kind");
  CHECK(code("news", "1") == "kind");
}

TEST_CASE("validator.G1 a test of our own decides") {
  CHECK(code("mail", "nowhere") == "form");
}

TEST_CASE("validator.G2 everything that is wrong is told at once") {
  const auto problems = users().check({{"name", "Ann"}, {"age", "200"}, {"height", "x"}, {"mail", "?"}});
  CHECK(problems == Problems{{"age", "large"}, {"height", "kind"}, {"news", "missing"}, {"mail", "form"}});
}

TEST_CASE("validator.G2 a missing field is told when it is required") {
  auto r = ann();
  r.erase("mail");
  CHECK(users().check(r).empty());
  r.erase("age");
  CHECK(users().check(r) == Problems{{"age", "missing"}});
}

TEST_CASE("validator.G3 a field nobody described is refused") {
  auto r = ann();
  r["admin"] = "true";
  CHECK(users().check(r) == Problems{{"admin", "unknown"}});
}
