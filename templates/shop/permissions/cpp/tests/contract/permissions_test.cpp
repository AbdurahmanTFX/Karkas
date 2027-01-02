#include <doctest/doctest.h>

#include "permissions.hpp"

using permissions::Permissions;

TEST_CASE("permissions.G1 a role may do what was granted to it") {
  Permissions p;
  p.grant("editor", "notes.edit");
  CHECK(p.can("editor", "notes.edit"));
  CHECK_FALSE(p.can("editor", "notes.delete"));
  CHECK_FALSE(p.can("reader", "notes.edit"));
}

TEST_CASE("permissions.G1 a role may do what the roles it includes may do") {
  Permissions p;
  p.grant("reader", "notes.read");
  p.grant("editor", "notes.edit");
  p.grant("editor", "notes.move");
  CHECK(p.include("editor", "reader"));
  CHECK(p.include("ann", "editor"));
  CHECK(p.can("ann", "notes.read"));
  CHECK(p.can("ann", "notes.edit"));
  CHECK_FALSE(p.can("reader", "notes.edit"));
  CHECK_FALSE(p.can("ann", "users.edit"));
}

TEST_CASE("permissions.G1 a star stands for everything under a name") {
  Permissions p;
  p.grant("editor", "notes.*");
  p.grant("admin", "*");
  CHECK(p.can("editor", "notes.edit"));
  CHECK(p.can("editor", "notes.tags.add"));
  CHECK_FALSE(p.can("editor", "users.edit"));
  CHECK(p.can("admin", "users.edit"));
}

TEST_CASE("permissions.G1 what was taken back is not allowed any more") {
  Permissions p;
  p.grant("editor", "notes.edit");
  CHECK(p.revoke("editor", "notes.edit"));
  CHECK_FALSE(p.revoke("editor", "notes.edit"));
  CHECK_FALSE(p.revoke("nobody", "notes.edit"));
  CHECK_FALSE(p.can("editor", "notes.edit"));
}

TEST_CASE("permissions.G1 a role that was taken out counts no more") {
  Permissions p;
  p.grant("reader", "notes.read");
  p.grant("editor", "notes.edit");
  p.include("editor", "reader");
  p.include("ann", "editor");
  CHECK_FALSE(p.exclude("ann", "reader"));  // ann has it only through editor
  CHECK(p.can("ann", "notes.read"));
  CHECK(p.exclude("ann", "editor"));
  CHECK_FALSE(p.exclude("ann", "editor"));
  CHECK_FALSE(p.exclude("nobody", "editor"));
  CHECK_FALSE(p.can("ann", "notes.edit"));
  CHECK_FALSE(p.can("ann", "notes.read"));
  CHECK(p.can("editor", "notes.read"));
  CHECK(p.include("editor", "ann"));  // no circle any more
}

TEST_CASE("permissions.G2 what nobody named is refused") {
  Permissions p;
  CHECK_FALSE(p.can("editor", "notes.edit"));
  p.grant("editor", "notes.edit");
  CHECK_FALSE(p.can("", "notes.edit"));
  CHECK_FALSE(p.can("editor", ""));
}

TEST_CASE("permissions.G2 a name that only begins alike is refused") {
  Permissions p;
  p.grant("editor", "notes.*");
  CHECK_FALSE(p.can("editor", "notesbook.edit"));
  CHECK_FALSE(p.can("editor", "notes"));
  CHECK_FALSE(p.can("editors", "notes.edit"));
}

TEST_CASE("permissions.G3 two roles do not include each other") {
  Permissions p;
  CHECK(p.include("a", "b"));
  CHECK(p.include("b", "c"));
  CHECK_FALSE(p.include("b", "a"));
  CHECK_FALSE(p.include("c", "a"));
  CHECK_FALSE(p.include("a", "a"));
  p.grant("a", "x");
  CHECK_FALSE(p.can("c", "x"));
  CHECK(p.include("a", "c"));  // two ways to one role are no circle
}
