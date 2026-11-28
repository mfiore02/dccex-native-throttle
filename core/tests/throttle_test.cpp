#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "dnt/throttle.hpp"

using dnt::Button;
using dnt::Cab;
using dnt::Direction;
using dnt::Input;
using Sent = std::vector<std::string>;

namespace {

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

  const dnt::CabView& cab(Cab c) const { return throttle.view().cab(c); }
  std::string prompt() const { return throttle.view().prompt; }

  // Assigns `address` to cab `c` and answers the station's query with the
  // given loco state.
  void assign(Cab c, int address, const std::string& state_reply) {
    keys(c == Cab::A ? "A" : "B");
    keys((std::to_string(address) + "#").c_str());
    reply(state_reply);
    take();
  }
};

}  // namespace

TEST_SUITE("keypad: assigning locos") {

TEST_CASE("A, an address and # assigns the loco and asks the station for its state") {
  Rig rig;
  rig.keys("A4014#");
  CHECK(rig.take() == Sent{"<t 4014>\n"});
  CHECK(rig.cab(Cab::A).address() == 4014);
  CHECK_FALSE(rig.cab(Cab::A).known);
  CHECK(rig.prompt().empty());
}

TEST_CASE("B assigns to cab B and leaves cab A alone") {
  Rig rig;
  rig.keys("B3#");
  CHECK(rig.take() == Sent{"<t 3>\n"});
  CHECK(rig.cab(Cab::B).address() == 3);
  CHECK(rig.cab(Cab::A).address() == 0);
}

TEST_CASE("the prompt shows the entry in progress") {
  Rig rig;
  rig.keys("A");
  CHECK(rig.prompt() == "Cab A address: ");
  rig.keys("40");
  CHECK(rig.prompt() == "Cab A address: 40");
}

TEST_CASE("A then # with no digits clears the cab without sending anything") {
  Rig rig;
  rig.keys("A3#");
  rig.take();
  rig.keys("A#");
  CHECK(rig.take().empty());
  CHECK(rig.cab(Cab::A).address() == 0);
  CHECK(rig.prompt().empty());
}

TEST_CASE("an out-of-range address is refused and the entry stays open") {
  Rig rig;
  rig.keys("A0#");
  CHECK(rig.take().empty());
  CHECK(rig.cab(Cab::A).address() == 0);
  CHECK(rig.prompt() == "Cab A address: 1 to 10239");

  rig.keys("10240#");
  CHECK(rig.take().empty());
  CHECK(rig.prompt() == "Cab A address: 1 to 10239");

  rig.keys("3#");
  CHECK(rig.take() == Sent{"<t 3>\n"});
  CHECK(rig.cab(Cab::A).address() == 3);
}

TEST_CASE("digits beyond five are ignored") {
  Rig rig;
  rig.keys("A123456");
  CHECK(rig.prompt() == "Cab A address: 12345");
}

TEST_CASE("* deletes the last digit") {
  Rig rig;
  rig.keys("A401*5#");
  CHECK(rig.take() == Sent{"<t 405>\n"});
}

TEST_CASE("* with nothing typed abandons the entry") {
  Rig rig;
  rig.keys("A*");
  CHECK(rig.prompt().empty());
  rig.keys("4#");  // digits outside an entry do nothing
  CHECK(rig.take().empty());
  CHECK(rig.cab(Cab::A).address() == 0);
}

TEST_CASE("another letter key abandons the entry and starts a new one") {
  Rig rig;
  rig.keys("A40B3#");
  CHECK(rig.take() == Sent{"<t 3>\n"});
  CHECK(rig.cab(Cab::A).address() == 0);
  CHECK(rig.cab(Cab::B).address() == 3);
}

TEST_CASE("an entry left for 10 seconds is abandoned") {
  Rig rig;
  rig.keys("A40");
  rig.advance(9999);
  CHECK(rig.prompt() == "Cab A address: 40");
  rig.advance(1);
  CHECK(rig.prompt().empty());
  rig.keys("#");
  CHECK(rig.take().empty());
  CHECK(rig.cab(Cab::A).address() == 0);
}

TEST_CASE("each key restarts the timeout") {
  Rig rig;
  rig.keys("A4");
  rig.advance(9000);
  rig.keys("0");
  rig.advance(9000);
  CHECK(rig.prompt() == "Cab A address: 40");
}

TEST_CASE("assigning while disconnected sends nothing") {
  Rig rig(/*connected=*/false);
  rig.keys("A3#");
  CHECK(rig.take().empty());
  CHECK(rig.cab(Cab::A).address() == 3);
}

}  // TEST_SUITE

