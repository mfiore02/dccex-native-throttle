#include "status.hpp"

#include <cstddef>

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
  if (c.unit_count == 0) return s + " ---";
  for (std::size_t u = 0; u < c.unit_count; ++u) {
    s += u == 0 ? ' ' : '+';
    s += std::to_string(c.units[u].address);
    if (c.units[u].reversed) s += 'r';
  }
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
  if (c.drift) s += " DRIFT";
  return s;
}

}  // namespace

std::string format_status(const dnt::View& view, dnt::Cab selected, bool mark_selected) {
  std::string s = cab_text(view.cab(dnt::Cab::A), 'A', mark_selected && selected == dnt::Cab::A);
  s += " | ";
  s += cab_text(view.cab(dnt::Cab::B), 'B', mark_selected && selected == dnt::Cab::B);
  if (view.connected) {
    s += " | online, power ";
    switch (view.power) {
      case dnt::Power::Unknown: s += '?'; break;
      case dnt::Power::Off: s += "off"; break;
      case dnt::Power::On: s += "on"; break;
      case dnt::Power::Partial: s += "partial"; break;
    }
  } else {
    s += " | offline";
  }
  if (view.program[0] != '\0') {
    s += " | ";
    s += view.program;
  }
  if (view.prompt[0] != '\0') {
    s += " | ";
    s += view.prompt;
  }
  return s;
}

std::string format_recent(const dnt::View& view) {
  if (view.recent_count == 0) return "no recent trains";
  std::string out;
  for (std::size_t k = 0; k < view.recent_count; ++k) {
    const dnt::RecentTrain& t = view.recent[k];
    if (k > 0) out += '\n';
    out += std::to_string(k + 1) + ". ";
    for (std::size_t u = 0; u < t.unit_count; ++u) {
      if (u > 0) out += '+';
      out += std::to_string(t.units[u].address);
      if (t.units[u].reversed) out += 'r';
    }
    if (!t.known) {
      out += " ?";
    } else {
      out += t.forward ? " fwd " : " rev ";
      out += std::to_string(t.speed);
      if (t.emergency_stop) out += " STOP";
    }
    if (t.on_cab[0] || t.on_cab[1]) {
      out += " [cab";
      if (t.on_cab[0]) out += " A";
      if (t.on_cab[1]) out += " B";
      out += ']';
    }
  }
  return out;
}

}  // namespace cli
