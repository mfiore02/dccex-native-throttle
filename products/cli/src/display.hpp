// Display mode: the OLED drawn pixel for pixel in the terminal, with the
// physical throttle's controls beneath it.
#pragma once

#include <deque>
#include <string>
#include <vector>

#include "dnt/throttle.hpp"
#include "dnt/ui.hpp"

namespace cli {

// The terminal size display mode needs.
constexpr int kDisplayColumns = 132;
constexpr int kDisplayRows = 40;

// The OLED as 32 lines of 128 half-block characters, two pixel rows per
// line: '█' both lit, '▀' top only, '▄' bottom only, ' ' neither.
std::vector<std::string> oled_rows(const dnt::ui::Framebuffer& fb);

// What the controls are doing: the selected cab and the buttons held.
struct Controls {
  dnt::Cab selected = dnt::Cab::A;
  bool held[dnt::kCabCount][6] = {};  // by dnt::Button
};

// One cab's controls, e.g. "▶ Cab A  lever F N R  h horn  b bell ...", with
// the lever's position and held buttons in reverse video.
std::string cab_controls(const dnt::View& view, dnt::Cab cab, const Controls& controls);

// The whole frame: the boxed OLED, both cabs' controls and the key legend,
// then two lines: the open command line or the newest message, then the
// next newest. `messages` is oldest first. Exactly kDisplayRows lines, none
// wider than kDisplayColumns.
std::vector<std::string> display_frame(const dnt::View& view, const Controls& controls,
                                       const std::string& command_line, bool command_open,
                                       const std::deque<std::string>& messages);

// Shown instead of the frame when the terminal is too small.
std::string too_small_message(int columns, int rows);

}  // namespace cli