TEST_SUITE("loco state from the station") {

TEST_CASE("the reply to the query fills in the cab") {
  Rig rig;
  rig.keys("A4014#");
  rig.reply("<l 4014 0 134 0>\n");
  const auto& a = rig.cab(Cab::A);
  CHECK(a.known);
  CHECK(a.speed == 5);
  CHECK(a.forward);
}

TEST_CASE("the station's placeholder for an unknown loco counts as stopped, forward") {
  Rig rig;
  rig.keys("A3#");
  rig.reply("<l 3 -1 128 0>\n");
  CHECK(rig.cab(Cab::A).known);
  CHECK(rig.cab(Cab::A).speed == 0);
  CHECK(rig.cab(Cab::A).forward);
}

TEST_CASE("functions and emergency stop are carried") {
  Rig rig;
  rig.keys("A3#");
  rig.reply("<l 3 0 1 517>\n");  // emergency stop, reverse; F0, F2, F9
  const auto& a = rig.cab(Cab::A);
  CHECK(a.emergency_stop);
  CHECK_FALSE(a.forward);
  CHECK(a.functions == 517);
}

TEST_CASE("changes made by other throttles are followed") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.reply("<l 3 0 160 0>\n");  // someone else set speed 31
  CHECK(rig.cab(Cab::A).speed == 31);
}

TEST_CASE("broadcasts for other locos change nothing") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  const auto revision = rig.throttle.view().revision;
  rig.reply("<l 4014 0 160 0>\n");
  CHECK(rig.cab(Cab::A).speed == 0);
  CHECK(rig.throttle.view().revision == revision);
}

TEST_CASE("a loco on both cabs updates both") {
  Rig rig;
  rig.keys("A3#B3#");
  rig.reply("<l 3 0 150 0>\n");
  CHECK(rig.cab(Cab::A).speed == 21);
  CHECK(rig.cab(Cab::B).speed == 21);
}

TEST_CASE("replies split across reads are reassembled") {
  Rig rig;
  rig.keys("A3#");
  rig.reply("<l 3 0 1");
  CHECK_FALSE(rig.cab(Cab::A).known);
  rig.reply("50 0>\n");
  CHECK(rig.cab(Cab::A).speed == 21);
}

TEST_CASE("clearing a cab leaves the loco running") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 150 0>\n");
  rig.keys("A#");
  CHECK(rig.take().empty());  // no stop command
  CHECK(rig.cab(Cab::A).address() == 0);
}

}  // TEST_SUITE

TEST_SUITE("speed") {

TEST_CASE("turning the encoder changes speed one step per detent") {
  Rig rig;
  rig.assign(Cab::A, 4014, "<l 4014 0 128 0>\n");
  rig.turn(Cab::A, 3);
  CHECK(rig.take() == Sent{"<t 4014 3 1>\n"});
  CHECK(rig.cab(Cab::A).speed == 3);
}

TEST_CASE("turning before the loco's state is known does nothing") {
  Rig rig;
  rig.keys("A3#");
  rig.take();
  rig.turn(Cab::A, 3);
  CHECK(rig.take().empty());
  CHECK(rig.cab(Cab::A).speed == 0);
}

TEST_CASE("turning a cab with no loco does nothing") {
  Rig rig;
  rig.turn(Cab::A, 3);
  CHECK(rig.take().empty());
}

TEST_CASE("speed is clamped to 0 and 126") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 253 0>\n");  // speed 124
  rig.turn(Cab::A, 10);
  CHECK(rig.take() == Sent{"<t 3 126 1>\n"});
  rig.advance(100);
  rig.turn(Cab::A, 1);
  CHECK(rig.take().empty());  // already at the top

  rig.advance(100);
  rig.turn(Cab::A, -200);
  CHECK(rig.take() == Sent{"<t 3 0 1>\n"});
  rig.advance(100);
  rig.turn(Cab::A, -1);
  CHECK(rig.take().empty());  // already stopped
}

