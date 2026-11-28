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
    case Input::Type::Press:
    case Input::Type::Release:
      break;  // buttons arrive in a later slice
  }
}

void Throttle::on_turn(std::size_t i, std::int16_t detents) noexcept {
  const CabView& c = cab(i);
  if (c.address == 0 || !c.known || c.lever == Direction::Neutral) return;

  int target = c.speed + detents;
  if (target < 0) target = 0;
  if (target > kMaxSpeed) target = kMaxSpeed;
  const auto speed = static_cast<std::uint8_t>(target);

  // A moving loco keeps its direction until it stops, even if the lever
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
  if (c.address == 0 || !c.known) return;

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

  if (key == 'A' || key == 'B') {
    entry_ = Entry::CabAddress;
    entry_cab_ = key == 'A' ? 0 : 1;
    digit_count_ = 0;
    entry_error_ = false;
    update_prompt();
    return;
  }
  if (key == 'C' || key == 'D') {  // their entries arrive in a later slice
    end_entry();
    return;
  }
  if (entry_ == Entry::None) return;

  if (key >= '0' && key <= '9') {
    if (digit_count_ < kMaxDigits) digits_[digit_count_++] = key;
    entry_error_ = false;
  } else if (key == '*') {
    if (digit_count_ == 0) {
      end_entry();
      return;
    }
    --digit_count_;
    entry_error_ = false;
  } else if (key == '#') {
    if (digit_count_ == 0) {
      assign(entry_cab_, 0);
      end_entry();
      return;
    }
    std::uint32_t address = 0;
    for (std::size_t d = 0; d < digit_count_; ++d) {
      address = address * 10u + static_cast<std::uint32_t>(digits_[d] - '0');
    }
    if (address >= 1 && address <= kMaxAddress) {
      assign(entry_cab_, static_cast<std::uint16_t>(address));
      end_entry();
      return;
    }
    entry_error_ = true;
    digit_count_ = 0;
  }
  update_prompt();
}

void Throttle::end_entry() noexcept {
  entry_ = Entry::None;
  digit_count_ = 0;
  entry_error_ = false;
  update_prompt();
}

void Throttle::update_prompt() noexcept {
  char next[kPromptSize];
  std::size_t pos = 0;
  next[0] = '\0';
  if (entry_ == Entry::CabAddress) {
    append(next, sizeof next, pos, "Cab ");
    append(next, sizeof next, pos, cab_letter(entry_cab_));
    append(next, sizeof next, pos, " address: ");
    if (entry_error_) {
      append(next, sizeof next, pos, "1 to 10239");
    } else {
      for (std::size_t d = 0; d < digit_count_; ++d) append(next, sizeof next, pos, digits_[d]);
    }
  }
  if (!same_text(next, view_.prompt)) {
    for (std::size_t k = 0; k <= pos; ++k) view_.prompt[k] = next[k];
    touch();
  }
}

// --- Locos ------------------------------------------------------------------------

void Throttle::assign(std::size_t i, std::uint16_t address) noexcept {
  CabView& c = cab(i);
  const Direction lever = c.lever;
  c = CabView{};
  c.lever = lever;
  c.address = address;
  control_[i] = CabControl{};
  touch();
  if (address != 0 && view_.connected) send_query(address);
}

void Throttle::command_speed(std::size_t i, std::uint8_t speed, bool forward, bool immediate) noexcept {
  CabView& c = cab(i);
  c.speed = speed;
  c.forward = forward;
  c.emergency_stop = false;
  touch();

  CabControl& ctl = control_[i];
  if (!view_.connected) {
    ctl.pending = false;
    return;
  }
  if (immediate || !ctl.sent_any || now_ - ctl.last_sent_ms >= kSpeedIntervalMs) {
    send_speed(i);
    // A stop or reverse from the lever bypasses the rate limit and does not
    // hold back the encoder that follows it.
    if (immediate) ctl.sent_any = false;
  } else {
    ctl.pending = true;
  }
}

void Throttle::send_speed(std::size_t i) noexcept {
  const CabView& c = cab(i);
  char buf[dccex::kMaxCommandSize];
  const dccex::Encoded r = dccex::encode::throttle(buf, c.address, c.speed, c.forward);
  if (r.ok()) send_(send_ctx_, buf, r.length);
  control_[i].pending = false;
  control_[i].sent_any = true;
  control_[i].last_sent_ms = now_;
}

void Throttle::send_query(std::uint16_t address) noexcept {
  char buf[dccex::kMaxCommandSize];
  const dccex::Encoded r = dccex::encode::query_loco(buf, address);
  if (r.ok()) send_(send_ctx_, buf, r.length);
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
  if (e.type != dccex::EventType::Loco) return;

  const dccex::LocoState& loco = e.loco;
  for (std::size_t i = 0; i < kCabCount; ++i) {
    CabView& c = cab(i);
    if (c.address != loco.cab) continue;

    CabView next = c;
    next.known = true;
    next.functions = loco.functions;
    next.emergency_stop = loco.emergency_stop;
    // A pending local change is newer than what the station is echoing,
    // unless the station reports an emergency stop, which always wins.
    if (!control_[i].pending || loco.emergency_stop) {
      next.speed = loco.speed;
      next.forward = loco.forward;
      control_[i].pending = false;
    }

    if (next.known != c.known || next.functions != c.functions ||
        next.emergency_stop != c.emergency_stop || next.speed != c.speed ||
        next.forward != c.forward) {
      c = next;
      touch();
    }
  }
}

void Throttle::set_connected(bool connected) noexcept {
  framer_.reset();
  for (auto& ctl : control_) ctl = CabControl{};
  if (view_.connected != connected) {
    view_.connected = connected;
    touch();
  }
  if (!connected) return;

  char buf[dccex::kMaxCommandSize];
  const dccex::Encoded r = dccex::encode::status(buf);
  if (r.ok()) send_(send_ctx_, buf, r.length);

  for (std::size_t i = 0; i < kCabCount; ++i) {
    const std::uint16_t address = cab(i).address;
    if (address == 0) continue;
    bool asked = false;
    for (std::size_t j = 0; j < i; ++j) asked = asked || cab(j).address == address;
    if (!asked) send_query(address);
  }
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
