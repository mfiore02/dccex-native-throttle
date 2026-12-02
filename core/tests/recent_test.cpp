// The recent trains list and browsing it from the keypad.

#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "rig.hpp"

using dnt::RecentTrain;

namespace {

std::string units(const RecentTrain& t) {
  std::string s;
  for (std::size_t u = 0; u < t.unit_count; ++u) {
    if (u > 0) s += '+';
    s += std::to_string(t.units[u].address);
    if (t.units[u].reversed) s += 'r';
  }
  return s;
}

// The list as "3+4015r 4014 ..." most recent first.
std::string recent(const Rig& rig) {
  const auto& v = rig.throttle.view();
  std::string s;
  for (std::size_t i = 0; i < v.recent_count; ++i) {
    if (i > 0) s += ' ';
    s += units(v.recent[i]);
  }
  return s;
}

const RecentTrain& entry(const Rig& rig, std::size_t i) {
  REQUIRE(i < rig.throttle.view().recent_count);
  return rig.throttle.view().recent[i];
}

// Builds 3 + 4015 reversed on cab A, stopped, both reported.
void consist_3_4015r(Rig& rig) {
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D5A4015#2");
  rig.reply("<l 4015 0 0 0>\n");
  rig.take();
}

}  // namespace

TEST_SUITE("recent trains") {

TEST_CASE("the list starts empty") {
  Rig rig;
  CHECK(rig.throttle.view().recent_count == 0);
}

TEST_CASE("assigning a loco puts it at the front, marked on its cab") {
  Rig rig;
  rig.keys("A3#");
  CHECK(recent(rig) == "3");
  CHECK(entry(rig, 0).on_cab[0]);
  CHECK_FALSE(entry(rig, 0).on_cab[1]);
  rig.keys("A4014#");
  CHECK(recent(rig) == "4014 3");
  CHECK(entry(rig, 0).on_cab[0]);
  CHECK_FALSE(entry(rig, 1).on_cab[0]);
  rig.keys("B7#");
  CHECK(recent(rig) == "7 4014 3");
  CHECK(entry(rig, 0).on_cab[1]);
}

TEST_CASE("assigning a train the list has moves it to the front instead of adding it") {
  Rig rig;
  rig.keys("A3#A4014#A3#");
  CHECK(recent(rig) == "3 4014");
}

TEST_CASE("clearing a cab leaves its train in the list") {
  Rig rig;
  rig.keys("A3#A#");
  CHECK(recent(rig) == "3");
  CHECK_FALSE(entry(rig, 0).on_cab[0]);
}

TEST_CASE("the same train on both cabs is one entry") {
  Rig rig;
  rig.keys("A3#B3#");
  CHECK(recent(rig) == "3");
  CHECK(entry(rig, 0).on_cab[0]);
  CHECK(entry(rig, 0).on_cab[1]);
  rig.keys("A#");
  CHECK_FALSE(entry(rig, 0).on_cab[0]);
  CHECK(entry(rig, 0).on_cab[1]);
}

TEST_CASE("an entry follows its lead's broadcasts, on a cab or not") {
  Rig rig;
  rig.keys("A3#A4014#");
  rig.reply("<l 3 0 134 0>\n");  // 3 running at 5 forward
  const auto& e = entry(rig, 1);
  CHECK(e.known);
  CHECK(e.speed == 5);
  CHECK(e.forward);
  CHECK_FALSE(e.emergency_stop);
  rig.reply("<l 3 0 1 0>\n");
  CHECK(entry(rig, 1).emergency_stop);
  CHECK_FALSE(entry(rig, 1).forward);
  CHECK_FALSE(entry(rig, 0).known);  // 4014 has not reported
}

TEST_CASE("a broadcast for an entry's lead changes the revision") {
  Rig rig;
  rig.keys("A3#A4014#");
  const auto before = rig.throttle.view().revision;
  rig.reply("<l 3 0 134 0>\n");
  CHECK(rig.throttle.view().revision != before);
}

TEST_CASE("a consist is one entry, with its facings, and follows edits while on the cab") {
  Rig rig;
  consist_3_4015r(rig);
  CHECK(recent(rig) == "3+4015r");
  rig.keys("D5A22#1");
  rig.reply("<l 22 0 128 0>\n");
  CHECK(recent(rig) == "3+4015r+22");
  rig.keys("D6A4015#");
  CHECK(recent(rig) == "3+22");
}

TEST_CASE("a single loco and a consist it leads are different trains") {
  Rig rig;
  rig.keys("A3#");
  rig.reply("<l 3 0 128 0>\n");
  rig.keys("A7#");
  rig.keys("A3#");
  rig.reply("<l 3 0 128 0>\n");
  rig.keys("D5A4015#2");
  rig.reply("<l 4015 0 0 0>\n");
  CHECK(recent(rig) == "3+4015r 7");  // 3 alone became the consist: it was on the cab
  rig.keys("A3#");
  CHECK(recent(rig) == "3 3+4015r 7");
}

TEST_CASE("an edit that matches an entry not on a cab drops that entry") {
  Rig rig;
  rig.keys("A3#A7#");  // 3 alone, off the cab
  consist_3_4015r(rig);
  CHECK(recent(rig) == "3+4015r 7");
  rig.keys("A3#");     // 3 alone again
  rig.keys("B7#");
  consist_3_4015r(rig);  // cab A: 3, then 3+4015r
  CHECK(recent(rig) == "3+4015r 7");
}

TEST_CASE("an edit drops only an exact match: other units or facings stay") {
  Rig rig;
  rig.keys("A7#");
  consist_3_4015r(rig);
  rig.keys("D6A4015#");
  CHECK(recent(rig) == "3 7");  // 7 has as many units as 3 but is another train

  Rig rig2;
  rig2.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig2.keys("D5A4015#1");  // 3+4015, same facing
  rig2.reply("<l 4015 0 128 0>\n");
  rig2.keys("A#");
  consist_3_4015r(rig2);   // 3+4015r: same units, other facing
  CHECK(recent(rig2) == "3+4015r 3+4015");
}

TEST_CASE("editing a train that is on both cabs leaves the other cab's entry alone") {
  Rig rig;
  consist_3_4015r(rig);
  rig.keys("BB#");  // the consist on cab B too
  CHECK(recent(rig) == "3+4015r");
  rig.keys("D6A4015#");
  CHECK(recent(rig) == "3 3+4015r");
  CHECK(entry(rig, 0).on_cab[0]);
  CHECK_FALSE(entry(rig, 0).on_cab[1]);
  CHECK(entry(rig, 1).on_cab[1]);
  CHECK_FALSE(entry(rig, 1).on_cab[0]);
}

TEST_CASE("an edit matching more than one entry not on a cab drops them all") {
  Rig rig;
  consist_3_4015r(rig);
  rig.keys("BB#");                 // shared by both cabs
  rig.keys("D6A4015#D5A4015#2");   // cab A splits off, then matches again
  CHECK(recent(rig) == "3+4015r 3+4015r");
  rig.keys("A#B#");                // both off the cabs: two equal entries
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D5A4015#2");
  CHECK(recent(rig) == "3+4015r");
}

TEST_CASE("a function-only broadcast for a cab's lead changes the revision") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  const auto before = rig.throttle.view().revision;
  rig.reply("<l 3 0 128 1>\n");
  CHECK(rig.throttle.view().revision != before);
}