TEST_CASE("speed commands are sent at most every 50 ms per cab, ending with the final value") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.turn(Cab::A, 1);
  CHECK(rig.take() == Sent{"<t 3 1 1>\n"});

  rig.advance(10);
  rig.turn(Cab::A, 1);
  rig.advance(10);
  rig.turn(Cab::A, 1);
  CHECK(rig.take().empty());
  CHECK(rig.cab(Cab::A).speed == 3);  // the display follows the encoder at once

  rig.advance(29);  // 49 ms after the first command
  CHECK(rig.take().empty());
  rig.advance(1);
  CHECK(rig.take() == Sent{"<t 3 3 1>\n"});
  rig.advance(100);
  CHECK(rig.take().empty());  // nothing left to send
}

TEST_CASE("each cab has its own rate limit") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.assign(Cab::B, 4, "<l 4 0 128 0>\n");
  rig.turn(Cab::A, 1);
  rig.turn(Cab::B, 1);
  CHECK(rig.take() == Sent{"<t 3 1 1>\n", "<t 4 1 1>\n"});
}

TEST_CASE("an echo of an older speed does not undo a pending change") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.turn(Cab::A, 1);
  rig.advance(10);
  rig.turn(Cab::A, 1);  // pending: speed 2
  rig.take();
  rig.reply("<l 3 0 130 0>\n");  // the station echoes speed 1
  CHECK(rig.cab(Cab::A).speed == 2);
  rig.advance(40);
  CHECK(rig.take() == Sent{"<t 3 2 1>\n"});
}

TEST_CASE("an emergency stop from the station cancels a pending change") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.turn(Cab::A, 1);
  rig.advance(10);
  rig.turn(Cab::A, 1);  // pending: speed 2
  rig.take();
  rig.reply("<l 3 0 129 0>\n");  // someone hit emergency stop
  CHECK(rig.cab(Cab::A).emergency_stop);
  CHECK(rig.cab(Cab::A).speed == 0);
  rig.advance(100);
  CHECK(rig.take().empty());  // the stale speed is never sent
}

}  // TEST_SUITE

TEST_SUITE("direction") {

TEST_CASE("in neutral the encoder is ignored") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.lever(Cab::A, Direction::Neutral);
  rig.take();
  rig.turn(Cab::A, 5);
  CHECK(rig.take().empty());
  CHECK(rig.cab(Cab::A).speed == 0);
}

TEST_CASE("moving to neutral stops a moving loco, keeping its direction") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 150 0>\n");
  rig.lever(Cab::A, Direction::Neutral);
  CHECK(rig.take() == Sent{"<t 3 0 1>\n"});
  CHECK(rig.cab(Cab::A).speed == 0);
}

TEST_CASE("a stop from the lever is never held back by the rate limit") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.turn(Cab::A, 5);
  CHECK(rig.take() == Sent{"<t 3 5 1>\n"});
  rig.lever(Cab::A, Direction::Neutral);  // same instant as the speed command
  CHECK(rig.take() == Sent{"<t 3 0 1>\n"});
}

TEST_CASE("reversing a moving loco stops it in the new direction") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 150 0>\n");
  rig.lever(Cab::A, Direction::Reverse);
  CHECK(rig.take() == Sent{"<t 3 0 0>\n"});
  CHECK(rig.cab(Cab::A).speed == 0);
  CHECK_FALSE(rig.cab(Cab::A).forward);
}

TEST_CASE("reversing a stopped loco changes its direction") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.lever(Cab::A, Direction::Reverse);
  CHECK(rig.take() == Sent{"<t 3 0 0>\n"});
  rig.turn(Cab::A, 2);
  CHECK(rig.take() == Sent{"<t 3 2 0>\n"});
}

TEST_CASE("a lever that already matches the loco sends nothing") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 150 0>\n");
  rig.lever(Cab::A, Direction::Forward);
  CHECK(rig.take().empty());
}

TEST_CASE("a mismatched lever on assignment waits until the loco is stopped") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 22 0>\n");  // reverse at speed 21; lever is forward
  rig.turn(Cab::A, -1);
  CHECK(rig.take() == Sent{"<t 3 20 0>\n"});  // still reverse while moving
  rig.advance(100);
  rig.turn(Cab::A, -20);
  CHECK(rig.take() == Sent{"<t 3 0 0>\n"});
  rig.advance(100);
  rig.turn(Cab::A, 1);
  CHECK(rig.take() == Sent{"<t 3 1 1>\n"});  // stopped, so the lever applies
}

