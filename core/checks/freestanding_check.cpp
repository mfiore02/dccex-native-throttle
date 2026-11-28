// Compiled with -ffreestanding -fno-exceptions -fno-rtti, never linked.
// The no-allocation check inspects this object's undefined symbols, so every
// core component must be included and instantiated here.

#include <cstdint>

#include "dnt/throttle.hpp"

namespace {
void discard(void*, const char*, std::size_t) {}
}  // namespace

std::uint32_t dnt_core_freestanding_check(const char* data, std::size_t len, std::uint32_t now) {
  static dnt::Throttle throttle(discard, nullptr);
  throttle.tick(now);
  throttle.set_connected(true);
  throttle.handle(dnt::Input::keypad('A'));
  throttle.handle(dnt::Input::turn(dnt::Cab::A, 3));
  throttle.handle(dnt::Input::set_direction(dnt::Cab::B, dnt::Direction::Neutral));
  throttle.handle(dnt::Input::press(dnt::Button::Horn, dnt::Cab::A));
  throttle.receive(data, len);
  return throttle.view().revision;
}
