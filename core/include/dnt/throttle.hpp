#pragma once

#include <cstddef>
#include <cstdint>

#include "dccex/decoder.hpp"
#include "dccex/framer.hpp"

namespace dnt {

enum class Cab : std::uint8_t { A = 0, B = 1 };
constexpr std::size_t kCabCount = 2;

// Most locos in one train (consist). Set with the DNT_MAX_UNITS CMake cache
// variable, which the build passes to the core and everything using it.
#ifndef DNT_MAX_UNITS
#define DNT_MAX_UNITS 10
#endif
constexpr std::size_t kMaxUnits = DNT_MAX_UNITS;
static_assert(kMaxUnits >= 1 && kMaxUnits <= 255, "DNT_MAX_UNITS must be 1 to 255");


// Position of a cab's direction toggle.
enum class Direction : std::uint8_t { Forward, Neutral, Reverse };

enum class Button : std::uint8_t { Encoder, Horn, Bell, FunctionA, FunctionB, EmergencyStop };

// The functions the MVP drives: DCC's regular function packets, F0 to F28.
constexpr std::uint8_t kMaxFunction = 28;

// Where a function goes in a consist.
enum class Route : std::uint8_t { Lead, Train };

// What a button does.
struct ButtonFunction {
  std::uint8_t function = 0;  // 0..kMaxFunction
  bool momentary = false;     // on while held; otherwise toggles on press
};

// Settings a product loads, changes and saves. Defaults per the spec.
struct Settings {
  ButtonFunction horn{2, true};
  ButtonFunction bell{1, false};
  ButtonFunction function_a{0, false};
  ButtonFunction function_b{3, false};
  std::uint32_t train_functions = 0;  // bit n set: function n goes to every unit

  Route route(std::uint8_t function) const noexcept {
    return function <= kMaxFunction && ((train_functions >> function) & 1u) ? Route::Train : Route::Lead;
  }
  void set_route(std::uint8_t function, Route route) noexcept {
    if (function > kMaxFunction) return;
    const std::uint32_t bit = std::uint32_t{1} << function;
    train_functions = route == Route::Train ? (train_functions | bit) : (train_functions & ~bit);
  }
};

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

// One loco in a train.
struct Unit {
  std::uint16_t address = 0;
  bool reversed = false;  // facing opposite to the train
};

// What the display shows for one cab: the train it drives. Speed, direction,
// emergency stop and functions are the lead's.
struct CabView {
  Unit units[kMaxUnits] = {};     // units[0] is the lead
  std::uint8_t unit_count = 0;    // 0 when the cab has no train
  bool known = false;             // the lead's state has arrived from the station
  std::uint8_t speed = 0;         // 0..126
  bool forward = true;            // the train's direction
  bool emergency_stop = false;
  std::uint32_t functions = 0;    // F0 in bit 0
  bool drift = false;             // a unit no longer matches the train
  Direction lever = Direction::Forward;  // direction toggle position

  // The lead's address, or 0 when the cab has no train.
  std::uint16_t address() const noexcept { return unit_count > 0 ? units[0].address : 0; }
};

constexpr std::size_t kPromptSize = 40;

// Everything the display shows. Products render it; they never decide what
// to show.
// Trains driven since start-up, most recent first.
constexpr std::size_t kRecentCapacity = 16;
static_assert(kRecentCapacity > kCabCount, "a full list must hold a train not on a cab, to drop");

struct RecentTrain {
  Unit units[kMaxUnits];
  std::uint8_t unit_count = 0;
  // The lead's latest reported state.
  bool known = false;
  std::uint8_t speed = 0;
  bool forward = true;  // the train's direction, the lead's facing applied
  bool emergency_stop = false;
  bool on_cab[kCabCount] = {};
};

// Track power as the station reports it.
enum class Power : std::uint8_t { Unknown, Off, On, Partial };

struct View {
  CabView cabs[kCabCount];
  bool connected = false;
  Power power = Power::Unknown;
  // The command station, as `<s>` reports it: its version, and its own
  // description ("DCC-EX V-5.6.6 / MEGA / ..."), cut to fit. Empty until known.
  std::uint16_t station_version[3] = {};  // major, minor, patch
  char station[kPromptSize] = {};
  RecentTrain recent[kRecentCapacity];
  std::uint8_t recent_count = 0;
  char prompt[kPromptSize] = {};
  // What a programming operation is doing, or its last result; empty if none.
  char program[kPromptSize] = {};
  bool program_busy = false;  // a programming-track operation is under way  // keypad entry in progress, null-terminated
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

  const Settings& settings() const noexcept { return settings_; }
  // Replaces the settings. Refused, returning false, if a button names a
  // function above kMaxFunction.
  bool set_settings(const Settings& settings) noexcept;

private:
  // Last state reported or commanded for one unit, for drift detection.
  struct UnitState {
    bool known = false;
    std::uint8_t speed = 0;
    bool loco_forward = true;     // the loco's own direction, facing not applied
    bool emergency_stop = false;
    std::uint32_t functions = 0;
  };

  // Per-cab bookkeeping that is not part of the view.
  struct CabControl {
    bool pending = false;          // a speed change is waiting for the rate limit
    bool sent_any = false;         // a speed command has been sent since assignment
    std::uint32_t last_sent_ms = 0;
    UnitState units[kMaxUnits];    // parallel to CabView::units
    // What every unit should match: the train as last commanded, or as the
    // lead last reported when no change of ours was pending.
    std::uint8_t ref_speed = 0;
    bool ref_forward = true;
    bool ref_emergency_stop = false;
  };

