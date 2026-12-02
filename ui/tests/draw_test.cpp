#include <doctest/doctest.h>

#include <string>

#include "art.hpp"
#include "dnt/ui.hpp"

using dnt::ui::Framebuffer;
using dnt::ui::Line;

TEST_SUITE("framebuffer") {

TEST_CASE("pixels are stored the way the SSD1309 reads them") {
  Framebuffer fb;
  fb.set(0, 0, true);
  CHECK(fb.bytes[0] == 0x01);
  fb.set(0, 7, true);
  CHECK(fb.bytes[0] == 0x81);
  fb.set(5, 8, true);  // page 1, column 5, top row
  CHECK(fb.bytes[128 + 5] == 0x01);
  fb.set(127, 63, true);  // last page, last column, bottom row
  CHECK(fb.bytes[7 * 128 + 127] == 0x80);
  CHECK(fb.get(127, 63));
  fb.set(0, 7, false);
  CHECK(fb.bytes[0] == 0x01);
  CHECK_FALSE(fb.get(0, 7));
}

TEST_CASE("outside the screen: set is ignored and get is false") {
  Framebuffer fb;
  fb.set(-1, 0, true);
  fb.set(0, -1, true);
  fb.set(128, 0, true);
  fb.set(0, 64, true);
  for (auto b : fb.bytes) CHECK(b == 0);
  CHECK_FALSE(fb.get(-1, 0));
  CHECK_FALSE(fb.get(0, -1));
  CHECK_FALSE(fb.get(128, 0));
  CHECK_FALSE(fb.get(0, 64));
}

TEST_CASE("outside the screen reads false even when the screen is lit") {
  Framebuffer fb;
  dnt::ui::fill(fb, 0, 0, 128, 64, true);
  CHECK_FALSE(fb.get(128, 0));
  CHECK_FALSE(fb.get(128, 63));
  CHECK_FALSE(fb.get(0, 64));
  CHECK_FALSE(fb.get(-1, 5));
  CHECK_FALSE(fb.get(5, -1));
}

TEST_CASE("clear darkens every pixel") {
  Framebuffer fb;
  dnt::ui::fill(fb, 0, 0, 128, 64, true);
  for (auto b : fb.bytes) CHECK(b == 0xFF);
  fb.clear();
  for (auto b : fb.bytes) CHECK(b == 0);
}

TEST_CASE("fill sets and clears rectangles, clipped to the screen") {
  Framebuffer fb;
  dnt::ui::fill(fb, 1, 1, 3, 2, true);
  CHECK(art(fb, 0, 0, 5, 4) ==
        ".....\n"
        ".###.\n"
        ".###.\n"
        ".....\n");
  dnt::ui::fill(fb, 2, 0, 1, 4, false);
  CHECK(art(fb, 0, 0, 5, 4) ==
        ".....\n"
        ".#.#.\n"
        ".#.#.\n"
        ".....\n");
  dnt::ui::fill(fb, 126, 62, 5, 5, true);
  CHECK(art(fb, 125, 61, 3, 3) ==
        "...\n"
        ".##\n"
        ".##\n");
}

}  // TEST_SUITE

