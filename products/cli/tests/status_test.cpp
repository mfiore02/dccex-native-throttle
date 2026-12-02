#include <doctest/doctest.h>

#include <cstdio>

#include <cstring>
#include <string>

#include "status.hpp"

using cli::format_status;
using dnt::Cab;
using dnt::Direction;

namespace {

dnt::View view() { return dnt::View{}; }

}  // namespace

TEST_SUITE("status line") {

TEST_CASE("empty cabs, offline") {
  CHECK(format_status(view(), Cab::A, false) == "A --- | B --- | offline");
}

TEST_CASE("the selected cab is marked in live mode") {
  CHECK(format_status(view(), Cab::A, true) == "A* --- | B --- | offline");
  CHECK(format_status(view(), Cab::B, true) == "A --- | B* --- | offline");
}

TEST_CASE("a loco whose state is not yet known") {
  auto v = view();
  v.cabs[0].units[0].address = 4014;
  v.cabs[0].unit_count = 1;
  CHECK(format_status(v, Cab::A, false) == "A 4014 ? | B --- | offline");
}

TEST_CASE("a known loco shows direction, speed and lever") {
  auto v = view();
  v.connected = true;
  auto& a = v.cabs[0];
  a.units[0].address = 4014;
  a.unit_count = 1;
  a.known = true;
  a.speed = 12;
  a.forward = true;
  auto& b = v.cabs[1];
  b.units[0].address = 3;
  b.unit_count = 1;
  b.known = true;
  b.forward = false;
  b.lever = Direction::Reverse;
  CHECK(format_status(v, Cab::A, false) == "A 4014 fwd 12 [F] | B 3 rev 0 [R] | online, power ?");
  b.lever = Direction::Neutral;
  CHECK(format_status(v, Cab::A, false) == "A 4014 fwd 12 [F] | B 3 rev 0 [N] | online, power ?");
}

TEST_CASE("functions that are on are listed") {
  auto v = view();
  auto& a = v.cabs[0];
  a.units[0].address = 3;
  a.unit_count = 1;
  a.known = true;
  a.functions = 517;  // F0, F2, F9
  CHECK(format_status(v, Cab::A, false) == "A 3 fwd 0 [F] fn 0,2,9 | B --- | offline");
}

TEST_CASE("an emergency stop is shown") {
  auto v = view();
  auto& a = v.cabs[0];
  a.units[0].address = 3;
  a.unit_count = 1;
  a.known = true;
  a.emergency_stop = true;
  CHECK(format_status(v, Cab::A, false) == "A 3 fwd 0 [F] STOP | B --- | offline");
}

TEST_CASE("the keypad prompt is appended") {
  auto v = view();
  v.connected = true;
  std::strcpy(v.prompt, "Cab A address: 40");
  CHECK(format_status(v, Cab::A, false) == "A --- | B --- | online, power ? | Cab A address: 40");
}

TEST_CASE("a train lists its units, reversed ones marked") {
  auto v = view();
  auto& c = v.cabs[0];
  c.units[0].address = 3;
  c.units[1] = dnt::Unit{4015, true};
  c.units[2] = dnt::Unit{22, false};
  c.unit_count = 3;
  CHECK(format_status(v, Cab::A, false) == "A 3+4015r+22 ? | B --- | offline");
  c.known = true;
  c.lever = Direction::Forward;
  CHECK(format_status(v, Cab::A, false) == "A 3+4015r+22 fwd 0 [F] | B --- | offline");
}

TEST_CASE("drift is shown") {
  auto v = view();
  auto& c = v.cabs[0];
  c.units[0].address = 3;
  c.units[1] = dnt::Unit{4015, true};
  c.unit_count = 2;
  c.known = true;
  c.lever = Direction::Forward;
  c.drift = true;
  CHECK(format_status(v, Cab::A, false) == "A 3+4015r fwd 0 [F] DRIFT | B --- | offline");
}

TEST_CASE("track power is shown while online") {
  auto v = view();
  v.connected = true;
  v.power = dnt::Power::On;
  CHECK(format_status(v, Cab::A, false) == "A --- | B --- | online, power on");
  v.power = dnt::Power::Off;
  CHECK(format_status(v, Cab::A, false) == "A --- | B --- | online, power off");
  v.power = dnt::Power::Partial;
  CHECK(format_status(v, Cab::A, false) == "A --- | B --- | online, power partial");
  v.connected = false;
  CHECK(format_status(v, Cab::A, false) == "A --- | B --- | offline");
}

TEST_CASE("the recent trains list") {
  dnt::View v;
  CHECK(cli::format_recent(v) == "no recent trains");
  v.recent[0].units[0] = dnt::Unit{3, false};
  v.recent[0].units[1] = dnt::Unit{4015, true};
  v.recent[0].unit_count = 2;
  v.recent[0].known = true;
  v.recent[0].speed = 5;
  v.recent[0].on_cab[0] = true;
  v.recent[1].units[0] = dnt::Unit{7, false};
  v.recent[1].unit_count = 1;
  v.recent[2].units[0] = dnt::Unit{22, false};
  v.recent[2].unit_count = 1;
  v.recent[2].known = true;
  v.recent[2].forward = false;
  v.recent[2].emergency_stop = true;
  v.recent[2].on_cab[0] = true;
  v.recent[2].on_cab[1] = true;
  v.recent_count = 3;
  CHECK(cli::format_recent(v) ==
        "1. 3+4015r fwd 5 [cab A]\n"
        "2. 7 ?\n"
        "3. 22 rev 0 STOP [cab A B]");
}

TEST_CASE("the programming line comes before the prompt") {
  auto v = view();
  std::snprintf(v.program, sizeof v.program, "%s", "Reading CV 29...");
  CHECK(format_status(v, Cab::A, false) == "A --- | B --- | offline | Reading CV 29...");
  std::snprintf(v.prompt, sizeof v.prompt, "%s", "Menu: ");
  CHECK(format_status(v, Cab::A, false) == "A --- | B --- | offline | Reading CV 29... | Menu: ");
}

}  // TEST_SUITE