TEST_CASE("the lever position is shown") {
  Rig rig;
  rig.lever(Cab::B, Direction::Neutral);
  CHECK(rig.cab(Cab::B).lever == Direction::Neutral);
}

}  // TEST_SUITE

TEST_SUITE("connection") {

TEST_CASE("connecting asks for status and the state of every assigned loco") {
  Rig rig(/*connected=*/false);
  rig.keys("A3#B4014#");
  rig.throttle.set_connected(true);
  CHECK(rig.take() == Sent{"<s>\n", "<t 3>\n", "<t 4014>\n"});
  CHECK(rig.throttle.view().connected);
}

TEST_CASE("a loco on both cabs is asked for once") {
  Rig rig(/*connected=*/false);
  rig.keys("A3#B3#");
  rig.throttle.set_connected(true);
  CHECK(rig.take() == Sent{"<s>\n", "<t 3>\n"});
}

TEST_CASE("while disconnected the display follows the encoder but nothing is sent") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.throttle.set_connected(false);
  CHECK_FALSE(rig.throttle.view().connected);
  rig.turn(Cab::A, 4);
  CHECK(rig.take().empty());
  CHECK(rig.cab(Cab::A).speed == 4);
}

TEST_CASE("a pending speed change is dropped on disconnect") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.turn(Cab::A, 1);
  rig.advance(10);
  rig.turn(Cab::A, 1);  // pending
  rig.take();
  rig.throttle.set_connected(false);
  rig.advance(100);
  CHECK(rig.take().empty());
  rig.throttle.set_connected(true);
  rig.advance(100);
  CHECK(rig.take() == Sent{"<s>\n", "<t 3>\n"});  // queries only, no stale speed
}

TEST_CASE("on reconnect the station's state wins") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.throttle.set_connected(false);
  rig.turn(Cab::A, 4);
  rig.throttle.set_connected(true);
  CHECK(rig.take() == Sent{"<s>\n", "<t 3>\n"});  // no stale speed command
  rig.reply("<l 3 0 140 0>\n");
  CHECK(rig.cab(Cab::A).speed == 11);
  rig.advance(100);
  CHECK(rig.take().empty());
}

TEST_CASE("a partial message from before a disconnect is discarded") {
  Rig rig;
  rig.keys("A3#");
  rig.reply("<l 3 0 1");
  rig.throttle.set_connected(false);
  rig.throttle.set_connected(true);
  rig.reply("50 0>\n");  // tail of the old message: must not complete it
  CHECK_FALSE(rig.cab(Cab::A).known);
  rig.reply("<l 3 0 140 0>\n");
  CHECK(rig.cab(Cab::A).speed == 11);
}

}  // TEST_SUITE

TEST_SUITE("view") {

TEST_CASE("the revision increases whenever the view changes") {
  Rig rig;
  auto last = rig.throttle.view().revision;
  auto changed = [&] {
    const auto now = rig.throttle.view().revision;
    const bool c = now != last;
    last = now;
    return c;
  };

  rig.keys("A");
  CHECK(changed());
  rig.keys("3");
  CHECK(changed());
  rig.keys("#");
  CHECK(changed());
  rig.reply("<l 3 0 128 0>\n");
  CHECK(changed());
  rig.reply("<l 3 0 128 0>\n");  // same state again
  CHECK_FALSE(changed());
  rig.turn(Cab::A, 1);
  CHECK(changed());
  rig.advance(1000);  // nothing pending, nothing timing out
  CHECK_FALSE(changed());
}

}  // TEST_SUITE

TEST_SUITE("consists") {

namespace {

// Cab A drives a stopped consist: 3 leading, 4015 reversed behind it.
Rig& consist_3_4015r(Rig& rig) {
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D5A4015#2");
  rig.reply("<l 4015 0 0 0>\n");  // the station's echo of <t 4015 0 0>
  rig.take();
  return rig;
}

std::string units(const dnt::CabView& c) {
  std::string s;
  for (std::size_t i = 0; i < c.unit_count; ++i) {
    if (i > 0) s += ' ';
    s += std::to_string(c.units[i].address);
    if (c.units[i].reversed) s += 'r';
  }
  return s;
}

}  // namespace

TEST_CASE("D 5, a cab, an address, # and facing 1 adds a unit facing the same way") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D5A4015#1");
  CHECK(rig.take() == Sent{"<t 4015 0 1>\n"});
  CHECK(units(rig.cab(Cab::A)) == "3 4015");
  CHECK(rig.prompt().empty());
}

