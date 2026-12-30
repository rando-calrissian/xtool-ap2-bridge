// g++ -std=c++17 -Iinclude test/test_requests.cpp -o /tmp/r && /tmp/r
#include "requests.h"
#include <cstdio>
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main() {
  const uint32_t MIN = 60000;
  Requests r;
  CHECK(r.effective() == 0);

  // Two machines: the highest wins, and one finishing leaves the other running.
  r.set("u1", 2, 0, 10 * MIN);
  r.set("laser", 4, 0);
  CHECK(r.effective() == 4);
  r.set("laser", 0, 0);
  CHECK(r.effective() == 2);

  // Run-on: keeps going past the lease (printer switched off), then stops.
  CHECK(r.releaseLater("u1", MIN, 15 * MIN, 2));
  CHECK(!r.expire(12 * MIN) && r.effective() == 2);
  CHECK(!r.refresh("u1", 2, 12 * MIN, 10 * MIN));       // a refresh can't cancel a run-on
  CHECK(r.expire(16 * MIN) && r.effective() == 0);

  // A new print during the run-on cancels it.
  r.set("u1", 2, 0, 10 * MIN);
  r.releaseLater("u1", 0, 5 * MIN, 2);
  r.set("u1", 4, MIN, 10 * MIN);
  CHECK(!r.expire(6 * MIN) && r.effective() == 4);

  // Lease: lives while refreshed, dropped when the machine goes quiet.
  CHECK(r.refresh("u1", 4, 9 * MIN, 10 * MIN));
  CHECK(!r.expire(18 * MIN));
  CHECK(!r.refresh("u1", 2, 18 * MIN, 10 * MIN));       // different level: not a refresh
  CHECK(r.expire(19 * MIN) && !r.has("u1"));
  CHECK(!r.refresh("u1", 4, 19 * MIN, 10 * MIN));

  // Auto only counts when nobody names a level.
  r.set("web", ap2::AUTO, 0);
  CHECK(r.effective() == ap2::AUTO);
  r.set("ha", 1, 0);
  CHECK(r.effective() == 1);

  // Unattended requests can be dropped on their own.
  r.set("u1", 3, 0, 10 * MIN);
  CHECK(r.dropUnattended() && r.all().size() == 1 && r.has("u1"));
  r.clear();

  // A run-on for a fan nobody asked for (started at its own button).
  CHECK(r.releaseLater("web", 0, MIN, 3) && r.effective() == 3 && r.expire(MIN));
  CHECK(r.releaseLater("web", 0, MIN, 0) && r.all().empty());

  // The clock wraps after 49 days.
  r.set("u1", 2, 0xFFFFF000u, 0, 0x2000);
  CHECK(!r.expire(0xFFFFFFFFu) && !r.expire(0x0FFF) && r.expire(0x1000));

  for (size_t i = 0; i < Requests::MAX; i++) CHECK(r.set("s" + std::to_string(i), 1, 0));
  CHECK(!r.set("one-more", 1, 0) && r.set("s0", 2, 0));
  CHECK(Requests::validName("home-assistant") && !Requests::validName("") && !Requests::validName("a\"b"));
  puts("all request tests passed");
}
