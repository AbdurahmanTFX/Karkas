#include <doctest/doctest.h>

#include "kk/edit/changes.hpp"
#include "kk/edit/requests.hpp"
#include "kk/project/model.hpp"
#include "kk/project/remarks.hpp"
#include "kk/project/tickets.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("requests: accepting makes a ticket or a change, and they end as done (ADR 0064)") {
  test::FixtureCopy p{"wavkit"};
  auto behaviour = project::add_request(p.path(), project::BlockRequest{.from = "mix", .to = "io", .by = "bob", .text = "read 24-bit files too"});
  REQUIRE(behaviour);
  auto accepted = edit::accept_request(p.path(), behaviour->id, "alice");
  REQUIRE_MESSAGE(accepted, (accepted ? "" : accepted.error().str()));
  CHECK(accepted->status == "accepted");
  REQUIRE_FALSE(accepted->ticket.empty());
  project::TicketStore store(p.path());
  auto t = store.load(accepted->ticket);
  REQUIRE(t);
  CHECK(t->scope.value == "io");
  CHECK_FALSE(edit::accept_request(p.path(), behaviour->id, "alice"));  // only once

  project::BlockRequest contract{.from = "mix", .to = "dsp.echo", .kind = "contract", .text = "mix needs the tail length"};
  contract.sketch = {"+ fn tail_length(Echo) -> int"};
  auto c = project::add_request(p.path(), contract);
  REQUIRE(c);
  auto ca = edit::accept_request(p.path(), c->id, "alice");
  REQUIRE_MESSAGE(ca, (ca ? "" : ca.error().str()));
  REQUIRE_FALSE(ca->change.empty());
  auto change = edit::ChangeStore(p.path()).load(ca->change);
  REQUIRE(change);
  CHECK(change->status.value == "pending");

  auto question = project::add_request(p.path(), project::BlockRequest{.from = "mix", .to = "io", .kind = "question", .text = "is the reader thread safe?"});
  REQUIRE(question);
  CHECK_FALSE(edit::accept_request(p.path(), question->id, "alice"));

  CHECK(edit::finish_requests(p.path()).empty());
  REQUIRE(store.set_status(accepted->ticket, project::TicketStatus::Closed));
  REQUIRE(edit::ChangeStore(p.path()).set_status(ca->change, "approved"));
  auto done = edit::finish_requests(p.path());
  CHECK(done == std::vector<std::string>{behaviour->id, c->id});
  CHECK(project::load_request(p.path(), behaviour->id)->status == "done");
}