TEST_CASE("facing 2 adds a reversed unit, sent the opposite direction") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D5A4015#2");
  CHECK(rig.take() == Sent{"<t 4015 0 0>\n"});
  CHECK(units(rig.cab(Cab::A)) == "3 4015r");
}

TEST_CASE("the prompts walk through each step") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D");
  CHECK(rig.prompt() == "Menu: ");
  rig.keys("5");
  CHECK(rig.prompt() == "Add unit to cab: ");
  rig.keys("A");
  CHECK(rig.prompt() == "Add to cab A: ");
  rig.keys("40");
  CHECK(rig.prompt() == "Add to cab A: 40");
  rig.keys("#");
  CHECK(rig.prompt() == "Facing 1=same 2=rev");
}

TEST_CASE("speed goes to every unit, reversed units the other way") {
  Rig rig;
  consist_3_4015r(rig);
  rig.turn(Cab::A, 5);
  CHECK(rig.take() == Sent{"<t 3 5 1>\n", "<t 4015 5 0>\n"});
}

TEST_CASE("the rate limit applies to the train as a whole") {
  Rig rig;
  consist_3_4015r(rig);
  rig.advance(100);
  rig.turn(Cab::A, 1);
  rig.advance(10);
  rig.turn(Cab::A, 1);
  rig.take();
  rig.advance(40);
  CHECK(rig.take() == Sent{"<t 3 2 1>\n", "<t 4015 2 0>\n"});
}

TEST_CASE("the lever stops and reverses every unit") {
  Rig rig;
  consist_3_4015r(rig);
  rig.turn(Cab::A, 5);
  rig.take();
  rig.lever(Cab::A, Direction::Reverse);
  CHECK(rig.take() == Sent{"<t 3 0 0>\n", "<t 4015 0 1>\n"});
}

TEST_CASE("units can only be added while the train is stopped") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 140 0>\n");  // moving
  rig.keys("D5A4015#");
  CHECK(rig.take().empty());
  CHECK(rig.prompt() == "Add to cab A: stop train first");
  CHECK(units(rig.cab(Cab::A)) == "3");
}

TEST_CASE("adding to a cab with no train is refused") {
  Rig rig;
  rig.keys("D5B4015#");
  CHECK(rig.take().empty());
  CHECK(rig.prompt() == "Add to cab B: no train");
}

TEST_CASE("a loco already in the train is refused") {
  Rig rig;
  consist_3_4015r(rig);
  rig.keys("D5A4015#");
  CHECK(rig.prompt() == "Add to cab A: already in train");
  rig.keys("*");  // abandon
  rig.keys("D5A3#");
  CHECK(rig.prompt() == "Add to cab A: already in train");
}

TEST_CASE("a train holds at most kMaxUnits locos") {
  Rig rig;
  rig.assign(Cab::A, 1, "<l 1 0 128 0>\n");
  for (std::size_t n = 2; n <= dnt::kMaxUnits; ++n) {
    rig.keys(("D5A" + std::to_string(n) + "#1").c_str());
  }
  CHECK(rig.cab(Cab::A).unit_count == dnt::kMaxUnits);
  rig.take();
  rig.keys("D5A99#");
  CHECK(rig.take().empty());
  CHECK(rig.prompt() == "Add to cab A: train full");
}

TEST_CASE("* at the facing step abandons without adding") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D5A4015#*");
  CHECK(rig.take().empty());
  CHECK(rig.prompt().empty());
  CHECK(units(rig.cab(Cab::A)) == "3");
}

TEST_CASE("D with an unused digit ends the entry") {
  Rig rig;
  rig.keys("D9");
  CHECK(rig.prompt().empty());
}

TEST_CASE("D 6 removes a unit and leaves it running") {
  Rig rig;
  consist_3_4015r(rig);
  rig.turn(Cab::A, 5);
  rig.take();
  rig.keys("D6A4015#");
  CHECK(rig.take().empty());  // no stop command
  CHECK(units(rig.cab(Cab::A)) == "3");
  CHECK(rig.prompt().empty());
}

