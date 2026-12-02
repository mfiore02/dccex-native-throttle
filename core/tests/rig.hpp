// Shared test fixture: a throttle wired to a recording transport.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "dnt/throttle.hpp"

using dnt::Button;
using dnt::Cab;
using dnt::Direction;
using dnt::Input;
using Sent = std::vector<std::string>;

namespace test {

// A throttle wired to a recording transport and a test-controlled clock.
struct Rig {
  Sent sent;
  dnt::Throttle throttle{&Rig::record, this};
  std::uint32_t now = 0;

  static void record(void* ctx, const char* data, std::size_t len) {
    static_cast<Rig*>(ctx)->sent.emplace_back(data, len);
  }

  explicit Rig(bool connected = true) {
    throttle.tick(now);
    if (connected) {
      throttle.set_connected(true);
      sent.clear();  // drop the connect-time status request
    }
  }

  // Everything sent since the last call.
  Sent take() {
    Sent out;
    out.swap(sent);
    return out;
  }

  void advance(std::uint32_t ms) {
    now += ms;
    throttle.tick(now);
  }

  void keys(const char* sequence) {
    for (const char* k = sequence; *k != '\0'; ++k) throttle.handle(Input::keypad(*k));
  }

  void reply(const std::string& text) { throttle.receive(text.data(), text.size()); }

  void turn(Cab c, int detents) { throttle.handle(Input::turn(c, static_cast<std::int16_t>(detents))); }
  void lever(Cab c, Direction d) { throttle.handle(Input::set_direction(c, d)); }
  void press(Button b, Cab c = Cab::A) { throttle.handle(Input::press(b, c)); }
  void release(Button b, Cab c = Cab::A) { throttle.handle(Input::release(b, c)); }
  void tap(Button b, Cab c = Cab::A) {
    press(b, c);
    release(b, c);
  }

  const dnt::CabView& cab(Cab c) const { return throttle.view().cab(c); }
  std::string prompt() const { return throttle.view().prompt; }
  std::string program() const { return throttle.view().program; }
  bool busy() const { return throttle.view().program_busy; }

  // Assigns `address` to cab `c` and answers the station's query with the
  // given loco state.
  void assign(Cab c, int address, const std::string& state_reply) {
    keys(c == Cab::A ? "A" : "B");
    keys((std::to_string(address) + "#").c_str());
    reply(state_reply);
    take();
  }
};

}  // namespace test

using test::Rig;
