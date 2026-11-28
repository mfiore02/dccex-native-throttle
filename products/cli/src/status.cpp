#include "status.hpp"

namespace cli {
namespace {

char lever_letter(dnt::Direction d) {
  switch (d) {
    case dnt::Direction::Forward: return 'F';
    case dnt::Direction::Neutral: return 'N';
    case dnt::Direction::Reverse: return 'R';
  }
  return '?';
}

std::string cab_text(const dnt::CabView& c, char letter, bool selected) {
  std::string s(1, letter);
  if (selected) s += '*';
  if (c.address == 0) return s + " ---";
  s += ' ' + std::to_string(c.address);
  if (!c.known) return s + " ?";
  s += c.forward ? " fwd " : " rev ";
  s += std::to_string(c.speed);
  s += " [";
  s += lever_letter(c.lever);
  s += ']';
  if (c.functions != 0) {
    s += " fn ";
    bool first = true;
    for (unsigned f = 0; f < 32; ++f) {
      if ((c.functions >> f) & 1u) {
        if (!first) s += ',';
        s += std::to_string(f);
        first = false;
      }
    }
  }
  if (c.emergency_stop) s += " STOP";
  return s;
}

}  // namespace

std::string format_status(const dnt::View& view, dnt::Cab selected, bool mark_selected) {
  std::string s = cab_text(view.cab(dnt::Cab::A), 'A', mark_selected && selected == dnt::Cab::A);
  s += " | ";
  s += cab_text(view.cab(dnt::Cab::B), 'B', mark_selected && selected == dnt::Cab::B);
  s += view.connected ? " | online" : " | offline";
  if (view.prompt[0] != '\0') {
    s += " | ";
    s += view.prompt;
  }
  return s;
}

}  // namespace cli
