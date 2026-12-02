// The screen layout. Golden files hold whole screens; the other tests check
// the layout's rules one at a time, so a regression says what broke.
#include <doctest/doctest.h>

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "art.hpp"
#include "dnt/ui.hpp"
#include "scenarios.hpp"

using dnt::ui::Framebuffer;

namespace {

Framebuffer drawn(const dnt::View& v) {
  Framebuffer fb;
  dnt::ui::render(v, fb);
  return fb;
}

// Whether `s` appears at (x, y) exactly as text() draws it.
bool shows(const Framebuffer& fb, int x, int y, const char* s, int scale = 1) {
  Framebuffer expected;
  dnt::ui::text(expected, x, y, s, scale);
  const int w = dnt::ui::text_width(s, scale);
  return art(fb, x, y, w, 7 * scale) == art(expected, x, y, w, 7 * scale);
}

// Whether a region is dark.
bool blank(const Framebuffer& fb, int x, int y, int w, int h) {
  for (int r = y; r < y + h; ++r)
    for (int c = x; c < x + w; ++c)
      if (fb.get(c, r)) return false;
  return true;
}

dnt::View one_loco(std::uint16_t address, std::uint8_t speed) {
  dnt::View v = scenario::online();
  scenario::train(v.cabs[0], {{address, false}});
  scenario::running(v.cabs[0], speed, true);
  return v;
}

}  // namespace

TEST_SUITE("screen: golden") {

TEST_CASE("every scenario matches its golden screen") {
  const bool update = std::getenv("DNT_UPDATE_GOLDEN") != nullptr;
  for (const auto& sc : scenario::all()) {
    CAPTURE(sc.name);
    const std::string path = std::string(DNT_UI_GOLDEN_DIR) + "/" + sc.name + ".txt";
    const std::string actual = art(drawn(sc.view));
    if (update) {
      std::ofstream(path) << actual;
      continue;
    }
    std::ifstream in(path);
    REQUIRE_MESSAGE(in.good(), "missing golden file; run with DNT_UPDATE_GOLDEN=1 to create it");
    std::stringstream expected;
    expected << in.rdbuf();
    CHECK(actual == expected.str());
  }
}

}  // TEST_SUITE

