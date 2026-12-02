// Function buttons, keypad function toggles, settings, track power, and the
// emergency stops.

#include <doctest/doctest.h>

#include <string>

#include "rig.hpp"

using dnt::ButtonFunction;
using dnt::Power;
using dnt::Route;
using dnt::Settings;

namespace {

// Cab A drives loco 3, stopped, F0-F28 off, lever forward.
Rig& loco_3(Rig& rig) {
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.lever(Cab::A, Direction::Forward);
  rig.take();
  return rig;
}

// Cab A drives a stopped consist: 3 leading, 4015 reversed. Lever forward.
Rig& consist_3_4015r(Rig& rig) {
  loco_3(rig);
  rig.keys("D5A4015#2");
  rig.reply("<l 4015 0 0 0>\n");
  rig.take();
  return rig;
}

bool fn_on(const Rig& rig, Cab c, unsigned f) { return (rig.cab(c).functions >> f) & 1u; }

void route(Rig& rig, std::uint8_t function, Route r) {
  Settings s = rig.throttle.settings();
  s.set_route(function, r);
  REQUIRE(rig.throttle.set_settings(s));
}

}  // namespace

TEST_SUITE("function buttons") {

TEST_CASE("the bell latches F1: each press toggles it") {
  Rig rig;
  loco_3(rig);
  rig.press(Button::Bell);
  CHECK(rig.take() == Sent{"<F 3 1 1>\n"});
  CHECK(fn_on(rig, Cab::A, 1));
  rig.release(Button::Bell);
  CHECK(rig.take().empty());
  rig.reply("<l 3 0 128 2>\n");
  rig.tap(Button::Bell);
  CHECK(rig.take() == Sent{"<F 3 1 0>\n"});
  CHECK_FALSE(fn_on(rig, Cab::A, 1));
}

TEST_CASE("a latching button toggles from the station's reported state") {
  Rig rig;
  loco_3(rig);
  rig.reply("<l 3 0 128 2>\n");  // someone else turned F1 on
  rig.tap(Button::Bell);
  CHECK(rig.take() == Sent{"<F 3 1 0>\n"});
}

TEST_CASE("the horn sounds F2 while held") {
  Rig rig;
  loco_3(rig);
  rig.press(Button::Horn);
  CHECK(rig.take() == Sent{"<F 3 2 1>\n"});
  CHECK(fn_on(rig, Cab::A, 2));
  rig.release(Button::Horn);
  CHECK(rig.take() == Sent{"<F 3 2 0>\n"});
  CHECK_FALSE(fn_on(rig, Cab::A, 2));
}

TEST_CASE("F-A toggles F0 and F-B toggles F3") {
  Rig rig;
  loco_3(rig);
  rig.tap(Button::FunctionA);
  rig.tap(Button::FunctionB);
  CHECK(rig.take() == Sent{"<F 3 0 1>\n", "<F 3 3 1>\n"});
}

TEST_CASE("buttons act on their own cab") {
  Rig rig;
  loco_3(rig);
  rig.assign(Cab::B, 7, "<l 7 0 128 0>\n");
  rig.tap(Button::Bell, Cab::B);
  CHECK(rig.take() == Sent{"<F 7 1 1>\n"});
  CHECK(fn_on(rig, Cab::B, 1));
  CHECK_FALSE(fn_on(rig, Cab::A, 1));
}

TEST_CASE("buttons do nothing without a train or before its state is known") {
  Rig rig;
  rig.tap(Button::Bell);
  rig.tap(Button::Horn);
  CHECK(rig.take().empty());
  rig.keys("A3#");
  rig.take();
  rig.tap(Button::Bell);
  rig.tap(Button::Horn);
  CHECK(rig.take().empty());
  CHECK(rig.cab(Cab::A).functions == 0);
}

TEST_CASE("while disconnected a button updates the display but sends nothing") {
  Rig rig(/*connected=*/false);
  rig.keys("A3#");
  rig.reply("<l 3 0 128 0>\n");
  rig.tap(Button::Bell);
  CHECK(rig.take().empty());
  CHECK(fn_on(rig, Cab::A, 1));
}

TEST_CASE("a release with no press does nothing") {
  Rig rig;
  loco_3(rig);
  rig.release(Button::Horn);
  rig.release(Button::Bell);
  CHECK(rig.take().empty());
}

TEST_CASE("pressing a button changes the revision") {
  Rig rig;
  loco_3(rig);
  const auto before = rig.throttle.view().revision;
  rig.press(Button::Bell);
  CHECK(rig.throttle.view().revision != before);
}

}  // TEST_SUITE

