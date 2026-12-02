// Test helper: a framebuffer region as text, '#' for a lit pixel.
#pragma once

#include <string>

#include "dnt/ui.hpp"

inline std::string art(const dnt::ui::Framebuffer& fb, int x, int y, int width, int height) {
  std::string s;
  for (int row = y; row < y + height; ++row) {
    for (int col = x; col < x + width; ++col) s += fb.get(col, row) ? '#' : '.';
    s += '\n';
  }
  return s;
}

inline std::string art(const dnt::ui::Framebuffer& fb) { return art(fb, 0, 0, dnt::ui::kWidth, dnt::ui::kHeight); }