TEST_CASE("an entry whose lead was promoted follows the new lead's broadcasts") {
  Rig rig;
  consist_3_4015r(rig);
  rig.keys("D6A3#");
  CHECK(recent(rig) == "4015r");
  rig.reply("<l 4015 0 6 0>\n");  // loco reverse at 5: the train runs forward
  CHECK(entry(rig, 0).forward);
  CHECK(entry(rig, 0).speed == 5);
}

TEST_CASE("removing the last unit leaves the train as it was in the list") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D6A3#");
  CHECK(recent(rig) == "3");
  CHECK_FALSE(entry(rig, 0).on_cab[0]);
}

TEST_CASE("when full, the least recently used train not on a cab drops off") {
  Rig rig;
  rig.keys("B9000#");  // the oldest, but on cab B
  for (int a = 1; a <= 16; ++a) rig.keys(("A" + std::to_string(a) + "#").c_str());
  CHECK(rig.throttle.view().recent_count == dnt::kRecentCapacity);
  const std::string all = recent(rig);
  CHECK(all.find("9000") != std::string::npos);
  CHECK(all.rfind(" 2 9000") == all.size() - 7);  // 1 dropped, 9000 kept
  CHECK(all.substr(0, 3) == "16 ");
  CHECK(rig.throttle.view().recent[dnt::kRecentCapacity - 1].on_cab[1]);  // 9000, still on B
  rig.keys("A#AA");
  CHECK(rig.prompt() == "Cab A recent: 16");  // a full list browses from the front
}

}  // TEST_SUITE