TEST_SUITE("function routing in consists") {

TEST_CASE("functions go to the lead by default") {
  Rig rig;
  consist_3_4015r(rig);
  rig.tap(Button::Bell);
  rig.tap(Button::Horn);
  CHECK(rig.take() == Sent{"<F 3 1 1>\n", "<F 3 2 1>\n", "<F 3 2 0>\n"});
}

TEST_CASE("a function routed to the train goes to every unit") {
  Rig rig;
  consist_3_4015r(rig);
  route(rig, 1, Route::Train);
  rig.tap(Button::Bell);
  CHECK(rig.take() == Sent{"<F 3 1 1>\n", "<F 4015 1 1>\n"});
}

TEST_CASE("a latching train function sets every unit to the lead's new state") {
  Rig rig;
  consist_3_4015r(rig);
  route(rig, 1, Route::Train);
  rig.reply("<l 4015 0 0 2>\n");  // 4015's bell is on, the lead's is off
  rig.tap(Button::Bell);
  CHECK(rig.take() == Sent{"<F 3 1 1>\n", "<F 4015 1 1>\n"});
  rig.tap(Button::Bell);
  CHECK(rig.take() == Sent{"<F 3 1 0>\n", "<F 4015 1 0>\n"});
}

TEST_CASE("a momentary release reaches the loco its press reached, even after reassignment") {
  Rig rig;
  loco_3(rig);
  rig.press(Button::Horn);
  rig.keys("A4014#");
  rig.reply("<l 4014 0 128 0>\n");
  rig.take();
  rig.release(Button::Horn);
  CHECK(rig.take() == Sent{"<F 3 2 0>\n"});
  CHECK_FALSE(fn_on(rig, Cab::A, 2));
}

TEST_CASE("a momentary release reaches every unit its press reached, even after removal") {
  Rig rig;
  consist_3_4015r(rig);
  route(rig, 2, Route::Train);
  rig.press(Button::Horn);
  CHECK(rig.take() == Sent{"<F 3 2 1>\n", "<F 4015 2 1>\n"});
  rig.keys("D6A4015#");
  rig.release(Button::Horn);
  CHECK(rig.take() == Sent{"<F 3 2 0>\n", "<F 4015 2 0>\n"});
  CHECK_FALSE(fn_on(rig, Cab::A, 2));
}

TEST_CASE("a second release does nothing") {
  Rig rig;
  loco_3(rig);
  rig.press(Button::Horn);
  rig.release(Button::Horn);
  rig.take();
  rig.release(Button::Horn);
  CHECK(rig.take().empty());
}

TEST_CASE("releasing the stop buttons never releases a held function") {
  Rig rig;
  loco_3(rig);
  rig.assign(Cab::B, 7, "<l 7 0 128 0>\n");
  rig.press(Button::Horn, Cab::B);
  rig.take();
  rig.release(Button::EmergencyStop, Cab::A);
  rig.release(Button::Encoder, Cab::A);
  rig.release(Button::Encoder, Cab::B);
  CHECK(rig.take().empty());
  CHECK(fn_on(rig, Cab::B, 2));
}

TEST_CASE("held buttons on the two cabs are independent") {
  Rig rig;
  loco_3(rig);
  rig.assign(Cab::B, 7, "<l 7 0 128 0>\n");
  rig.press(Button::Horn, Cab::A);
  rig.press(Button::Horn, Cab::B);
  rig.release(Button::Horn, Cab::A);
  CHECK(rig.take() == Sent{"<F 3 2 1>\n", "<F 7 2 1>\n", "<F 3 2 0>\n"});
  CHECK(fn_on(rig, Cab::B, 2));
}

}  // TEST_SUITE

