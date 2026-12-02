#include <doctest/doctest.h>

#include <string>

#include "display.hpp"

using cli::Controls;
using dnt::Button;
using dnt::Cab;

namespace {

// Display width of a string: escape sequences take none; every other
// character, including the box and block characters, takes one column.
int columns(const std::string& s) {
  int n = 0;
  for (std::size_t i = 0; i < s.size(); ++i) {
    const auto c = static_cast<unsigned char>(s[i]);
    if (c == 0x1b) {
      while (i < s.size() && !(s[i] >= 'A' && s[i] <= 'Z') && !(s[i] >= 'a' && s[i] <= 'z')) ++i;
      continue;
    }
    if ((c & 0xC0) != 0x80) ++n;  // count UTF-8 lead bytes only
  }
  return n;
}

const std::string kReverse = "\x1b[7m";
const std::string kNormal = "\x1b[27m";

}  // namespace

TEST_SUITE("display mode") {

TEST_CASE("the OLED as half-blocks: two pixel rows per line") {
  dnt::ui::Framebuffer fb;
  fb.set(0, 0, true);   // top only
  fb.set(1, 1, true);   // bottom only
  fb.set(2, 0, true);   // both
  fb.set(2, 1, true);
  fb.set(127, 63, true);
  const auto rows = cli::oled_rows(fb);
  REQUIRE(rows.size() == 32);
  CHECK(rows[0].substr(0, 3 * 3 + 1) == "▀▄█ ");  // block characters are 3 bytes, a space 1
  CHECK(rows[0].substr(9, 1) == " ");
  for (const auto& r : rows) CHECK(columns(r) == 128);
  CHECK(rows[31].substr(rows[31].size() - 3) == "▄");
}

TEST_CASE("a cab's controls: selection, lever and held buttons") {
  dnt::View v;
  v.cabs[0].lever = dnt::Direction::Forward;
  v.cabs[1].lever = dnt::Direction::Neutral;
  Controls c;
  CHECK(cli::cab_controls(v, Cab::A, c) ==
        "▶ Cab A  lever " + kReverse + "F" + kNormal + " N R   h horn  b bell  j F-A  k F-B  x stop");
  CHECK(cli::cab_controls(v, Cab::B, c) ==
        "  Cab B  lever F " + kReverse + "N" + kNormal + " R   h horn  b bell  j F-A  k F-B  x stop");
  c.selected = Cab::B;
  c.held[1][static_cast<int>(Button::Horn)] = true;
  c.held[1][static_cast<int>(Button::Encoder)] = true;
  v.cabs[1].lever = dnt::Direction::Reverse;
  CHECK(cli::cab_controls(v, Cab::B, c) ==
        "▶ Cab B  lever F N " + kReverse + "R" + kNormal + "   " + kReverse + "h horn" + kNormal +
            "  b bell  j F-A  k F-B  " + kReverse + "x stop" + kNormal);
  c.held[1][static_cast<int>(Button::Bell)] = true;
  c.held[1][static_cast<int>(Button::FunctionA)] = true;
  c.held[1][static_cast<int>(Button::FunctionB)] = true;
  const std::string all = cli::cab_controls(v, Cab::B, c);
  for (const char* b : {"b bell", "j F-A", "k F-B"}) CHECK(all.find(kReverse + b + kNormal) != std::string::npos);
  CHECK(cli::cab_controls(v, Cab::A, c).find(kReverse + "h horn") == std::string::npos);
}

TEST_CASE("the frame: exactly 40 lines, none wider than 132") {
  dnt::View v;
  std::deque<std::string> messages{"one", "two", "three", "four"};
  const auto frame = cli::display_frame(v, Controls{}, "", false, messages);
  REQUIRE(frame.size() == 40);
  for (const auto& line : frame) CHECK(columns(line) <= 132);
}

TEST_CASE("the frame: the OLED boxed, then controls, legend, command line and messages") {
  dnt::View v;
  v.connected = true;
  dnt::ui::Framebuffer fb;
  dnt::ui::render(v, fb);
  const auto rows = cli::oled_rows(fb);
  std::deque<std::string> messages{"connected to x:1", "station: DCC-EX"};
  const auto frame = cli::display_frame(v, Controls{}, "", false, messages);
  CHECK(frame[0].rfind("┌", 0) == 0);
  CHECK(columns(frame[0]) == 130);
  for (std::size_t r = 0; r < 32; ++r) {
    CAPTURE(r);
    CHECK(frame[1 + r].find(rows[r]) != std::string::npos);
    CHECK(columns(frame[1 + r]) == 130);
  }
  CHECK(frame[33].rfind("└", 0) == 0);
  CHECK(frame[35].find("Cab A") != std::string::npos);
  CHECK(frame[36].find("Cab B") != std::string::npos);
  CHECK(frame[37].find("Tab") != std::string::npos);
  CHECK(frame[38] == " station: DCC-EX");   // newest message first
  CHECK(frame[39] == " connected to x:1");
}

TEST_CASE("the frame: an open command line takes the first message line") {
  std::deque<std::string> messages{"older", "newest"};
  const auto frame = cli::display_frame(dnt::View{}, Controls{}, "route 8 tr", true, messages);
  CHECK(frame[38] == " :route 8 tr");
  CHECK(frame[39] == " newest");
}

TEST_CASE("too small: says what is needed and what there is") {
  CHECK(cli::too_small_message(80, 24) ==
        "Display mode needs a terminal of at least 132 x 40; this one is 80 x 24. "
        "Enlarge the window, or run without --display.");
}

}  // TEST_SUITE