TEST_SUITE("keypad: recent trains") {

TEST_CASE("A A shows the most recent train not on that cab, and # puts it on") {
  Rig rig;
  rig.keys("A3#A4014#");
  rig.take();
  rig.keys("AA");
  CHECK(rig.prompt() == "Cab A recent: 3");
  rig.keys("#");
  CHECK(rig.prompt().empty());
  CHECK(rig.take() == Sent{"<t 3>\n"});
  CHECK(rig.cab(Cab::A).address() == 3);
  CHECK(recent(rig) == "3 4014");
}

TEST_CASE("further presses step through the list and wrap") {
  Rig rig;
  rig.keys("A1#A2#A3#A4#");  // list 4 3 2 1, 4 on cab A
  rig.keys("AA");
  CHECK(rig.prompt() == "Cab A recent: 3");
  rig.keys("A");
  CHECK(rig.prompt() == "Cab A recent: 2");
  rig.keys("A");
  CHECK(rig.prompt() == "Cab A recent: 1");
  rig.keys("A");
  CHECK(rig.prompt() == "Cab A recent: 3");
}

TEST_CASE("only the train on this cab is skipped") {
  Rig rig;
  rig.keys("A3#B7#");  // list 7 3; 7 on B, 3 on A
  rig.keys("AA");
  CHECK(rig.prompt() == "Cab A recent: 7");
  rig.keys("*BB");
  CHECK(rig.prompt() == "Cab B recent: 3");
}

TEST_CASE("a recent consist comes back whole, and every unit is asked for") {
  Rig rig;
  consist_3_4015r(rig);
  rig.keys("A7#");
  rig.take();
  rig.keys("AA#");
  CHECK(rig.take() == Sent{"<t 3>\n", "<t 4015>\n"});
  const auto& c = rig.cab(Cab::A);
  REQUIRE(c.unit_count == 2);
  CHECK(c.units[0].address == 3);
  CHECK(c.units[1].address == 4015);
  CHECK(c.units[1].reversed);
  CHECK_FALSE(c.known);
  CHECK(recent(rig) == "3+4015r 7");
}

TEST_CASE("nothing to show: none, and # does nothing") {
  Rig rig;
  rig.keys("AA");
  CHECK(rig.prompt() == "Cab A recent: none");
  rig.keys("#");
  CHECK(rig.prompt() == "Cab A recent: none");
  CHECK(rig.take().empty());
  rig.keys("*A3#AA");
  CHECK(rig.prompt() == "Cab A recent: none");  // only the train already on A
}

TEST_CASE("an empty cab skips nothing") {
  Rig rig;
  rig.keys("A3#A#AA");
  CHECK(rig.prompt() == "Cab A recent: 3");
}

TEST_CASE("a digit switches to address entry; * abandons") {
  Rig rig;
  rig.keys("A3#A7#AA5");
  CHECK(rig.prompt() == "Cab A address: 5");
  rig.keys("*AA0");
  CHECK(rig.prompt() == "Cab A address: 0");
  rig.keys("*AA*");
  CHECK(rig.prompt().empty());
  CHECK(rig.cab(Cab::A).address() == 7);
}

TEST_CASE("the other cab's key starts that cab's entry") {
  Rig rig;
  rig.keys("A3#A7#AAB");
  CHECK(rig.prompt() == "Cab B address: ");
}

TEST_CASE("A after typed digits starts over") {
  Rig rig;
  rig.keys("A3#A7#A4A");
  CHECK(rig.prompt() == "Cab A address: ");
}

TEST_CASE("the recent prompt shows consists") {
  Rig rig;
  consist_3_4015r(rig);
  rig.keys("A7#AA");
  CHECK(rig.prompt() == "Cab A recent: 3+4015r");
}

}  // TEST_SUITE