TEST_SUITE("settings") {

TEST_CASE("defaults: horn F2 momentary, bell F1, F-A F0, F-B F3, all to the lead") {
  const Settings s;
  CHECK(s.horn.function == 2);
  CHECK(s.horn.momentary);
  CHECK(s.bell.function == 1);
  CHECK_FALSE(s.bell.momentary);
  CHECK(s.function_a.function == 0);
  CHECK(s.function_b.function == 3);
  for (std::uint8_t f = 0; f <= dnt::kMaxFunction; ++f) CHECK(s.route(f) == Route::Lead);
}

TEST_CASE("routes above F28 cannot be set") {
  Settings s;
  s.set_route(28, Route::Train);
  s.set_route(29, Route::Train);
  CHECK(s.route(28) == Route::Train);
  CHECK(s.route(29) == Route::Lead);
  s.set_route(28, Route::Lead);
  CHECK(s.route(28) == Route::Lead);
}

TEST_CASE("buttons can be reassigned and made momentary") {
  Rig rig;
  loco_3(rig);
  Settings s;
  s.bell = {5, true};
  CHECK(rig.throttle.set_settings(s));
  CHECK(rig.throttle.settings().bell.function == 5);
  rig.press(Button::Bell);
  rig.release(Button::Bell);
  CHECK(rig.take() == Sent{"<F 3 5 1>\n", "<F 3 5 0>\n"});
}

TEST_CASE("settings naming a function above F28 are refused whole") {
  Rig rig;
  const char* which[] = {"horn", "bell", "fa", "fb"};
  for (int i = 0; i < 4; ++i) {
    CAPTURE(which[i]);
    Settings s;
    s.horn.function = 9;
    ButtonFunction* b[] = {&s.horn, &s.bell, &s.function_a, &s.function_b};
    b[i]->function = 29;
    CHECK_FALSE(rig.throttle.set_settings(s));
    CHECK(rig.throttle.settings().horn.function == 2);
  }
  Settings ok;
  ok.function_b.function = 28;
  CHECK(rig.throttle.set_settings(ok));
}

}  // TEST_SUITE

TEST_SUITE("keypad: functions") {

TEST_CASE("C, a cab, a number and # toggles that function") {
  Rig rig;
  loco_3(rig);
  rig.keys("C");
  CHECK(rig.prompt() == "Function on cab: ");
  rig.keys("A");
  CHECK(rig.prompt() == "Cab A function: ");
  rig.keys("5");
  CHECK(rig.prompt() == "Cab A function: 5");
  rig.keys("#");
  CHECK(rig.take() == Sent{"<F 3 5 1>\n"});
  CHECK(rig.prompt().empty());
  CHECK(fn_on(rig, Cab::A, 5));
  rig.keys("CA5#");
  CHECK(rig.take() == Sent{"<F 3 5 0>\n"});
}

TEST_CASE("keypad toggles follow the function's routing") {
  Rig rig;
  consist_3_4015r(rig);
  route(rig, 8, Route::Train);
  rig.keys("CA8#CA9#");
  CHECK(rig.take() == Sent{"<F 3 8 1>\n", "<F 4015 8 1>\n", "<F 3 9 1>\n"});
}

TEST_CASE("functions 0 to 28; others are refused and the step stays open") {
  Rig rig;
  loco_3(rig);
  rig.keys("CA29#");
  CHECK(rig.prompt() == "Cab A function: 0 to 28");
  CHECK(rig.take().empty());
  rig.keys("28#");
  CHECK(rig.take() == Sent{"<F 3 28 1>\n"});
  rig.keys("CA0#");
  CHECK(rig.take() == Sent{"<F 3 0 1>\n"});
}

TEST_CASE("a cab with no train, or no state yet, is refused") {
  Rig rig;
  rig.keys("CB5#");
  CHECK(rig.prompt() == "Cab B function: no train");
  rig.keys("*A3#");
  rig.take();
  rig.keys("CA5#");
  CHECK(rig.prompt() == "Cab A function: no state yet");
  CHECK(rig.take().empty());
}

TEST_CASE("* at the cab step abandons; other keys are ignored there") {
  Rig rig;
  loco_3(rig);
  rig.keys("C5#");
  CHECK(rig.prompt() == "Function on cab: ");
  rig.keys("*");
  CHECK(rig.prompt().empty());
  CHECK(rig.take().empty());
}

TEST_CASE("B chooses cab B at the cab step") {
  Rig rig;
  rig.assign(Cab::B, 7, "<l 7 0 128 0>\n");
  rig.keys("CB1#");
  CHECK(rig.take() == Sent{"<F 7 1 1>\n"});
}

}  // TEST_SUITE