TEST_CASE("removing the lead makes the next unit the lead") {
  Rig rig;
  consist_3_4015r(rig);
  rig.keys("D6A3#");
  CHECK(units(rig.cab(Cab::A)) == "4015r");
  CHECK(rig.cab(Cab::A).address() == 4015);
  CHECK(rig.cab(Cab::A).known);
  CHECK(rig.cab(Cab::A).forward);  // loco reverse, unit reversed: train forward
}

TEST_CASE("removing the last unit clears the cab") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D6A3#");
  CHECK(rig.cab(Cab::A).unit_count == 0);
  CHECK(rig.cab(Cab::A).address() == 0);
  CHECK(rig.prompt().empty());
}

TEST_CASE("removing a loco not in the train is refused") {
  Rig rig;
  consist_3_4015r(rig);
  rig.keys("D6A77#");
  CHECK(rig.prompt() == "Remove from cab A: not in train");
  CHECK(units(rig.cab(Cab::A)) == "3 4015r");
}

TEST_CASE("assigning a loco replaces the whole consist") {
  Rig rig;
  consist_3_4015r(rig);
  rig.keys("A5#");
  CHECK(units(rig.cab(Cab::A)) == "5");
}

TEST_CASE("normal echoes never show drift") {
  Rig rig;
  consist_3_4015r(rig);
  CHECK_FALSE(rig.cab(Cab::A).drift);
  rig.turn(Cab::A, 5);
  CHECK_FALSE(rig.cab(Cab::A).drift);
  rig.reply("<l 3 0 134 0>\n");
  CHECK_FALSE(rig.cab(Cab::A).drift);
  rig.reply("<l 4015 0 6 0>\n");
  CHECK_FALSE(rig.cab(Cab::A).drift);
}

TEST_CASE("a unit driven by someone else shows drift until the train is commanded again") {
  Rig rig;
  consist_3_4015r(rig);
  rig.reply("<l 4015 0 12 0>\n");  // another throttle sets 4015 to speed 11
  CHECK(rig.cab(Cab::A).drift);
  rig.advance(100);
  rig.turn(Cab::A, 1);  // the train is commanded again: both units get speed 1
  CHECK(rig.take() == Sent{"<t 3 1 1>\n", "<t 4015 1 0>\n"});
  CHECK_FALSE(rig.cab(Cab::A).drift);
}

TEST_CASE("a lead driven by someone else is followed, and the train shows drift") {
  Rig rig;
  consist_3_4015r(rig);
  rig.reply("<l 3 0 140 0>\n");  // another throttle drives the lead
  CHECK(rig.cab(Cab::A).speed == 11);
  CHECK(rig.cab(Cab::A).drift);
}

TEST_CASE("a layout emergency stop reaching every unit is not drift") {
  Rig rig;
  consist_3_4015r(rig);
  rig.turn(Cab::A, 5);
  rig.reply("<l 3 0 134 0>\n<l 4015 0 6 0>\n");
  rig.reply("<l 3 0 129 0>\n<l 4015 0 1 0>\n");
  CHECK(rig.cab(Cab::A).emergency_stop);
  CHECK_FALSE(rig.cab(Cab::A).drift);
}

TEST_CASE("connecting asks for every unit's state once") {
  Rig rig;
  consist_3_4015r(rig);
  rig.keys("B4015#");
  rig.take();
  rig.throttle.set_connected(false);
  rig.throttle.set_connected(true);
  CHECK(rig.take() == Sent{"<s>\n", "<t 3>\n", "<t 4015>\n"});
}

TEST_CASE("units can be added while disconnected and are asked for on connect") {
  Rig rig(/*connected=*/false);
  rig.keys("A3#");
  rig.reply("<l 3 0 128 0>\n");
  rig.keys("D5A4015#1");
  CHECK(rig.take().empty());
  CHECK(units(rig.cab(Cab::A)) == "3 4015");
  rig.throttle.set_connected(true);
  CHECK(rig.take() == Sent{"<s>\n", "<t 3>\n", "<t 4015>\n"});
}

// Cab A drives 3, 4015 reversed and 22 at speed 5 forward, every unit echoed.
Rig& running_3_4015r_22(Rig& rig) {
  consist_3_4015r(rig);
  rig.keys("D5A22#1");
  rig.reply("<l 22 0 128 0>\n");
  rig.lever(Cab::A, Direction::Forward);
  rig.turn(Cab::A, 5);
  rig.reply("<l 3 0 134 0>\n<l 4015 0 6 0>\n<l 22 0 134 0>\n");
  rig.take();
  return rig;
}

