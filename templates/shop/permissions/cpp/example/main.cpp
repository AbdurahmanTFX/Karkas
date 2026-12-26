// A reader, an editor who may do what a reader may, and Ann, an editor who may also invite.
#include <cstdio>
#include <string>
#include <utility>

#include "permissions.hpp"

int main() {
  permissions::Permissions rights;
  rights.grant("reader", "notes.read");
  rights.grant("editor", "notes.*");
  rights.include("editor", "reader");
  rights.include("ann", "editor");
  rights.grant("ann", "users.invite");
  const std::pair<const char*, const char*> asked[] = {{"reader", "notes.read"}, {"reader", "notes.edit"},  {"ann", "notes.edit"},
                                                       {"ann", "users.invite"},  {"ann", "users.delete"}, {"bob", "notes.read"}};
  for (const auto& [who, action] : asked) std::printf("%-6s %-13s %s\n", who, action, rights.can(who, action) ? "yes" : "no");
  std::printf("the reader includes the editor: %s\n", rights.include("reader", "editor") ? "yes" : "no");
  rights.revoke("ann", "users.invite");
  std::printf("ann may still invite: %s\n", rights.can("ann", "users.invite") ? "yes" : "no");
}