TEST_SUITE("track power") {

TEST_CASE("D 1 turns power on and D 0 turns it off") {
  Rig rig;
  rig.keys("D1");
  CHECK(rig.take() == Sent{"<1>\n"});
  CHECK(rig.prompt().empty());
  rig.keys("D0");
  CHECK(rig.take() == Sent{"<0>\n"});
  CHECK(rig.prompt().empty());
}

TEST_CASE("D 1 while disconnected sends nothing") {
  Rig rig(/*connected=*/false);
  rig.keys("D1");
  CHECK(rig.take().empty());
  CHECK(rig.prompt().empty());
}

TEST_CASE("power is unknown until the station reports it, and follows its reports") {
  Rig rig;
  CHECK(rig.throttle.view().power == Power::Unknown);
  rig.keys("D1");
  CHECK(rig.throttle.view().power == Power::Unknown);  // never assumed from what was sent
  rig.reply("<p1>\n");
  CHECK(rig.throttle.view().power == Power::On);
  rig.reply("<p0>\n");
  CHECK(rig.throttle.view().power == Power::Off);
}

TEST_CASE("per-track reports: tracks that differ are partial") {
  Rig rig;
  rig.reply("<p1>\n<p0 B>\n");
  CHECK(rig.throttle.view().power == Power::Partial);
  rig.reply("<p1 B>\n");
  CHECK(rig.throttle.view().power == Power::On);
  rig.reply("<p0>\n<p1 A>\n");
  CHECK(rig.throttle.view().power == Power::Partial);
  rig.reply("<p0 A>\n");
  CHECK(rig.throttle.view().power == Power::Off);
}

TEST_CASE("per-track reports before any all-tracks report") {
  Rig rig;
  rig.reply("<p1 A>\n");
  CHECK(rig.throttle.view().power == Power::On);
  rig.reply("<p0 B>\n");
  CHECK(rig.throttle.view().power == Power::Partial);
}

TEST_CASE("main or join on counts as on; programming-track reports are ignored") {
  Rig rig;
  rig.reply("<p0>\n<p1 MAIN>\n");
  CHECK(rig.throttle.view().power == Power::On);
  rig.reply("<p0>\n<p1 JOIN>\n");
  CHECK(rig.throttle.view().power == Power::On);
  rig.reply("<p0>\n<p1 PROG>\n");
  CHECK(rig.throttle.view().power == Power::Off);
}

TEST_CASE("track reports from before a reconnect are forgotten") {
  Rig rig;
  rig.reply("<p1>\n");
  rig.throttle.set_connected(false);
  rig.throttle.set_connected(true);
  rig.reply("<p0 B>\n");
  CHECK(rig.throttle.view().power == Power::Off);
}

TEST_CASE("power becomes unknown on disconnect") {
  Rig rig;
  rig.reply("<p1>\n");
  const auto before = rig.throttle.view().revision;
  rig.throttle.set_connected(false);
  CHECK(rig.throttle.view().power == Power::Unknown);
  rig.throttle.set_connected(true);
  CHECK(rig.throttle.view().power == Power::Unknown);
  CHECK(rig.throttle.view().revision != before);
}

TEST_CASE("a power report changes the revision") {
  Rig rig;
  const auto before = rig.throttle.view().revision;
  rig.reply("<p1>\n");
  CHECK(rig.throttle.view().revision != before);
}

}  // TEST_SUITE

