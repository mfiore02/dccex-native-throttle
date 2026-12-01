#include "dnt/throttle.hpp"

#include "dccex/decoder.hpp"
#include "dccex/encoder.hpp"

namespace dnt {
namespace {

constexpr std::uint8_t kMaxSpeed = 126;
constexpr std::uint16_t kMaxAddress = 10239;
constexpr std::uint32_t kSpeedIntervalMs = 50;    // minimum gap between speed commands per cab
constexpr std::uint32_t kEntryTimeoutMs = 10000;  // abandon a keypad entry after this idle time

constexpr std::size_t index(Cab c) noexcept { return static_cast<std::size_t>(c); }
constexpr char cab_letter(std::size_t i) noexcept { return i == 0 ? 'A' : 'B'; }

// Appends a null-terminated string to buf at pos, never past the end.
void append(char* buf, std::size_t size, std::size_t& pos, const char* text) noexcept {
  while (*text != '\0' && pos + 1 < size) buf[pos++] = *text++;
  buf[pos] = '\0';
}

void append(char* buf, std::size_t size, std::size_t& pos, char c) noexcept {
  if (pos + 1 < size) buf[pos++] = c;
  buf[pos] = '\0';
}

bool same_text(const char* a, const char* b) noexcept {
  while (*a != '\0' && *a == *b) {
    ++a;
    ++b;
  }
  return *a == *b;
}

}  // namespace

Throttle::Throttle(SendFn send, void* ctx) noexcept : send_(send), send_ctx_(ctx), view_() {}

// --- Inputs ---------------------------------------------------------------------

void Throttle::handle(const Input& input) noexcept {
  switch (input.type) {
    case Input::Type::Turn: on_turn(index(input.cab), input.detents); break;
    case Input::Type::Direction: on_lever(index(input.cab), input.direction); break;
    case Input::Type::Key: on_key(input.key); break;
    case Input::Type::Press: on_press(index(input.cab), input.button); break;
    case Input::Type::Release: on_release(index(input.cab), input.button); break;
  }
}

void Throttle::on_turn(std::size_t i, std::int16_t detents) noexcept {
  const CabView& c = cab(i);
  if (c.unit_count == 0 || !c.known || c.lever == Direction::Neutral) return;

  int target = c.speed + detents;
  if (target < 0) target = 0;
  if (target > kMaxSpeed) target = kMaxSpeed;
  const auto speed = static_cast<std::uint8_t>(target);

  // A moving train keeps its direction until it stops, even if the lever
  // disagrees (possible right after assignment). From a stop, the lever decides.
  const bool forward = c.speed > 0 ? c.forward : c.lever == Direction::Forward;
  if (speed == c.speed && forward == c.forward) return;
  command_speed(i, speed, forward, /*immediate=*/false);
}

void Throttle::on_lever(std::size_t i, Direction lever) noexcept {
  CabView& c = cab(i);
  if (c.lever != lever) {
    c.lever = lever;
    touch();
  }
  if (c.unit_count == 0 || !c.known) return;

  if (lever == Direction::Neutral) {
    if (c.speed > 0) command_speed(i, 0, c.forward, /*immediate=*/true);
    return;
  }
  const bool forward = lever == Direction::Forward;
  if (forward != c.forward) command_speed(i, 0, forward, /*immediate=*/true);
}

// --- Keypad ---------------------------------------------------------------------

void Throttle::on_key(char key) noexcept {
  last_key_ms_ = now_;

  // In a step that asks for a cab, A and B choose it.
  if (entry_ == Entry::PickCab && (key == 'A' || key == 'B')) {
    entry_cab_ = key == 'A' ? 0 : 1;
    start_entry(purpose_ == Purpose::Function ? Entry::FunctionNumber : Entry::UnitAddress);
    return;
  }
  // Otherwise a letter starts a new entry.
  if (key == 'A' || key == 'B') {
    entry_cab_ = key == 'A' ? 0 : 1;
    start_entry(Entry::CabAddress);
    return;
  }
  if (key == 'D') {
    start_entry(Entry::Menu);
    return;
  }
  if (key == 'C') {
    purpose_ = Purpose::Function;
    start_entry(Entry::PickCab);
    return;
  }

  switch (entry_) {
    case Entry::None:
      return;
    case Entry::Menu:
      if (key == '5' || key == '6') {
        purpose_ = key == '5' ? Purpose::AddUnit : Purpose::RemoveUnit;
        start_entry(Entry::PickCab);
      } else if (key == '1' || key == '0') {
        if (view_.connected) {
          char buf[dccex::kMaxCommandSize];
          const dccex::Encoded r = dccex::encode::power(buf, dccex::PowerTarget::All, key == '1');
          if (r.ok()) send_(send_ctx_, buf, r.length);
        }
        end_entry();
      } else if (key != '#') {
        end_entry();  // '*', and menu items that arrive in later slices
      }
      return;
    case Entry::PickCab:
      if (key == '*') end_entry();
      return;
    case Entry::Facing:
      if (key == '1' || key == '2') {
        add_unit(entry_cab_, entry_address_, key == '2');
        end_entry();
      } else if (key == '*') {
        end_entry();
      }
      return;
    case Entry::CabAddress:
    case Entry::UnitAddress:
    case Entry::FunctionNumber:
      on_digits_step(key);
      return;
  }
}

void Throttle::on_digits_step(char key) noexcept {
  if (key >= '0' && key <= '9') {
    if (digit_count_ < kMaxDigits) digits_[digit_count_++] = key;
    entry_error_ = nullptr;
  } else if (key == '*') {
    if (digit_count_ == 0) {
      end_entry();
      return;
    }
    --digit_count_;
  } else if (key == '#') {
    if (digit_count_ == 0) {
      if (entry_ == Entry::CabAddress) {  // A # clears the cab
        assign(entry_cab_, 0);
        end_entry();
      }
      return;
    }
    std::uint32_t address = 0;
    for (std::size_t d = 0; d < digit_count_; ++d) {
      address = address * 10u + static_cast<std::uint32_t>(digits_[d] - '0');
    }
    digit_count_ = 0;
    if (entry_ == Entry::FunctionNumber) {
      if (address > kMaxFunction) {
        entry_error_ = "0 to 28";
      } else {
        finish_function(static_cast<std::uint8_t>(address));
        return;
      }
    } else if (address < 1 || address > kMaxAddress) {
      entry_error_ = "1 to 10239";
    } else {
      finish_address(static_cast<std::uint16_t>(address));
      return;
    }
  }
  update_prompt();
}

// An address was entered and is in range.
void Throttle::finish_address(std::uint16_t address) noexcept {
  if (entry_ == Entry::CabAddress) {
    assign(entry_cab_, address);
    end_entry();
    return;
  }
  if (purpose_ == Purpose::AddUnit) {
    entry_error_ = check_add(entry_cab_, address);
    if (entry_error_ == nullptr) {
      entry_address_ = address;
      start_entry(Entry::Facing);
      return;
    }
  } else if (remove_unit(entry_cab_, address)) {
    end_entry();
    return;
  } else {
    entry_error_ = "not in train";
  }
  update_prompt();
}

// A function number was entered and is in range.
void Throttle::finish_function(std::uint8_t function) noexcept {
  const CabView& c = cab(entry_cab_);
  if (c.unit_count == 0) {
    entry_error_ = "no train";
  } else if (!c.known) {
    entry_error_ = "no state yet";
  } else {
    toggle_function(entry_cab_, function);
    end_entry();
    return;
  }
  update_prompt();
}

void Throttle::start_entry(Entry entry) noexcept {
  entry_ = entry;
  digit_count_ = 0;
  entry_error_ = nullptr;
  update_prompt();
}

void Throttle::end_entry() noexcept { start_entry(Entry::None); }

void Throttle::update_prompt() noexcept {
  char next[kPromptSize];
  std::size_t pos = 0;
  next[0] = '\0';
  const auto put = [&](const char* text) { append(next, sizeof next, pos, text); };

  switch (entry_) {
    case Entry::None: break;
    case Entry::Menu: put("Menu: "); break;
    case Entry::PickCab:
      put(purpose_ == Purpose::AddUnit      ? "Add unit to cab: "
          : purpose_ == Purpose::RemoveUnit ? "Remove unit from cab: "
                                            : "Function on cab: ");
      break;
    case Entry::Facing: put("Facing 1=same 2=rev"); break;
    case Entry::CabAddress:
    case Entry::UnitAddress:
    case Entry::FunctionNumber:
      put(entry_ == Entry::UnitAddress ? (purpose_ == Purpose::AddUnit ? "Add to cab " : "Remove from cab ")
                                       : "Cab ");
      append(next, sizeof next, pos, cab_letter(entry_cab_));
      put(entry_ == Entry::CabAddress       ? " address: "
          : entry_ == Entry::FunctionNumber ? " function: "
                                            : ": ");
      if (entry_error_ != nullptr) {
        put(entry_error_);
      } else {
        for (std::size_t d = 0; d < digit_count_; ++d) append(next, sizeof next, pos, digits_[d]);
      }
      break;
  }
  if (!same_text(next, view_.prompt)) {
    for (std::size_t k = 0; k <= pos; ++k) view_.prompt[k] = next[k];
    touch();
  }
}

// --- Trains --------------------------------------------------------------------------

void Throttle::assign(std::size_t i, std::uint16_t address) noexcept {
  CabView& c = cab(i);
  const Direction lever = c.lever;
  c = CabView{};
  c.lever = lever;
  if (address != 0) {
    c.units[0].address = address;
    c.unit_count = 1;
  }
  control_[i] = CabControl{};
  touch();
  if (address != 0 && view_.connected) send_query(address);
}

// Why `address` cannot be added to cab i's train, or null if it can.
const char* Throttle::check_add(std::size_t i, std::uint16_t address) const noexcept {
  const CabView& c = view_.cabs[i];
  if (c.unit_count == 0) return "no train";
  if (!c.known) return "no state yet";
  if (c.speed != 0) return "stop train first";
  for (std::size_t u = 0; u < c.unit_count; ++u) {
    if (c.units[u].address == address) return "already in train";
  }
  if (c.unit_count >= kMaxUnits) return "train full";
  return nullptr;
}

void Throttle::add_unit(std::size_t i, std::uint16_t address, bool reversed) noexcept {
  if (check_add(i, address) != nullptr) return;
  CabView& c = cab(i);
  const std::size_t u = c.unit_count;
  c.units[u].address = address;
  c.units[u].reversed = reversed;
  c.unit_count = static_cast<std::uint8_t>(u + 1);
  touch();
  // The train is stopped: send the new unit the same, which sets its direction.
  if (view_.connected) send_unit(i, u);
}

bool Throttle::remove_unit(std::size_t i, std::uint16_t address) noexcept {
  CabView& c = cab(i);
  CabControl& ctl = control_[i];
  std::size_t found = c.unit_count;
  for (std::size_t u = 0; u < c.unit_count; ++u) {
    if (c.units[u].address == address) found = u;
  }
  if (found == c.unit_count) return false;

  if (c.unit_count == 1) {
    assign(i, 0);
    return true;
  }
  for (std::size_t u = found; u + 1 < c.unit_count; ++u) {
    c.units[u] = c.units[u + 1];
    ctl.units[u] = ctl.units[u + 1];
  }
  c.unit_count = static_cast<std::uint8_t>(c.unit_count - 1);
  c.units[c.unit_count] = Unit{};  // slots past the count stay default
  ctl.units[c.unit_count] = UnitState{};

  if (found == 0) {  // a new lead: show its state
    const UnitState& lead = ctl.units[0];
    c.known = lead.known;
    c.speed = lead.speed;
    c.forward = lead.loco_forward != c.units[0].reversed;
    c.emergency_stop = lead.emergency_stop;
    c.functions = lead.functions;
    ctl.pending = false;
    ctl.ref_speed = c.speed;
    ctl.ref_forward = c.forward;
    ctl.ref_emergency_stop = c.emergency_stop;
  }
  touch();
  update_drift(i);
  return true;
}

void Throttle::command_speed(std::size_t i, std::uint8_t speed, bool forward, bool immediate) noexcept {
  CabView& c = cab(i);
  c.speed = speed;
  c.forward = forward;
  c.emergency_stop = false;
  touch();

  CabControl& ctl = control_[i];
  if (!view_.connected) return;
  if (immediate || !ctl.sent_any || now_ - ctl.last_sent_ms >= kSpeedIntervalMs) {
    send_speed(i);
    // A stop or reverse from the lever bypasses the rate limit and does not
    // hold back the encoder that follows it.
    if (immediate) ctl.sent_any = false;
  } else {
    ctl.pending = true;
  }
}

// Sends the train's speed and direction to every unit.
void Throttle::send_speed(std::size_t i) noexcept {
  const CabView& c = cab(i);
  CabControl& ctl = control_[i];
  for (std::size_t u = 0; u < c.unit_count; ++u) send_unit(i, u);
  ctl.pending = false;
  ctl.sent_any = true;
  ctl.last_sent_ms = now_;
  ctl.ref_speed = c.speed;
  ctl.ref_forward = c.forward;
  ctl.ref_emergency_stop = false;
  if (update_drift(i)) touch();
}

// Sends the train's speed and direction to one unit, facing applied, and
// records that as the unit's expected state.
void Throttle::send_unit(std::size_t i, std::size_t u) noexcept {
  const CabView& c = cab(i);
  const bool loco_forward = c.forward != c.units[u].reversed;
  char buf[dccex::kMaxCommandSize];
  const dccex::Encoded r = dccex::encode::throttle(buf, c.units[u].address, c.speed, loco_forward);
  if (r.ok()) send_(send_ctx_, buf, r.length);

  UnitState& us = control_[i].units[u];
  us.known = true;
  us.speed = c.speed;
  us.loco_forward = loco_forward;
  us.emergency_stop = false;
}

void Throttle::send_query(std::uint16_t address) noexcept {
  char buf[dccex::kMaxCommandSize];
  const dccex::Encoded r = dccex::encode::query_loco(buf, address);
  if (r.ok()) send_(send_ctx_, buf, r.length);
}

// Recomputes cab i's drift flag. Returns true if it changed.
bool Throttle::update_drift(std::size_t i) noexcept {
  CabView& c = cab(i);
  const CabControl& ctl = control_[i];
  bool drift = false;
  for (std::size_t u = 1; u < c.unit_count; ++u) {
    const UnitState& us = ctl.units[u];
    if (!us.known) continue;
    if (us.emergency_stop != ctl.ref_emergency_stop) {
      drift = true;
    } else if (!ctl.ref_emergency_stop) {
      const bool expected_forward = ctl.ref_forward != c.units[u].reversed;
      if (us.speed != ctl.ref_speed || (ctl.ref_speed > 0 && us.loco_forward != expected_forward)) {
        drift = true;
      }
    }
  }
  if (drift == c.drift) return false;
  c.drift = drift;
  return true;
}

// --- Buttons and functions -------------------------------------------------------

void Throttle::on_press(std::size_t i, Button button) noexcept {
  if (button == Button::EmergencyStop) {
    layout_stop();
    return;
  }
  if (button == Button::Encoder) {
    stop_cab(i, /*send_each=*/true);
    return;
  }
  const CabView& c = cab(i);
  if (c.unit_count == 0 || !c.known) return;
  const std::size_t slot = static_cast<std::size_t>(button) - static_cast<std::size_t>(Button::Horn);
  const ButtonFunction& b = button_setting(slot);
  if (!b.momentary) {
    toggle_function(i, b.function);
    return;
  }
  Held& h = held_[i][slot];
  h.active = true;
  h.function = b.function;
  h.count = static_cast<std::uint8_t>(function_targets(i, b.function, h.addresses));
  for (std::size_t k = 0; k < h.count; ++k) set_function(h.addresses[k], b.function, true);
}

void Throttle::on_release(std::size_t i, Button button) noexcept {
  if (button == Button::EmergencyStop || button == Button::Encoder) return;
  Held& h = held_[i][static_cast<std::size_t>(button) - static_cast<std::size_t>(Button::Horn)];
  if (!h.active) return;
  h.active = false;
  for (std::size_t k = 0; k < h.count; ++k) set_function(h.addresses[k], h.function, false);
}

const ButtonFunction& Throttle::button_setting(std::size_t slot) const noexcept {
  switch (slot) {
    case 0: return settings_.horn;
    case 1: return settings_.bell;
    case 2: return settings_.function_a;
    default: return settings_.function_b;
  }
}

// The addresses a function goes to on cab i, by its route. Returns the count.
std::size_t Throttle::function_targets(std::size_t i, std::uint8_t function, std::uint16_t* out) const noexcept {
  const CabView& c = view_.cabs[i];
  const std::size_t n = settings_.route(function) == Route::Train ? c.unit_count : 1;
  for (std::size_t u = 0; u < n; ++u) out[u] = c.units[u].address;
  return n;
}

// Toggles from the lead's state; every target is set to the lead's new state.
void Throttle::toggle_function(std::size_t i, std::uint8_t function) noexcept {
  const bool on = ((cab(i).functions >> function) & 1u) == 0;
  std::uint16_t targets[kMaxUnits];
  const std::size_t n = function_targets(i, function, targets);
  for (std::size_t k = 0; k < n; ++k) set_function(targets[k], function, on);
}

// Sends one function to one loco, and shows it at once on every cab holding it.
void Throttle::set_function(std::uint16_t address, std::uint8_t function, bool on) noexcept {
  if (view_.connected) {
    char buf[dccex::kMaxCommandSize];
    const dccex::Encoded r = dccex::encode::function(buf, address, function, on);
    if (r.ok()) send_(send_ctx_, buf, r.length);
  }
  const std::uint32_t bit = std::uint32_t{1} << function;
  for (std::size_t i = 0; i < kCabCount; ++i) {
    CabView& c = cab(i);
    for (std::size_t u = 0; u < c.unit_count; ++u) {
      if (c.units[u].address != address) continue;
      UnitState& us = control_[i].units[u];
      us.functions = on ? (us.functions | bit) : (us.functions & ~bit);
      if (u == 0) c.functions = on ? (c.functions | bit) : (c.functions & ~bit);
    }
  }
  touch();
}

// --- Emergency stops -----------------------------------------------------------------

// Shows cab i's train as emergency stopped, and with send_each sends the stop
// to every unit. Works before the train's state is known.
void Throttle::stop_cab(std::size_t i, bool send_each) noexcept {
  CabView& c = cab(i);
  if (c.unit_count == 0) return;
  CabControl& ctl = control_[i];
  c.speed = 0;
  c.emergency_stop = true;
  ctl.pending = false;
  ctl.sent_any = false;
  ctl.ref_emergency_stop = true;  // speed and direction don't matter while stopped
  for (std::size_t u = 0; u < c.unit_count; ++u) {
    const bool loco_forward = c.forward != c.units[u].reversed;
    if (send_each && view_.connected) {
      char buf[dccex::kMaxCommandSize];
      const dccex::Encoded r = dccex::encode::emergency_stop(buf, c.units[u].address, loco_forward);
      if (r.ok()) send_(send_ctx_, buf, r.length);
    }
    UnitState& us = ctl.units[u];
    us.known = true;
    us.emergency_stop = true;
  }
  update_drift(i);
  touch();
}

void Throttle::layout_stop() noexcept {
  if (view_.connected) {
    char buf[dccex::kMaxCommandSize];
    dccex::Encoded r = dccex::encode::emergency_stop_all(buf);
    if (r.ok()) send_(send_ctx_, buf, r.length);
    r = dccex::encode::power(buf, dccex::PowerTarget::All, false);
    if (r.ok()) send_(send_ctx_, buf, r.length);
  }
  for (std::size_t i = 0; i < kCabCount; ++i) stop_cab(i, /*send_each=*/false);
}

// --- Station ------------------------------------------------------------------------

void Throttle::receive(const char* data, std::size_t len) noexcept {
  framer_.feed(data, len, &Throttle::on_message_thunk, this);
}

void Throttle::on_message_thunk(void* self, dccex::StringView message) noexcept {
  static_cast<Throttle*>(self)->on_message(message);
}

void Throttle::on_message(dccex::StringView message) noexcept {
  const dccex::Event e = dccex::decode(message);
  if (e.type == dccex::EventType::PowerAll || e.type == dccex::EventType::PowerTrack ||
      e.type == dccex::EventType::PowerRole) {
    on_power(e);
    return;
  }
  if (e.type != dccex::EventType::Loco) return;
  const dccex::LocoState& loco = e.loco;

  for (std::size_t i = 0; i < kCabCount; ++i) {
    CabView& c = cab(i);
    CabControl& ctl = control_[i];
    bool changed = false;

    for (std::size_t u = 0; u < c.unit_count; ++u) {
      if (c.units[u].address != loco.cab) continue;
      UnitState& us = ctl.units[u];
      us.known = true;
      us.speed = loco.speed;
      us.loco_forward = loco.forward;
      us.emergency_stop = loco.emergency_stop;
      us.functions = loco.functions;
      if (u != 0) continue;

      // The lead sets what the cab shows.
      CabView next = c;
      next.known = true;
      next.functions = loco.functions;
      next.emergency_stop = loco.emergency_stop;
      // A pending local change is newer than what the station is echoing,
      // unless the station reports an emergency stop, which always wins.
      if (!ctl.pending || loco.emergency_stop) {
        next.speed = loco.speed;
        next.forward = loco.forward != c.units[0].reversed;
        ctl.pending = false;
        ctl.ref_speed = next.speed;
        ctl.ref_forward = next.forward;
        ctl.ref_emergency_stop = loco.emergency_stop;
      }
      if (next.known != c.known || next.functions != c.functions ||
          next.emergency_stop != c.emergency_stop || next.speed != c.speed ||
          next.forward != c.forward) {
        c = next;
        changed = true;
      }
    }

    if (update_drift(i)) changed = true;
    if (changed) touch();
  }
}

void Throttle::on_power(const dccex::Event& e) noexcept {
  const dccex::Power& p = e.power;
  if (e.type == dccex::EventType::PowerAll) {
    tracks_known_ = 0xFF;
    tracks_on_ = p.on ? 0xFF : 0;
  } else if (e.type == dccex::EventType::PowerTrack) {
    const auto bit = static_cast<std::uint8_t>(1u << (p.track - 'A'));
    tracks_known_ = static_cast<std::uint8_t>(tracks_known_ | bit);
    tracks_on_ = p.on ? static_cast<std::uint8_t>(tracks_on_ | bit) : static_cast<std::uint8_t>(tracks_on_ & ~bit);
  } else if (p.role != dccex::Role::Prog && p.on) {  // main or join on
    tracks_known_ = 0xFF;
    tracks_on_ = 0xFF;
  } else {
    return;  // the programming track is not layout power
  }
  const std::uint8_t on = static_cast<std::uint8_t>(tracks_on_ & tracks_known_);
  set_power(on == tracks_known_ ? Power::On : on == 0 ? Power::Off : Power::Partial);
}

void Throttle::set_power(dnt::Power power) noexcept {
  if (view_.power == power) return;
  view_.power = power;
  touch();
}

void Throttle::set_connected(bool connected) noexcept {
  framer_.reset();
  tracks_known_ = 0;  // every track's bit is set again when it is next reported
  set_power(Power::Unknown);
  for (auto& ctl : control_) {
    ctl.pending = false;
    ctl.sent_any = false;
  }
  if (view_.connected != connected) {
    view_.connected = connected;
    touch();
  }
  if (!connected) return;

  char buf[dccex::kMaxCommandSize];
  const dccex::Encoded r = dccex::encode::status(buf);
  if (r.ok()) send_(send_ctx_, buf, r.length);

  // One query per distinct address on either cab.
  for (std::size_t i = 0; i < kCabCount; ++i) {
    for (std::size_t u = 0; u < cab(i).unit_count; ++u) {
      const std::uint16_t address = cab(i).units[u].address;
      bool asked = false;
      for (std::size_t j = 0; j <= i && !asked; ++j) {
        const std::size_t limit = j == i ? u : cab(j).unit_count;
        for (std::size_t v = 0; v < limit; ++v) asked = asked || cab(j).units[v].address == address;
      }
      if (!asked) send_query(address);
    }
  }
}

// --- Settings -----------------------------------------------------------------------

bool Throttle::set_settings(const Settings& settings) noexcept {
  const ButtonFunction* buttons[] = {&settings.horn, &settings.bell, &settings.function_a, &settings.function_b};
  for (const ButtonFunction* b : buttons) {
    if (b->function > kMaxFunction) return false;
  }
  settings_ = settings;
  return true;
}

// --- Time ----------------------------------------------------------------------------

void Throttle::tick(std::uint32_t now_ms) noexcept {
  now_ = now_ms;

  for (std::size_t i = 0; i < kCabCount; ++i) {
    if (view_.connected && control_[i].pending && now_ - control_[i].last_sent_ms >= kSpeedIntervalMs) {
      send_speed(i);
    }
  }

  if (entry_ != Entry::None && now_ - last_key_ms_ >= kEntryTimeoutMs) end_entry();
}

}  // namespace dnt
