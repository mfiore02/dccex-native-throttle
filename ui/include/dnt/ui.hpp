// How the throttle's display looks: draws the core's View into a 128 x 64
// one-bit framebuffer. Shared by every product, so the CLI shows exactly what
// the OLED will. Freestanding and heap-free, like the core.
#pragma once

#include <cstddef>
#include <cstdint>

#include "dnt/throttle.hpp"

namespace dnt {
namespace ui {

constexpr int kWidth = 128;
constexpr int kHeight = 64;
constexpr int kCharWidth = 6;   // a 5 x 7 glyph and its spacing
constexpr int kCharHeight = 8;

// Pixels in the SSD1309's own layout: 8 pages of 8 rows; in each page one
// byte per column, bit 0 the top row. The Pico sends `bytes` unchanged.
struct Framebuffer {
  std::uint8_t bytes[kWidth * kHeight / 8] = {};

  void clear() noexcept;
  bool get(int x, int y) const noexcept;  // false outside the screen
  void set(int x, int y, bool on) noexcept;  // ignored outside the screen
};

// Sets or clears a rectangle.
void fill(Framebuffer& fb, int x, int y, int width, int height, bool on) noexcept;

// Draws text with its top-left corner at (x, y), each pixel `scale` x `scale`.
// `on` false draws dark text, for use on a lit background. Returns the x
// just past the text.
int text(Framebuffer& fb, int x, int y, const char* s, int scale = 1, bool on = true) noexcept;

// Width of text as drawn, without the spacing after its last character.
int text_width(const char* s, int scale = 1) noexcept;

// A line of wrapped text: where it starts in the source, and its length.
struct Line {
  std::size_t start = 0;
  std::size_t length = 0;
};

// Breaks `s` into lines of at most `columns` characters, at spaces where it
// can and mid-word where it must. Spaces at a break are dropped. Returns the
// number of lines; at most `max_lines` are filled, and the rest is not shown.
std::size_t wrap(const char* s, std::size_t columns, Line* lines, std::size_t max_lines) noexcept;

// Draws the whole screen for `view`.
void render(const View& view, Framebuffer& fb) noexcept;

}  // namespace ui
}  // namespace dnt
