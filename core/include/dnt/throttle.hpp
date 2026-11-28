#pragma once

#include <cstddef>
#include <cstdint>

#include "dccex/framer.hpp"

namespace dnt {

enum class Cab : std::uint8_t { A = 0, B = 1 };
constexpr std::size_t kCabCount = 2;

// Position of a cab's direction toggle.
enum class Direction : std::uint8_t { Forward, Neutral, Reverse };

enum class Button : std::uint8_t { Encoder, Horn, Bell, FunctionA, FunctionB, EmergencyStop };

// One control event, as produced by a physical control or a CLI command.
struct Input {
  enum class Type : std::uint8_t { Turn, Direction, Press, Release, Key };

  Type type;
  Cab cab;                 // Turn, Direction, and per-cab buttons
  std::int16_t detents;    // Turn: signed detent count
  Direction direction;     // Direction
  Button button;           // Press, Release
  char key;                // Key: '0'-'9', '*', '#', 'A'-'D'

  static constexpr Input turn(Cab c, std::int16_t d) noexcept {
    return {Type::Turn, c, d, Direction::Forward, Button::Encoder, '\0'};
  }
  static constexpr Input set_direction(Cab c, Direction d) noexcept {
    return {Type::Direction, c, 0, d, Button::Encoder, '\0'};
  }
  static constexpr Input press(Button b, Cab c = Cab::A) noexcept {
    return {Type::Press, c, 0, Direction::Forward, b, '\0'};
  }
  static constexpr Input release(Button b, Cab c = Cab::A) noexcept {
    return {Type::Release, c, 0, Direction::Forward, b, '\0'};
  }
  static constexpr Input keypad(char k) noexcept {
    return {Type::Key, Cab::A, 0, Direction::Forward, Button::Encoder, k};
  }
};

// What the display shows for one cab.
struct CabView {
  std::uint16_t address = 0;      // 0 when no loco is assigned
  bool known = false;             // the loco's state has arrived from the station
  std::uint8_t speed = 0;         // 0..126
  bool forward = true;
  bool emergency_stop = false;
  std::uint32_t functions = 0;    // F0 in bit 0
  Direction lever = Direction::Forward;  // direction toggle position
};

constexpr std::size_t kPromptSize = 32;

// Everything the display shows. Products render it; they never decide what
// to show.
struct View {
  CabView cabs[kCabCount];
  bool connected = false;
  char prompt[kPromptSize] = {};  // keypad entry in progress, null-terminated
  std::uint32_t revision = 0;     // increments whenever anything above changes

  const CabView& cab(Cab c) const noexcept { return cabs[static_cast<std::size_t>(c)]; }
};

// The throttle's behavior. Single-threaded, no I/O: the product feeds it
// inputs, bytes and time, and sends what it asks to send.
//
// Call tick() with the current time before handle() in each pass of the
// product's loop; handle() uses the time from the most recent tick().
class Throttle {
public:
  using SendFn = void (*)(void* ctx, const char* data, std::size_t len);

  Throttle(SendFn send, void* ctx) noexcept;

  void handle(const Input& input) noexcept;
  void receive(const char* data, std::size_t len) noexcept;
  void tick(std::uint32_t now_ms) noexcept;
  void set_connected(bool connected) noexcept;

  const View& view() const noexcept { return view_; }

private:
  // Per-cab bookkeeping that is not part of the view.
  struct CabControl {
    bool pending = false;          // a speed change is waiting for the rate limit
    bool sent_any = false;         // a speed command has been sent since assignment
    std::uint32_t last_sent_ms = 0;
  };

  enum class Entry : std::uint8_t { None, CabAddress };

  static constexpr std::size_t kMaxDigits = 5;

  CabView& cab(std::size_t i) noexcept { return view_.cabs[i]; }
  void touch() noexcept { ++view_.revision; }

  void on_turn(std::size_t i, std::int16_t detents) noexcept;
  void on_lever(std::size_t i, Direction lever) noexcept;
  void on_key(char key) noexcept;
  void on_message(dccex::StringView message) noexcept;
  static void on_message_thunk(void* self, dccex::StringView message) noexcept;

  void assign(std::size_t i, std::uint16_t address) noexcept;
  void command_speed(std::size_t i, std::uint8_t speed, bool forward, bool immediate) noexcept;
  void send_speed(std::size_t i) noexcept;
  void send_query(std::uint16_t address) noexcept;

  void end_entry() noexcept;
  void update_prompt() noexcept;

  SendFn send_;
  void* send_ctx_;
  View view_;
  CabControl control_[kCabCount];
  dccex::Framer<> framer_;
  std::uint32_t now_ = 0;

  // Keypad entry in progress.
  Entry entry_ = Entry::None;
  std::size_t entry_cab_ = 0;
  char digits_[kMaxDigits] = {};
  std::size_t digit_count_ = 0;
  bool entry_error_ = false;
  std::uint32_t last_key_ms_ = 0;
};

}  // namespace dnt