TEST_CASE("choosing a cab: * abandons, other keys are ignored") {
  Rig rig;
  rig.keys("D5");
  rig.keys("7#");
  CHECK(rig.prompt() == "Add unit to cab: ");
  rig.keys("*");
  CHECK(rig.prompt().empty());
}

TEST_CASE("an address error clears on the next digit or a new entry") {
  Rig rig;
  rig.keys("A99999#");
  CHECK(rig.prompt() == "Cab A address: 1 to 10239");
  rig.keys("4");
  CHECK(rig.prompt() == "Cab A address: 4");
  rig.keys("*D5A99999#");
  CHECK(rig.prompt() == "Add to cab A: 1 to 10239");
  rig.keys("B");
  CHECK(rig.prompt() == "Cab B address: ");
}

TEST_CASE("reassigning a cab drops its pending speed change") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.lever(Cab::A, Direction::Forward);
  rig.turn(Cab::A, 1);
  rig.turn(Cab::A, 1);  // held back by the rate limit
  rig.keys("A4014#");
  rig.take();
  rig.advance(50);
  CHECK(rig.take().empty());
}

TEST_CASE("a promoted lead shows its own reported state") {
  Rig rig;
  consist_3_4015r(rig);
  rig.reply("<l 4015 0 10 5>\n");  // someone runs 4015 at 9, loco reverse, F0 and F2 on
  CHECK(rig.cab(Cab::A).drift);
  rig.keys("D6A3#");
  const auto& c = rig.cab(Cab::A);
  CHECK(c.known);
  CHECK(c.speed == 9);
  CHECK(c.forward);  // loco reverse, unit reversed
  CHECK(c.functions == 5);
  CHECK_FALSE(c.emergency_stop);
  CHECK_FALSE(c.drift);
}

TEST_CASE("a promoted lead in emergency stop shows it") {
  Rig rig;
  consist_3_4015r(rig);
  rig.reply("<l 4015 0 1 0>\n");
  rig.keys("D6A3#");
  CHECK(rig.cab(Cab::A).emergency_stop);
}

TEST_CASE("a promoted lead whose state never arrived is unknown") {
  Rig rig(/*connected=*/false);
  rig.keys("A3#");
  rig.reply("<l 3 0 128 0>\n");
  rig.keys("D5A4015#1D6A3#");
  CHECK(rig.cab(Cab::A).address() == 4015);
  CHECK_FALSE(rig.cab(Cab::A).known);
}

TEST_CASE("removing the lead drops a pending speed change") {
  Rig rig;
  consist_3_4015r(rig);
  rig.lever(Cab::A, Direction::Forward);
  rig.turn(Cab::A, 1);
  rig.turn(Cab::A, 1);
  rig.keys("D6A3#");
  rig.take();
  rig.advance(50);
  CHECK(rig.take().empty());
}

TEST_CASE("after promotion, drift is judged against the new lead") {
  const char* lead_reports[] = {
      "<l 3 0 138 0>\n",  // the old lead sped up to 9
      "<l 3 0 6 0>\n",    // the old lead reversed
      "<l 3 0 129 0>\n",  // the old lead emergency stopped
  };
  for (const char* report : lead_reports) {
    CAPTURE(report);
    Rig rig;
    running_3_4015r_22(rig);
    rig.reply(report);
    CHECK(rig.cab(Cab::A).drift);
    rig.keys("D6A3#");
    CHECK_FALSE(rig.cab(Cab::A).drift);
  }
}

TEST_CASE("driving clears an emergency stop at once") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.lever(Cab::A, Direction::Forward);
  rig.reply("<l 3 0 129 0>\n");
  CHECK(rig.cab(Cab::A).emergency_stop);
  rig.turn(Cab::A, 1);
  CHECK_FALSE(rig.cab(Cab::A).emergency_stop);
}

TEST_CASE("the encoder sends again exactly 50 ms after the last command") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.lever(Cab::A, Direction::Forward);
  rig.turn(Cab::A, 1);
  rig.advance(50);
  rig.take();
  rig.turn(Cab::A, 1);
  CHECK(rig.take() == Sent{"<t 3 2 1>\n"});
}

