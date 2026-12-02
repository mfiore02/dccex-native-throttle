#include "display.hpp"

namespace cli {
namespace {

const char* const kReverse = "\x1b[7m";
const char* const kNormal = "\x1b[27m";

std::string marked(const std::string& s, bool on) { return on ? kReverse + s + kNormal : s; }

std::string repeat(const char* s, int n) {
  std::string r;
  for (int i = 0; i < n; ++i) r += s;
  return r;
}

}  // namespace

std::vector<std::string> oled_rows(const dnt::ui::Framebuffer& fb) {
  std::vector<std::string> rows;
  for (int y = 0; y < dnt::ui::kHeight; y += 2) {
    std::string line;
    for (int x = 0; x < dnt::ui::kWidth; ++x) {
      const bool top = fb.get(x, y);
      const bool bottom = fb.get(x, y + 1);
      line += top && bottom ? "█" : top ? "▀" : bottom ? "▄" : " ";
    }
    rows.push_back(line);
  }
  return rows;
}

std::string cab_controls(const dnt::View& view, dnt::Cab cab, const Controls& controls) {
  const auto i = static_cast<std::size_t>(cab);
  const dnt::Direction lever = view.cabs[i].lever;
  const auto held = [&](dnt::Button b) { return controls.held[i][static_cast<int>(b)]; };
  std::string s = controls.selected == cab ? "▶ " : "  ";
  s += i == 0 ? "Cab A" : "Cab B";
  s += "  lever " + marked("F", lever == dnt::Direction::Forward) + " " +
       marked("N", lever == dnt::Direction::Neutral) + " " + marked("R", lever == dnt::Direction::Reverse);
  s += "   " + marked("h horn", held(dnt::Button::Horn));
  s += "  " + marked("b bell", held(dnt::Button::Bell));
  s += "  " + marked("j F-A", held(dnt::Button::FunctionA));
  s += "  " + marked("k F-B", held(dnt::Button::FunctionB));
  s += "  " + marked("x stop", held(dnt::Button::Encoder));
  return s;
}

std::vector<std::string> display_frame(const dnt::View& view, const Controls& controls,
                                       const std::string& command_line, bool command_open,
                                       const std::deque<std::string>& messages) {
  dnt::ui::Framebuffer fb;
  dnt::ui::render(view, fb);

  std::vector<std::string> frame;
  const char* title = "─ 128 x 64 ";
  frame.push_back(std::string("┌") + title + repeat("─", dnt::ui::kWidth - 11) + "┐");
  // Lit pixels in bright white, as on the panel.
  for (const std::string& row : oled_rows(fb)) frame.push_back("│\x1b[97m" + row + "\x1b[39m│");
  frame.push_back("└" + repeat("─", dnt::ui::kWidth) + "┘");
  frame.push_back("");
  frame.push_back(" " + cab_controls(view, dnt::Cab::A, controls));
  frame.push_back(" " + cab_controls(view, dnt::Cab::B, controls));
  frame.push_back(
      " Up/Down speed  Tab cab  f/n/r lever  keypad 0-9 * # A-D  ! layout stop  : command  Ctrl-C quit");

  // Newest first, under the command line when it is open.
  std::vector<std::string> bottom;
  if (command_open) bottom.push_back(":" + command_line);
  for (auto it = messages.rbegin(); it != messages.rend() && bottom.size() < 2; ++it) bottom.push_back(*it);
  while (bottom.size() < 2) bottom.push_back("");
  for (const std::string& line : bottom) {
    // Messages are cut to the frame's width.
    std::string text = line.empty() ? std::string() : " " + line;
    if (text.size() > static_cast<std::size_t>(kDisplayColumns)) text.resize(kDisplayColumns);
    frame.push_back(text);
  }
  return frame;
}

std::string too_small_message(int columns, int rows) {
  return "Display mode needs a terminal of at least " + std::to_string(kDisplayColumns) + " x " +
         std::to_string(kDisplayRows) + "; this one is " + std::to_string(columns) + " x " +
         std::to_string(rows) + ". Enlarge the window, or run without --display.";
}

}  // namespace cli