TEST_SUITE("text") {

TEST_CASE("a glyph is drawn from its pixel art, with a column of space after") {
  Framebuffer fb;
  CHECK(dnt::ui::text(fb, 1, 1, "A") == 7);
  CHECK(art(fb, 0, 0, 8, 9) ==
        "........\n"
        "..###...\n"
        ".#...#..\n"
        ".#...#..\n"
        ".#####..\n"
        ".#...#..\n"
        ".#...#..\n"
        ".#...#..\n"
        "........\n");
}

TEST_CASE("characters advance six pixels") {
  Framebuffer fb;
  CHECK(dnt::ui::text(fb, 0, 0, "|||") == 18);
  CHECK(art(fb, 0, 0, 18, 1) == "..#.....#.....#...\n");
}

TEST_CASE("scale enlarges every pixel") {
  Framebuffer fb;
  CHECK(dnt::ui::text(fb, 0, 0, "-", 3) == 18);
  CHECK(art(fb, 0, 8, 18, 4) ==
        "..................\n"
        "###############...\n"
        "###############...\n"
        "###############...\n");
}

TEST_CASE("dark text on a lit background") {
  Framebuffer fb;
  dnt::ui::fill(fb, 0, 0, 6, 8, true);
  dnt::ui::text(fb, 0, 0, "-", 1, false);
  CHECK(art(fb, 0, 2, 6, 3) ==
        "######\n"
        ".....#\n"
        "######\n");
}

TEST_CASE("characters outside printable ASCII are drawn as ?") {
  Framebuffer a;
  Framebuffer b;
  dnt::ui::text(a, 0, 0, "\x01");
  dnt::ui::text(b, 0, 0, "?");
  CHECK(art(a, 0, 0, 6, 8) == art(b, 0, 0, 6, 8));
  dnt::ui::text(a, 0, 0, "\x7f");
  CHECK(art(a, 0, 0, 6, 8) == art(b, 0, 0, 6, 8));
}

TEST_CASE("text is clipped at the screen's edges") {
  Framebuffer fb;
  CHECK(dnt::ui::text(fb, 124, 60, "AB") == 136);
  CHECK(fb.get(124, 61));  // A's left edge, second row
}

TEST_CASE("text width leaves out the trailing space") {
  CHECK(dnt::ui::text_width("") == 0);
  CHECK(dnt::ui::text_width("A") == 5);
  CHECK(dnt::ui::text_width("ABC") == 17);
  CHECK(dnt::ui::text_width("12", 3) == 33);
}

TEST_CASE("every printable character has a glyph, and they differ") {
  Framebuffer seen[95];
  for (int c = 32; c <= 126; ++c) {
    const char s[2] = {static_cast<char>(c), '\0'};
    dnt::ui::text(seen[c - 32], 0, 0, s);
  }
  for (int i = 1; i < 95; ++i) {
    CAPTURE(static_cast<char>(i + 32));
    CHECK(art(seen[i], 0, 0, 5, 7) != art(seen[0], 0, 0, 5, 7));  // not blank
    for (int j = 1; j < i; ++j) CHECK(art(seen[i], 0, 0, 5, 7) != art(seen[j], 0, 0, 5, 7));
  }
}

}  // TEST_SUITE

TEST_SUITE("wrapping") {

std::string lines(const char* s, std::size_t columns, std::size_t max = 4) {
  Line out[4];
  const std::size_t n = dnt::ui::wrap(s, columns, out, max);
  std::string r;
  for (std::size_t i = 0; i < n && i < max; ++i) {
    r += std::string(s + out[i].start, out[i].length) + "|";
  }
  return r;
}

TEST_CASE("short text is one line") {
  CHECK(lines("Cab A address: 40", 21) == "Cab A address: 40|");
}

TEST_CASE("long text breaks at spaces, which are dropped") {
  CHECK(lines("Prog: 1 read 2 write 3 addr 4 set", 21) == "Prog: 1 read 2 write|3 addr 4 set|");
  CHECK(lines("aaa bbb", 3) == "aaa|bbb|");
}

TEST_CASE("a line that would end mid-word ends at the last space instead") {
  CHECK(lines("aaa bbbb", 6) == "aaa|bbbb|");
  CHECK(lines("CV 29: no answer from loco", 21) == "CV 29: no answer from|loco|");
  CHECK(lines("a bc defg", 6) == "a bc|defg|");
}

TEST_CASE("a word longer than a line is broken mid-word") {
  CHECK(lines("abcdefgh", 3) == "abc|def|gh|");
  CHECK(lines("ab abcdefgh", 3) == "ab|abc|def|gh|");
}

TEST_CASE("only max_lines are filled; the count says there was more") {
  Line out[3];
  out[2] = Line{99, 99};
  CHECK(dnt::ui::wrap("a b c d", 1, out, 2) == 4);
  CHECK(out[1].start == 2);
  CHECK(out[2].start == 99);  // untouched
}

TEST_CASE("empty text has no lines") {
  CHECK(lines("", 21).empty());
  CHECK(lines("   ", 21).empty());
}

TEST_CASE("spaces at the end of a line are dropped") {
  CHECK(lines("Menu: ", 21) == "Menu:|");
  CHECK(lines("ab  cd", 3) == "ab|cd|");
}

}  // TEST_SUITE