TEST_SUITE("command station") {

TEST_CASE("the station's version and description come from its status reply") {
  Rig rig;
  CHECK(rig.throttle.view().station[0] == '\0');
  const auto before = rig.throttle.view().revision;
  rig.reply("<iDCC-EX V-5.6.6 / MEGA / STANDARD_MOTOR_SHIELD G-75ab2ab>\n");
  const auto& v = rig.throttle.view();
  CHECK(v.station_version[0] == 5);
  CHECK(v.station_version[1] == 6);
  CHECK(v.station_version[2] == 6);
  CHECK(std::string(v.station) == "DCC-EX V-5.6.6 / MEGA / STANDARD_MOTOR_");  // cut to fit
  CHECK(v.revision != before);
}

TEST_CASE("the same report again does not change the revision") {
  Rig rig;
  rig.reply("<iDCC-EX V-5.6.6 / FAKE>\n");
  const auto before = rig.throttle.view().revision;
  rig.reply("<iDCC-EX V-5.6.6 / FAKE>\n");
  CHECK(rig.throttle.view().revision == before);
}

TEST_CASE("the station is forgotten on disconnect") {
  Rig rig;
  rig.reply("<iDCC-EX V-5.6.6 / FAKE>\n");
  rig.throttle.set_connected(false);
  CHECK(rig.throttle.view().station[0] == '\0');
  CHECK(rig.throttle.view().station_version[0] == 0);
  CHECK(rig.throttle.view().station_version[1] == 0);
  CHECK(rig.throttle.view().station_version[2] == 0);
}

}  // TEST_SUITE

