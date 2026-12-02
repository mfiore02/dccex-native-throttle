// The 5 x 7 font. Internal to the ui library.
#pragma once

#include <cstdint>

namespace dnt {
namespace ui {

constexpr int kGlyphWidth = 5;
constexpr int kGlyphHeight = 7;

// A zero without the slash, for the big speed digits, where it cannot be
// mistaken for an O and a slashed zero would read as a symbol.
constexpr char kPlainZero = '\x1f';

// Seven rows for `c`, bit 4 the leftmost column. Anything else outside
// printable ASCII is drawn as '?'.
const std::uint8_t* glyph(char c) noexcept;

}  // namespace ui
}  // namespace dnt