  enum class Entry : std::uint8_t {
    None, CabAddress, Recent, Menu, PickCab, UnitAddress, Facing, FunctionNumber,
    ProgMenu, CvNumber, CvValue, NewAddress, PomConfirm
  };
  enum class Purpose : std::uint8_t { AddUnit, RemoveUnit, Function, Pom, ReadCv, WriteCv };
  enum class ProgOp : std::uint8_t { None, ReadCv, WriteCv, ReadAddress, WriteAddress };

  // A momentary function being held: what its press turned on, so the
  // release turns off exactly that.
  struct Held {
    bool active = false;
    std::uint8_t function = 0;
    std::uint8_t count = 0;
    std::uint16_t addresses[kMaxUnits] = {};
  };
  static constexpr std::size_t kFunctionButtons = 4;  // horn, bell, F-A, F-B

  static constexpr std::size_t kMaxDigits = 5;

  CabView& cab(std::size_t i) noexcept { return view_.cabs[i]; }
  void touch() noexcept { ++view_.revision; }

  void on_turn(std::size_t i, std::int16_t detents) noexcept;
  void on_lever(std::size_t i, Direction lever) noexcept;
  void on_key(char key) noexcept;
  void on_press(std::size_t i, Button button) noexcept;
  void on_release(std::size_t i, Button button) noexcept;
  void finish_function(std::uint8_t function) noexcept;
  void finish_number(std::uint16_t number) noexcept;

  // Programming.
  void send_pom() noexcept;
  void start_prog(ProgOp op, std::uint16_t cv, std::uint16_t value) noexcept;
  void on_prog_reply(const dccex::Event& e) noexcept;
  void end_prog(const char* reason) noexcept;  // null: success
  void set_program(const char* text, bool busy) noexcept;
  const ButtonFunction& button_setting(std::size_t slot) const noexcept;
  std::size_t function_targets(std::size_t i, std::uint8_t function, std::uint16_t* out) const noexcept;
  void toggle_function(std::size_t i, std::uint8_t function) noexcept;
  void set_function(std::uint16_t address, std::uint8_t function, bool on) noexcept;
  void stop_cab(std::size_t i, bool send_each) noexcept;
  void layout_stop() noexcept;
  void on_power(const dccex::Event& e) noexcept;
  void set_power(dnt::Power power) noexcept;
  void set_station(std::uint16_t major, std::uint16_t minor, std::uint16_t patch, dccex::StringView text) noexcept;
  void on_digits_step(char key) noexcept;
  void finish_address(std::uint16_t address) noexcept;
  void on_message(dccex::StringView message) noexcept;
  static void on_message_thunk(void* self, dccex::StringView message) noexcept;

  void assign(std::size_t i, std::uint16_t address) noexcept;
  void put_train(std::size_t i, const Unit* units, std::size_t count) noexcept;

  // Recent trains.
  std::size_t recent_index(std::uint8_t id) const noexcept;
  std::size_t find_recent(const Unit* units, std::size_t count) const noexcept;
  void use_train(std::size_t i) noexcept;
  void sync_recent(std::size_t i) noexcept;
  void drop_recent(std::size_t index) noexcept;
  void refresh_on_cab() noexcept;
  std::size_t next_recent(std::size_t cab, std::size_t after) const noexcept;
  const char* check_add(std::size_t i, std::uint16_t address) const noexcept;
  void add_unit(std::size_t i, std::uint16_t address, bool reversed) noexcept;
  bool remove_unit(std::size_t i, std::uint16_t address) noexcept;
  void command_speed(std::size_t i, std::uint8_t speed, bool forward, bool immediate) noexcept;
  void send_speed(std::size_t i) noexcept;
  void send_unit(std::size_t i, std::size_t u) noexcept;
  void send_query(std::uint16_t address) noexcept;
  bool update_drift(std::size_t i) noexcept;

  void start_entry(Entry entry) noexcept;
  void end_entry() noexcept;
  void update_prompt() noexcept;

  Settings settings_;
  SendFn send_;
  void* send_ctx_;
  View view_;
  CabControl control_[kCabCount];
  Held held_[kCabCount][kFunctionButtons];
  // Track power as reported: one bit per track A..H.
  std::uint8_t tracks_known_ = 0;
  std::uint8_t tracks_on_ = 0;
  // Recent trains: an id per entry, parallel to view_.recent, and the id of
  // the entry for each cab's train (0 for none).
  std::uint8_t recent_id_[kRecentCapacity] = {};
  std::uint8_t cab_entry_[kCabCount] = {};
  std::size_t recent_pos_ = 0;  // the entry shown while browsing

  // Programming: the CV and value being entered, and the operation under way.
  std::uint16_t entry_cv_ = 0;
  std::uint16_t entry_value_ = 0;
  ProgOp prog_op_ = ProgOp::None;
  std::uint16_t prog_cv_ = 0;
  std::uint16_t prog_value_ = 0;  // the value or address written
  std::uint32_t prog_started_ms_ = 0;
  dccex::Framer<> framer_;
  std::uint32_t now_ = 0;

  // Keypad entry in progress.
  Entry entry_ = Entry::None;
  Purpose purpose_ = Purpose::AddUnit;
  std::size_t entry_cab_ = 0;
  std::uint16_t entry_address_ = 0;
  char digits_[kMaxDigits] = {};
  std::size_t digit_count_ = 0;
  const char* entry_error_ = nullptr;  // shown in place of the digits
  std::uint32_t last_key_ms_ = 0;
};

}  // namespace dnt