TEST_SUITE("emergency stops") {

TEST_CASE("the encoder button stops that cab's loco at once") {
  Rig rig;
  loco_3(rig);
  rig.turn(Cab::A, 5);
  rig.take();
  const auto before = rig.throttle.view().revision;
  rig.press(Button::Encoder);
  CHECK(rig.take() == Sent{"<t 3 -1 1>\n"});
  CHECK(rig.cab(Cab::A).emergency_stop);
  CHECK(rig.cab(Cab::A).speed == 0);
  CHECK(rig.throttle.view().revision != before);
  rig.release(Button::Encoder);
  CHECK(rig.take().empty());
}

TEST_CASE("the cab's stop reaches every unit, facing applied") {
  Rig rig;
  consist_3_4015r(rig);
  rig.turn(Cab::A, 5);
  rig.take();
  rig.press(Button::Encoder);
  CHECK(rig.take() == Sent{"<t 3 -1 1>\n", "<t 4015 -1 0>\n"});
  CHECK_FALSE(rig.cab(Cab::A).drift);
  rig.reply("<l 3 0 129 0>\n<l 4015 0 1 0>\n");
  CHECK_FALSE(rig.cab(Cab::A).drift);
}

TEST_CASE("the cab's stop brings a drifted train back into line") {
  Rig rig;
  consist_3_4015r(rig);
  rig.reply("<l 4015 0 10 0>\n");  // someone runs 4015
  CHECK(rig.cab(Cab::A).drift);
  rig.press(Button::Encoder);
  CHECK_FALSE(rig.cab(Cab::A).drift);
}

TEST_CASE("a stopped unit that never reported shows drift if the lead is driven away") {
  Rig rig(/*connected=*/false);
  rig.keys("A3#");
  rig.reply("<l 3 0 128 0>\n");
  rig.keys("D5A22#1");  // added offline: nothing sent to 22 yet
  rig.throttle.set_connected(true);
  rig.reply("<l 3 0 128 0>\n");  // 22 never answers
  rig.press(Button::Encoder);
  rig.reply("<l 3 0 138 0>\n");  // someone runs the lead at 9
  CHECK(rig.cab(Cab::A).drift);
}

TEST_CASE("the cab's stop works before the loco's state is known") {
  Rig rig;
  rig.keys("A3#");
  rig.take();
  rig.press(Button::Encoder);
  CHECK(rig.take() == Sent{"<t 3 -1 1>\n"});
  CHECK(rig.cab(Cab::A).emergency_stop);
}

TEST_CASE("the cab's stop drops a speed change waiting for the rate limit") {
  Rig rig;
  loco_3(rig);
  rig.turn(Cab::A, 1);
  rig.turn(Cab::A, 1);
  rig.press(Button::Encoder);
  rig.take();
  rig.advance(50);
  CHECK(rig.take().empty());
  CHECK(rig.cab(Cab::A).speed == 0);
}

TEST_CASE("the cab's stop leaves the other cab alone") {
  Rig rig;
  loco_3(rig);
  rig.assign(Cab::B, 7, "<l 7 0 128 0>\n");
  rig.press(Button::Encoder, Cab::B);
  CHECK(rig.take() == Sent{"<t 7 -1 1>\n"});
  CHECK_FALSE(rig.cab(Cab::A).emergency_stop);
}

TEST_CASE("the cab's stop does nothing without a train") {
  Rig rig;
  rig.press(Button::Encoder);
  CHECK(rig.take().empty());
}

TEST_CASE("after the cab's stop, turning up resumes at once") {
  Rig rig;
  loco_3(rig);
  rig.turn(Cab::A, 5);
  rig.take();
  rig.press(Button::Encoder);
  rig.take();
  rig.turn(Cab::A, 2);
  CHECK(rig.take() == Sent{"<t 3 2 1>\n"});
  CHECK_FALSE(rig.cab(Cab::A).emergency_stop);
}

TEST_CASE("the cab's stop sends the train's direction") {
  Rig rig;
  loco_3(rig);
  rig.lever(Cab::A, Direction::Reverse);
  rig.turn(Cab::A, 3);
  rig.take();
  rig.press(Button::Encoder);
  CHECK(rig.take() == Sent{"<t 3 -1 0>\n"});
}

TEST_CASE("the layout stop stops every loco, then turns power off") {
  Rig rig;
  loco_3(rig);
  rig.assign(Cab::B, 7, "<l 7 0 128 0>\n");
  rig.turn(Cab::A, 5);
  rig.take();
  rig.press(Button::EmergencyStop);
  CHECK(rig.take() == Sent{"<!>\n", "<0>\n"});
  CHECK(rig.cab(Cab::A).emergency_stop);
  CHECK(rig.cab(Cab::A).speed == 0);
  CHECK(rig.cab(Cab::B).emergency_stop);
  rig.release(Button::EmergencyStop);
  CHECK(rig.take().empty());
}

TEST_CASE("the layout stop drops waiting speed changes and is not drift") {
  Rig rig;
  consist_3_4015r(rig);
  rig.turn(Cab::A, 1);
  rig.turn(Cab::A, 1);
  rig.press(Button::EmergencyStop);
  rig.take();
  rig.advance(50);
  CHECK(rig.take().empty());
  CHECK_FALSE(rig.cab(Cab::A).drift);
}

TEST_CASE("the layout stop works with no trains on the cabs") {
  Rig rig;
  rig.press(Button::EmergencyStop);
  CHECK(rig.take() == Sent{"<!>\n", "<0>\n"});
  CHECK_FALSE(rig.cab(Cab::A).emergency_stop);
}

TEST_CASE("while disconnected, stops show on the display but nothing is sent") {
  Rig rig(/*connected=*/false);
  rig.keys("A3#");
  rig.reply("<l 3 0 128 0>\n");
  rig.press(Button::EmergencyStop);
  CHECK(rig.cab(Cab::A).emergency_stop);
  rig.press(Button::Encoder);
  CHECK(rig.take().empty());
}

}  // TEST_SUITE