TEST_SUITE("screen: layout") {

TEST_CASE("status bar: power, programming and connection") {
  dnt::View v = scenario::online();
  CHECK(shows(drawn(v), 1, 0, "PWR ON"));
  CHECK(shows(drawn(v), 127 - dnt::ui::text_width("ONLINE"), 0, "ONLINE"));
  v.power = dnt::Power::Off;
  CHECK(shows(drawn(v), 1, 0, "PWR OFF"));
  v.power = dnt::Power::Partial;
  CHECK(shows(drawn(v), 1, 0, "PWR PART"));
  v.power = dnt::Power::Unknown;
  v.connected = false;
  CHECK(shows(drawn(v), 1, 0, "PWR ?"));
  CHECK(shows(drawn(v), 127 - dnt::ui::text_width("OFFLINE"), 0, "OFFLINE"));
  const int prog_x = (128 - dnt::ui::text_width("PROG")) / 2;
  CHECK(blank(drawn(v), prog_x, 0, 23, 7));
  v.program_busy = true;
  CHECK(shows(drawn(v), prog_x, 0, "PROG"));
}

TEST_CASE("a rule under the status bar and a divider between the cabs") {
  const Framebuffer fb = drawn(dnt::View{});
  for (int x = 0; x < 128; ++x) CHECK(fb.get(x, 8));
  for (int y = 9; y <= 47; ++y) CHECK(fb.get(63, y));
  CHECK_FALSE(fb.get(63, 48));
}

TEST_CASE("empty cabs show their name and no train") {
  const Framebuffer fb = drawn(dnt::View{});
  CHECK(shows(fb, 1, 10, "Cab A"));
  CHECK(shows(fb, 66, 10, "Cab B"));
  CHECK(shows(fb, 1, 25, "no train"));
  CHECK(shows(fb, 66, 25, "no train"));
}

TEST_CASE("the train: units joined by +, reversed marked r") {
  dnt::View v = one_loco(3, 0);
  scenario::train(v.cabs[1], {{4014, false}, {22, true}});
  scenario::running(v.cabs[1], 0, true);
  const Framebuffer fb = drawn(v);
  CHECK(shows(fb, 1, 10, "3"));
  CHECK(shows(fb, 66, 10, "4014+22r"));
}

TEST_CASE("a train that does not fit shows its lead and a count") {
  dnt::View v = scenario::online();
  scenario::train(v.cabs[0], {{4015, true}, {4016, false}, {4017, false}});
  scenario::running(v.cabs[0], 0, true);
  CHECK(shows(drawn(v), 1, 10, "4015r +2"));
  scenario::train(v.cabs[0], {{401, false}, {4016, false}});  // 10 characters: fits
  CHECK(shows(drawn(v), 1, 10, "401+4016"));
}

TEST_CASE("exactly ten characters fit") {
  dnt::View v = scenario::online();
  scenario::train(v.cabs[0], {{4015, false}, {10239, false}});  // "4015+10239"
  scenario::running(v.cabs[0], 0, true);
  CHECK(shows(drawn(v), 1, 10, "4015+10239"));
  scenario::train(v.cabs[0], {{4015, true}, {10239, false}});  // 11: too long
  CHECK(shows(drawn(v), 1, 10, "4015r +1"));
}

TEST_CASE("speed: 3x digits ending at the same place, a plain zero") {
  Framebuffer fb = drawn(one_loco(3, 7));
  CHECK(shows(fb, 1 + 51 - dnt::ui::text_width("7", 3), 18, "7", 3));
  fb = drawn(one_loco(3, 126));
  CHECK(shows(fb, 1, 18, "126", 3));
  fb = drawn(one_loco(3, 0));
  CHECK_FALSE(shows(fb, 1 + 51 - 15, 18, "0", 3));  // not the slashed zero
  CHECK(fb.get(1 + 51 - 15 + 3, 18));              // but a zero: its top bar
  CHECK_FALSE(fb.get(1 + 51 - 15 + 6, 18 + 9));     // and an empty middle
}

TEST_CASE("direction: an arrow for the train's way, N for a lever in neutral") {
  dnt::View v = one_loco(3, 5);
  Framebuffer fb = drawn(v);
  // The arrow's widest column is on the side it points away from.
  CHECK(fb.get(55, 22));
  CHECK(fb.get(55, 34));
  CHECK_FALSE(fb.get(61, 22));
  CHECK(fb.get(61, 28));
  v.cabs[0].forward = false;
  fb = drawn(v);
  CHECK(fb.get(61, 22));
  CHECK(fb.get(61, 34));
  CHECK_FALSE(fb.get(55, 22));
  CHECK(fb.get(55, 28));
  v.cabs[0].lever = dnt::Direction::Neutral;
  fb = drawn(v);
  CHECK(shows(fb, 56, 25, "N"));
  CHECK_FALSE(fb.get(61, 22));
}

TEST_CASE("the right cab is drawn in the right panel") {
  dnt::View v = scenario::online();
  scenario::train(v.cabs[1], {{4014, false}});
  scenario::running(v.cabs[1], 45, false);
  const Framebuffer fb = drawn(v);
  CHECK(shows(fb, 66, 18 + 0, "45", 3) == false);  // right-aligned, not at the left
  CHECK(shows(fb, 66 + 51 - dnt::ui::text_width("45", 3), 18, "45", 3));
  CHECK(shows(fb, 1, 10, "Cab A"));
}

TEST_CASE("before the state is known: ? and waiting") {
  dnt::View v = scenario::online();
  scenario::train(v.cabs[0], {{3, false}});
  const Framebuffer fb = drawn(v);
  CHECK(shows(fb, 1 + 51 - 15, 18, "?", 3));
  CHECK(shows(fb, 1, 40, "waiting"));
  CHECK(blank(fb, 55, 20, 7, 18));  // no arrow
}

TEST_CASE("state line: STOP reversed over DRIFT over functions") {
  dnt::View v = one_loco(3, 0);
  v.cabs[0].functions = 0x5;
  CHECK(shows(drawn(v), 1, 40, "F0 2"));
  v.cabs[0].drift = true;
  CHECK(shows(drawn(v), 1, 40, "DRIFT"));
  v.cabs[0].emergency_stop = true;
  const Framebuffer fb = drawn(v);
  CHECK(fb.get(0, 39));   // the lit bar, the panel's width
  CHECK(fb.get(61, 47));
  CHECK_FALSE(fb.get(64, 39));  // not across the divider
  const int x = 1 + (61 - dnt::ui::text_width("STOP")) / 2;
  CHECK(fb.get(x, 40));         // S's top row is ".####": its blank corner stays lit
  CHECK_FALSE(fb.get(x + 1, 40));  // and its first stroke is dark: dark text on the bar
}

TEST_CASE("functions: as many as fit, then >") {
  dnt::View v = one_loco(3, 0);
  v.cabs[0].functions = 1u << 28;
  CHECK(shows(drawn(v), 1, 40, "F28"));
  v.cabs[0].functions = (1u << 10) | (1u << 11) | (1u << 12);
  CHECK(shows(drawn(v), 1, 40, "F10 11 12"));
  v.cabs[0].functions |= 1u << 13;
  CHECK(shows(drawn(v), 1, 40, "F10 11 12>"));
  v.cabs[0].functions = 0;
  CHECK(blank(drawn(v), 0, 40, 62, 7));
}

TEST_CASE("bottom: the prompt over the programming line, wrapped on two lines") {
  dnt::View v = scenario::online();
  scenario::copy(v.program, "CV 29 = 6");
  CHECK(shows(drawn(v), 1, 49, "CV 29 = 6"));
  scenario::copy(v.prompt, "Prog: 1 read 2 write 3 addr 4 set");
  const Framebuffer fb = drawn(v);
  CHECK(shows(fb, 1, 49, "Prog: 1 read 2 write"));
  CHECK(shows(fb, 1, 57, "3 addr 4 set"));
}

TEST_CASE("render replaces the whole screen") {
  Framebuffer fb;
  dnt::ui::fill(fb, 0, 0, 128, 64, true);
  dnt::ui::render(dnt::View{}, fb);
  CHECK_FALSE(fb.get(127, 63));
  CHECK_FALSE(fb.get(30, 30));
}

}  // TEST_SUITE
