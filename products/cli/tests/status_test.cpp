#include <doctest/doctest.h>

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
  v.cabs[0].address = 4014;
  CHECK(format_status(v, Cab::A, false) == "A 4014 ? | B --- | offline");
}

TEST_CASE("a known loco shows direction, speed and lever") {
  auto v = view();
  v.connected = true;
  auto& a = v.cabs[0];
  a.address = 4014;
  a.known = true;
  a.speed = 12;
  a.forward = true;
  auto& b = v.cabs[1];
  b.address = 3;
  b.known = true;
  b.forward = false;
  b.lever = Direction::Reverse;
  CHECK(format_status(v, Cab::A, false) == "A 4014 fwd 12 [F] | B 3 rev 0 [R] | online");
  b.lever = Direction::Neutral;
  CHECK(format_status(v, Cab::A, false) == "A 4014 fwd 12 [F] | B 3 rev 0 [N] | online");
}

TEST_CASE("functions that are on are listed") {
  auto v = view();
  auto& a = v.cabs[0];
  a.address = 3;
  a.known = true;
  a.functions = 517;  // F0, F2, F9
  CHECK(format_status(v, Cab::A, false) == "A 3 fwd 0 [F] fn 0,2,9 | B --- | offline");
}

TEST_CASE("an emergency stop is shown") {
  auto v = view();
  auto& a = v.cabs[0];
  a.address = 3;
  a.known = true;
  a.emergency_stop = true;
  CHECK(format_status(v, Cab::A, false) == "A 3 fwd 0 [F] STOP | B --- | offline");
}

TEST_CASE("the keypad prompt is appended") {
  auto v = view();
  v.connected = true;
  std::strcpy(v.prompt, "Cab A address: 40");
  CHECK(format_status(v, Cab::A, false) == "A --- | B --- | online | Cab A address: 40");
}

}  // TEST_SUITE
