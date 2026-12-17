#include <doctest/doctest.h>

#include "kk/core/paths.hpp"
#include "kk/core/pins.hpp"
#include "kk/core/remarks.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/core/tickets.hpp"
#include "kk/test/support.hpp"

using namespace kk::core;

TEST_CASE("remarks: written, read back, answered, and turned into a ticket or a pin (ADR 0064)") {
  kk::test::FixtureCopy p{"wavkit"};
  Remark r;
  r.block = "dsp.echo";
  r.at = "blocks/dsp/echo/impl/echo.cpp:12";
  r.by = "organizer";
  r.text = "allocations on every frame, see #42";
  auto a = add_remark(p.path(), r);
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK(a->id == "R-0001");
  CHECK(a->status == "open");
  auto text = read_file(remarks_dir(p.path()) / "R-0001.ksl");
  REQUIRE(text);
  CHECK(contains(*text, "@remark R-0001"));
  auto replied = reply_remark(p.path(), "R-0001", "alice", "will fix in the next ticket");
  REQUIRE_MESSAGE(replied, (replied ? "" : replied.error().str()));
  auto back = load_remark(p.path(), "R-0001");
  REQUIRE(back);
  CHECK(back->text == "allocations on every frame, see #42");
  CHECK(back->at == r.at);
  REQUIRE(back->thread.size() == 1);
  CHECK(back->thread[0].who == "alice");
  CHECK(back->thread[0].text == "will fix in the next ticket");
  CHECK_FALSE(add_remark(p.path(), Remark{.block = "dsp", .text = "two\nlines"}));

  auto ticket = remark_to_ticket(p.path(), "R-0001", "alice", true);
  REQUIRE_MESSAGE(ticket, (ticket ? "" : ticket.error().str()));
  TicketStore store(p.path());
  auto t = store.load(*ticket);
  REQUIRE(t);
  CHECK(t->scope.value == "dsp.echo");
  CHECK(load_remark(p.path(), "R-0001")->status == "resolved");

  auto schema = load_schema(p.path());
  REQUIRE(schema);
  auto second = add_remark(p.path(), Remark{.block = "io", .text = "readers keep the file open"});
  REQUIRE(second);
  auto pin = remark_to_pin(p.path(), *schema, second->id, "organizer");
  REQUIRE_MESSAGE(pin, (pin ? "" : pin.error().str()));
  CHECK(*pin == "io#P1");
  auto pins = load_pins(*schema, "io");
  REQUIRE(pins);
  CHECK(pins->at(0).text == "readers keep the file open");

  auto all = load_remarks(p.path());
  REQUIRE(all);
  CHECK(all->size() == 2);
  CHECK(open_remarks_by_block(*all).empty());
}

TEST_CASE("requests: a contract request needs a sketch, the record keeps sketch, thread and result") {
  kk::test::FixtureCopy p{"wavkit"};
  BlockRequest q;
  q.from = "mix";
  q.to = "dsp.echo";
  q.kind = "contract";
  q.text = "mix needs the length of the echo tail";
  CHECK_FALSE(add_request(p.path(), q));
  q.sketch = {"+ fn tail_length(Echo) -> Frames"};
  auto a = add_request(p.path(), q);
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK(a->id == "Q-0001");
  CHECK(pending_requests_by_block({*a}).at("dsp.echo") == 1);
  a->change = "C-0007";
  a->status = "accepted";
  REQUIRE(save_request(p.path(), *a));
  REQUIRE(reply_request(p.path(), "Q-0001", "bob", "thanks"));
  auto back = load_request(p.path(), "Q-0001");
  REQUIRE(back);
  CHECK(back->sketch == std::vector<std::string>{"+ fn tail_length(Echo) -> Frames"});
  CHECK(back->change == "C-0007");
  CHECK(back->thread.size() == 1);
  CHECK_FALSE(add_request(p.path(), BlockRequest{.from = "mix", .to = "mix", .text = "to myself"}));
  CHECK_FALSE(add_request(p.path(), BlockRequest{.from = "mix", .to = "io", .kind = "wish", .text = "x"}));
}

TEST_CASE("remarks: karkas check names a broken file (E12) and an unknown block (W12)") {
  kk::test::FixtureCopy p{"wavkit"};
  REQUIRE(add_remark(p.path(), Remark{.block = "no.such.block", .text = "orphan"}));
  REQUIRE(write_file(requests_dir(p.path()) / "Q-0009.ksl", "@request Q-0009\nfrom mix\nkind wish\n"));
  auto schema = load_schema(p.path());
  REQUIRE(schema);
  auto issues = check_remarks(p.path(), *schema);
  bool e12 = false;
  bool w12 = false;
  for (const auto& i : issues) {
    e12 = e12 || i.code == "E12";
    w12 = w12 || (i.code == "W12" && contains(i.message, "no.such.block"));
  }
  CHECK(e12);
  CHECK(w12);
}
