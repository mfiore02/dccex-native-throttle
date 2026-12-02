#include "dnt/ui.hpp"

#include "font.hpp"

namespace dnt {
namespace ui {

void Framebuffer::clear() noexcept {
  for (auto& b : bytes) b = 0;
}

bool Framebuffer::get(int x, int y) const noexcept {
  if (x < 0 || x >= kWidth || y < 0 || y >= kHeight) return false;
  return ((bytes[(y / 8) * kWidth + x] >> (y % 8)) & 1) != 0;
}

void Framebuffer::set(int x, int y, bool on) noexcept {
  if (x < 0 || x >= kWidth || y < 0 || y >= kHeight) return;
  std::uint8_t& b = bytes[(y / 8) * kWidth + x];
  const auto bit = static_cast<std::uint8_t>(1u << (y % 8));
  b = on ? static_cast<std::uint8_t>(b | bit) : static_cast<std::uint8_t>(b & ~bit);
}

void fill(Framebuffer& fb, int x, int y, int width, int height, bool on) noexcept {
  for (int row = y; row < y + height; ++row) {
    for (int col = x; col < x + width; ++col) fb.set(col, row, on);
  }
}

int text(Framebuffer& fb, int x, int y, const char* s, int scale, bool on) noexcept {
  for (; *s != '\0'; ++s) {
    const std::uint8_t* rows = glyph(*s);
    for (int gy = 0; gy < kGlyphHeight; ++gy) {
      for (int gx = 0; gx < kGlyphWidth; ++gx) {
        if ((rows[gy] >> (kGlyphWidth - 1 - gx)) & 1) fill(fb, x + gx * scale, y + gy * scale, scale, scale, on);
      }
    }
    x += kCharWidth * scale;
  }
  return x;
}

int text_width(const char* s, int scale) noexcept {
  int n = 0;
  while (s[n] != '\0') ++n;
  return n == 0 ? 0 : (n * kCharWidth - (kCharWidth - kGlyphWidth)) * scale;
}

std::size_t wrap(const char* s, std::size_t columns, Line* lines, std::size_t max_lines) noexcept {
  std::size_t count = 0;
  std::size_t i = 0;
  for (;;) {
    while (s[i] == ' ') ++i;  // a line never starts with a space
    if (s[i] == '\0') return count;
    const std::size_t start = i;
    // The longest run that fits, then back up to its last space if the
    // text goes on mid-word.
    std::size_t end = start;
    while (s[end] != '\0' && end - start < columns) ++end;
    if (s[end] != '\0' && s[end] != ' ') {
      std::size_t space = end;
      while (space > start && s[space] != ' ') --space;
      if (space > start) end = space;
    }
    i = end;
    while (end > start && s[end - 1] == ' ') --end;  // nor ends with one
    if (count < max_lines) lines[count] = Line{start, end - start};
    ++count;
  }
}

}  // namespace ui
}  // namespace dnt
