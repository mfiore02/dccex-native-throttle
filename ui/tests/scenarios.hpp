// Views worth looking at: the golden tests check them, and the snapshot
// tool renders them as images.
#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

#include "dnt/throttle.hpp"

namespace scenario {

struct Scenario {
  const char* name;
  dnt::View view;
};

inline void train(dnt::CabView& c, std::initializer_list<dnt::Unit> units) {
  c.unit_count = 0;
  for (const dnt::Unit& u : units) c.units[c.unit_count++] = u;
}

inline void running(dnt::CabView& c, std::uint8_t speed, bool forward) {
  c.known = true;
  c.speed = speed;
  c.forward = forward;
  c.lever = forward ? dnt::Direction::Forward : dnt::Direction::Reverse;
}

inline void copy(char* dst, const char* src) { std::strncpy(dst, src, dnt::kPromptSize - 1); }

inline dnt::View online() {
  dnt::View v;
  v.connected = true;
  v.power = dnt::Power::On;
  return v;
}

inline std::vector<Scenario> all() {
  std::vector<Scenario> s;

  s.push_back({"startup", dnt::View{}});

  {
    dnt::View v = online();
    train(v.cabs[0], {{3, false}, {4015, true}});
    running(v.cabs[0], 12, true);
    v.cabs[0].functions = (1u << 0) | (1u << 1) | (1u << 3);
    train(v.cabs[1], {{4014, false}});
    running(v.cabs[1], 45, false);
    s.push_back({"driving", v});
  }
  {
    dnt::View v = online();
    train(v.cabs[0], {{3, false}});
    running(v.cabs[0], 0, true);
    train(v.cabs[1], {{4014, false}});  // just assigned: state not known yet
    copy(v.prompt, "Cab A address: 40");
    s.push_back({"address_entry", v});
  }
  {
    dnt::View v = online();
    train(v.cabs[0], {{3, false}, {4015, true}});
    running(v.cabs[0], 0, true);
    v.cabs[0].emergency_stop = true;
    train(v.cabs[1], {{4014, false}, {22, false}});
    running(v.cabs[1], 30, true);
    v.cabs[1].drift = true;
    v.program_busy = true;
    copy(v.program, "Reading CV 29...");
    s.push_back({"stop_drift_busy", v});
  }
  {
    dnt::View v = online();
    v.power = dnt::Power::Partial;
    train(v.cabs[0], {{4015, false}, {4016, true}, {4017, false}, {4018, true}});
    running(v.cabs[0], 126, true);
    v.cabs[0].functions = 0x1FFFFFFFu;  // everything on
    train(v.cabs[1], {{7, false}});
    running(v.cabs[1], 0, true);
    v.cabs[1].lever = dnt::Direction::Neutral;
    copy(v.prompt, "Prog: 1 read 2 write 3 addr 4 set");
    s.push_back({"long_consist_menu", v});
  }
  {
    dnt::View v;
    v.connected = false;
    train(v.cabs[0], {{3, false}});
    running(v.cabs[0], 8, false);
    copy(v.program, "CV 29: no answer from loco");
    s.push_back({"offline_result", v});
  }
  return s;
}

}  // namespace scenario
