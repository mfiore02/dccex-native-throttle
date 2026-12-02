// The screen layout: see "Display" in docs/spec.typ.

#include "dnt/ui.hpp"

#include "font.hpp"

namespace dnt {
namespace ui {
namespace {

// Rows.
constexpr int kStatusY = 0;     // status bar text
constexpr int kRuleY = 8;       // under the status bar
constexpr int kTrainY = 10;     // the train's units
constexpr int kSpeedY = 18;     // speed digits, 3x: rows 18-38
constexpr int kSpeedScale = 3;
constexpr int kStateY = 40;     // the cab's state line; a STOP badge fills rows 39-47
constexpr int kCabBottom = 47;  // last row of the cab panels
constexpr int kBottomY[2] = {49, 57};

// Columns. Each cab panel's content starts at its left and is kPanelWidth wide.
constexpr int kDividerX = 63;
constexpr int kPanelLeft[kCabCount] = {1, 66};
constexpr int kPanelWidth = 61;
constexpr int kPanelChars = 10;         // characters that fit in a panel
constexpr int kSpeedRight = 51;         // speed digits end here, from the panel's left
constexpr int kArrowLeft = 54;          // the direction arrow, 7 wide and 13 tall
constexpr int kArrowHalfHeight = 6;
constexpr int kLineChars = kWidth / kCharWidth;  // 21

// A small fixed-size string builder.
struct Str {
  char s[48] = {};
  std::size_t n = 0;
  Str& add(char c) noexcept {
    if (n + 1 < sizeof s) s[n++] = c;  // s starts zeroed, so it stays terminated
    return *this;
  }
  Str& add(const char* t) noexcept {
    while (*t != '\0') add(*t++);
    return *this;
  }
  Str& num(std::uint32_t v) noexcept {
    char digits[10];
    std::size_t count = 0;
    do {
      digits[count++] = static_cast<char>('0' + v % 10);
      v /= 10;
    } while (v != 0);
    while (count > 0) add(digits[--count]);
    return *this;
  }
};

void status_bar(const View& view, Framebuffer& fb) noexcept {
  const char* power = view.power == Power::On    ? "PWR ON"
                      : view.power == Power::Off ? "PWR OFF"
                      : view.power == Power::Partial ? "PWR PART"
                                                     : "PWR ?";
  text(fb, 1, kStatusY, power);
  // Plain text: reversed letters on the screen's top edge lose their tops.
  if (view.program_busy) text(fb, (kWidth - text_width("PROG")) / 2, kStatusY, "PROG");
  const char* link = view.connected ? "ONLINE" : "OFFLINE";
  text(fb, kWidth - 1 - text_width(link), kStatusY, link);
  fill(fb, 0, kRuleY, kWidth, 1, true);
}

// The train's units, or the lead and how many more if they do not fit.
Str train_text(const CabView& c) noexcept {
  Str all;
  for (std::size_t u = 0; u < c.unit_count; ++u) {
    if (u > 0) all.add('+');
    all.num(c.units[u].address);
    if (c.units[u].reversed) all.add('r');
  }
  if (all.n <= static_cast<std::size_t>(kPanelChars)) return all;
  Str short_form;
  short_form.num(c.units[0].address);
  if (c.units[0].reversed) short_form.add('r');
  short_form.add(" +").num(static_cast<std::uint32_t>(c.unit_count - 1));
  return short_form;
}

// The functions that are on, "F0 1 3", cut short with '>' if they do not fit.
Str function_text(std::uint32_t functions) noexcept {
  Str s;
  for (std::uint32_t f = 0; f <= kMaxFunction; ++f) {
    if (((functions >> f) & 1u) == 0) continue;
    Str next;
    next.add(s.n == 0 ? "F" : " ").num(f);
    if (s.n + next.n > static_cast<std::size_t>(kPanelChars) - 1) {
      s.add('>');
      break;
    }
    s.add(next.s);
  }
  return s;
}

// A solid triangle pointing right (or left), centred on row `mid`.
void arrow(Framebuffer& fb, int x, int mid, bool right) noexcept {
  for (int i = 0; i <= kArrowHalfHeight; ++i) {
    const int col = right ? x + i : x + kArrowHalfHeight - i;
    const int half = kArrowHalfHeight - i;
    fill(fb, col, mid - half, 1, 2 * half + 1, true);
  }
}

void cab_panel(const CabView& c, std::size_t i, Framebuffer& fb) noexcept {
  const int left = kPanelLeft[i];
  if (c.unit_count == 0) {
    const char name[] = {'C', 'a', 'b', ' ', i == 0 ? 'A' : 'B', '\0'};
    text(fb, left, kTrainY, name);
    text(fb, left, kSpeedY + 7, "no train");
    return;
  }
  text(fb, left, kTrainY, train_text(c).s);

  const int speed_mid = kSpeedY + (kGlyphHeight * kSpeedScale) / 2;
  if (!c.known) {
    text(fb, left + kSpeedRight - text_width("?", kSpeedScale), kSpeedY, "?", kSpeedScale);
  } else {
    Str speed;
    speed.num(c.speed);
    for (std::size_t k = 0; k < speed.n; ++k) {
      if (speed.s[k] == '0') speed.s[k] = kPlainZero;
    }
    text(fb, left + kSpeedRight - text_width(speed.s, kSpeedScale), kSpeedY, speed.s, kSpeedScale);
    if (c.lever == Direction::Neutral) {
      text(fb, left + kArrowLeft + 1, speed_mid - 3, "N");
    } else {
      arrow(fb, left + kArrowLeft, speed_mid, c.forward);
    }
  }

  if (c.emergency_stop) {
    fill(fb, left - 1, kStateY - 1, kPanelWidth + 1, kCabBottom - kStateY + 2, true);
    text(fb, left + (kPanelWidth - text_width("STOP")) / 2, kStateY, "STOP", 1, false);
  } else if (c.drift) {
    text(fb, left, kStateY, "DRIFT");
  } else if (!c.known) {
    text(fb, left, kStateY, "waiting");
  } else {
    text(fb, left, kStateY, function_text(c.functions).s);
  }
}

// The keypad prompt while an entry is open, otherwise the programming line.
void bottom_lines(const View& view, Framebuffer& fb) noexcept {
  const char* s = view.prompt[0] != '\0' ? view.prompt : view.program;
  Line lines[2];
  const std::size_t count = wrap(s, kLineChars, lines, 2);
  for (std::size_t l = 0; l < count && l < 2; ++l) {
    char line[kLineChars + 1];
    for (std::size_t k = 0; k < lines[l].length; ++k) line[k] = s[lines[l].start + k];
    line[lines[l].length] = '\0';
    text(fb, 1, kBottomY[l], line);
  }
}

}  // namespace

void render(const View& view, Framebuffer& fb) noexcept {
  fb.clear();
  status_bar(view, fb);
  fill(fb, kDividerX, kRuleY + 1, 1, kCabBottom - kRuleY, true);
  for (std::size_t i = 0; i < kCabCount; ++i) cab_panel(view.cabs[i], i, fb);
  bottom_lines(view, fb);
}

}  // namespace ui
}  // namespace dnt
