#pragma once

#include <string>

#include "dnt/throttle.hpp"

namespace cli {

// One-line summary of the view, e.g.
//   "A* 4014 fwd 12 [F] fn 0,2 | B 3 rev 0 [R] | online | Cab A address: 40"
// `selected` is marked with '*' when `mark_selected` is set (live keys).
// The recent trains list, one line per train, most recent first.
std::string format_recent(const dnt::View& view);

std::string format_status(const dnt::View& view, dnt::Cab selected, bool mark_selected);

}  // namespace cli