TEST_CASE("reversing a train before any echo is not drift") {
  Rig rig;
  consist_3_4015r(rig);
  rig.lever(Cab::A, Direction::Reverse);
  rig.turn(Cab::A, 3);
  CHECK(rig.take() == Sent{"<t 3 0 0>\n", "<t 4015 0 1>\n", "<t 3 3 0>\n", "<t 4015 3 1>\n"});
  CHECK_FALSE(rig.cab(Cab::A).drift);
}

TEST_CASE("driving out of an emergency stop before any echo is not drift") {
  Rig rig;
  consist_3_4015r(rig);
  rig.reply("<l 3 0 129 0>\n<l 4015 0 1 0>\n");
  rig.lever(Cab::A, Direction::Forward);
  rig.turn(Cab::A, 2);
  CHECK_FALSE(rig.cab(Cab::A).drift);
}

TEST_CASE("one unit alone in emergency stop is drift") {
  Rig rig;
  consist_3_4015r(rig);
  rig.reply("<l 4015 0 1 0>\n");
  CHECK(rig.cab(Cab::A).drift);
}

TEST_CASE("the revision increases when only drift changes") {
  Rig rig;
  consist_3_4015r(rig);
  const auto before = rig.throttle.view().revision;
  rig.reply("<l 4015 0 10 0>\n");
  CHECK(rig.cab(Cab::A).drift);
  CHECK(rig.throttle.view().revision != before);
}

TEST_CASE("a unit reported before it is ever commanded is checked for drift") {
  Rig rig(/*connected=*/false);
  rig.keys("A3#");
  rig.reply("<l 3 0 128 0>\n");
  rig.keys("D5A4015#2");
  rig.throttle.set_connected(true);
  rig.reply("<l 3 0 128 0>\n<l 4015 0 10 0>\n");
  CHECK(rig.cab(Cab::A).drift);
}

TEST_CASE("a unit going the wrong way is drift") {
  Rig rig;
  consist_3_4015r(rig);
  rig.lever(Cab::A, Direction::Forward);
  rig.turn(Cab::A, 5);
  rig.reply("<l 3 0 134 0>\n<l 4015 0 134 0>\n");  // 4015 should be loco reverse
  CHECK(rig.cab(Cab::A).drift);
}

TEST_CASE("a unit commanded but never reported still shows drift") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D5A22#1");  // no echo from 22
  rig.lever(Cab::A, Direction::Forward);
  rig.turn(Cab::A, 5);
  rig.reply("<l 3 0 138 0>\n");  // someone runs the lead at 9
  CHECK(rig.cab(Cab::A).drift);
}

TEST_CASE("a removed unit's state does not carry over to the next unit added") {
  Rig rig(/*connected=*/false);
  rig.keys("A3#");
  rig.reply("<l 3 0 128 0>\n");
  rig.keys("D5A22#1");
  rig.reply("<l 22 0 138 0>\n");  // 22 running at 9 elsewhere
  rig.keys("D6A22#D5A44#1");
  rig.reply("<l 3 0 128 0>\n");  // any later report re-checks the train
  CHECK_FALSE(rig.cab(Cab::A).drift);
}

TEST_CASE("a lead reversed by someone else is followed, and the train shows drift") {
  Rig rig;
  running_3_4015r_22(rig);
  rig.reply("<l 3 0 6 0>\n");
  CHECK_FALSE(rig.cab(Cab::A).forward);
  CHECK(rig.cab(Cab::A).drift);
}

}  // TEST_SUITE

TEST_SUITE("connection") {

TEST_CASE("after a reconnect the first speed change goes out at once") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.lever(Cab::A, Direction::Forward);
  rig.turn(Cab::A, 1);
  rig.throttle.set_connected(false);
  rig.throttle.set_connected(true);
  rig.take();
  rig.turn(Cab::A, 1);
  CHECK(rig.take() == Sent{"<t 3 2 1>\n"});
}

TEST_CASE("the revision increases on connect and disconnect") {
  Rig rig;
  auto before = rig.throttle.view().revision;
  rig.throttle.set_connected(false);
  CHECK(rig.throttle.view().revision != before);
  before = rig.throttle.view().revision;
  rig.throttle.set_connected(true);
  CHECK(rig.throttle.view().revision != before);
}

}  // TEST_SUITE
