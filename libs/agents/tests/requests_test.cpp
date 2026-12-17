#include <doctest/doctest.h>

#include "kk/agents/changes.hpp"
#include "kk/agents/requests.hpp"
#include "kk/core/remarks.hpp"
#include "kk/core/text.hpp"
#include "kk/core/tickets.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("requests: accepting makes a ticket or a change, and they end as done (ADR 0064)") {
  test::FixtureCopy p{"wavkit"};
  auto behaviour = core::add_request(p.path(), core::BlockRequest{.from = "mix", .to = "io", .by = "bob", .text = "read 24-bit files too"});
  REQUIRE(behaviour);
  auto accepted = agents::accept_request(p.path(), behaviour->id, "alice");
  REQUIRE_MESSAGE(accepted, (accepted ? "" : accepted.error().str()));
  CHECK(accepted->status == "accepted");
  REQUIRE_FALSE(accepted->ticket.empty());
  core::TicketStore store(p.path());
  auto t = store.load(accepted->ticket);
  REQUIRE(t);
  CHECK(t->scope.value == "io");
  CHECK_FALSE(agents::accept_request(p.path(), behaviour->id, "alice"));  // only once

  core::BlockRequest contract{.from = "mix", .to = "dsp.echo", .kind = "contract", .text = "mix needs the tail length"};
  contract.sketch = {"+ fn tail_length(Echo) -> int"};
  auto c = core::add_request(p.path(), contract);
  REQUIRE(c);
  auto ca = agents::accept_request(p.path(), c->id, "alice");
  REQUIRE_MESSAGE(ca, (ca ? "" : ca.error().str()));
  REQUIRE_FALSE(ca->change.empty());
  auto change = agents::ChangeStore(p.path()).load(ca->change);
  REQUIRE(change);
  CHECK(change->status.value == "pending");

  auto question = core::add_request(p.path(), core::BlockRequest{.from = "mix", .to = "io", .kind = "question", .text = "is the reader thread safe?"});
  REQUIRE(question);
  CHECK_FALSE(agents::accept_request(p.path(), question->id, "alice"));

  CHECK(agents::finish_requests(p.path()).empty());
  REQUIRE(store.set_status(accepted->ticket, core::TicketStatus::Closed));
  REQUIRE(agents::ChangeStore(p.path()).set_status(ca->change, "approved"));
  auto done = agents::finish_requests(p.path());
  CHECK(done == std::vector<std::string>{behaviour->id, c->id});
  CHECK(core::load_request(p.path(), behaviour->id)->status == "done");
}
