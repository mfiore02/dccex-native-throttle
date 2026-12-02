#include "dnt/throttle.hpp"

#include "dccex/decoder.hpp"
#include "dccex/encoder.hpp"

namespace dnt {
namespace {

constexpr std::uint8_t kMaxSpeed = 126;
constexpr std::uint16_t kMaxAddress = 10239;
constexpr std::uint32_t kSpeedIntervalMs = 50;    // minimum gap between speed commands per cab
constexpr std::uint32_t kEntryTimeoutMs = 10000;  // abandon a keypad entry after this idle time
constexpr std::uint32_t kProgTimeoutMs = 15000;   // give up on a programming-track reply
constexpr std::uint16_t kMaxCv = 1024;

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

void append_number(char* buf, std::size_t size, std::size_t& pos, std::uint32_t n) noexcept {
  char digits[10];
  std::size_t count = 0;
  do {
    digits[count++] = static_cast<char>('0' + n % 10);
    n /= 10;
  } while (n != 0);
  while (count > 0) append(buf, size, pos, digits[--count]);
}

// A line of text built in place: Text() << "CV " << 29 << " = " << 6.
struct Text {
  char buf[kPromptSize] = {};
  std::size_t pos = 0;
  Text& operator<<(const char* s) noexcept {
    append(buf, sizeof buf, pos, s);
    return *this;
  }
  Text& operator<<(std::uint32_t n) noexcept {
    append_number(buf, sizeof buf, pos, n);
    return *this;
  }
};

// Whether a recent entry is exactly these units and facings.
bool same_train(const RecentTrain& t, const Unit* units, std::size_t count) noexcept {
  if (t.unit_count != count) return false;
  for (std::size_t u = 0; u < count; ++u) {
    if (t.units[u].address != units[u].address || t.units[u].reversed != units[u].reversed) return false;
  }
  return true;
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
  if (!view_.program_busy) set_program("", false);  // a result stays until the next key

  // In a step that asks for a cab, A and B choose it.
  if (entry_ == Entry::PickCab && (key == 'A' || key == 'B')) {
    const std::size_t c = key == 'A' ? 0 : 1;
    if (purpose_ == Purpose::Pom && cab(c).unit_count == 0) {
      entry_error_ = c == 0 ? "no train on A" : "no train on B";
      update_prompt();
      return;
    }
    entry_cab_ = c;
    start_entry(purpose_ == Purpose::Function ? Entry::FunctionNumber
                : purpose_ == Purpose::Pom    ? Entry::CvNumber
                                              : Entry::UnitAddress);
    return;
  }
  // Otherwise a letter starts a new entry, except that the same cab's key
  // with nothing typed browses the recent trains, and steps through them.
  if (key == 'A' || key == 'B') {
    const std::size_t c = key == 'A' ? 0 : 1;
    const bool same_cab = entry_cab_ == c;
    if (same_cab && entry_ == Entry::Recent) {
      recent_pos_ = next_recent(c, recent_pos_);
      update_prompt();
    } else if (same_cab && entry_ == Entry::CabAddress && digit_count_ == 0) {
      recent_pos_ = next_recent(c, kRecentCapacity);
      start_entry(Entry::Recent);
    } else {
      entry_cab_ = c;
      start_entry(Entry::CabAddress);
    }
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
    case Entry::Recent:
      if (key >= '0' && key <= '9') {
        start_entry(Entry::CabAddress);
        on_digits_step(key);
      } else if (key == '*') {
        end_entry();
      } else if (key == '#' && recent_pos_ < view_.recent_count) {
        const RecentTrain train = view_.recent[recent_pos_];  // a copy: putting it on reorders the list
        put_train(entry_cab_, train.units, train.unit_count);
        end_entry();
      }
      return;
    case Entry::Menu:
      if (key == '5' || key == '6') {
        purpose_ = key == '5' ? Purpose::AddUnit : Purpose::RemoveUnit;
        start_entry(Entry::PickCab);
      } else if (key == '2') {
        purpose_ = Purpose::Pom;
        start_entry(Entry::PickCab);
      } else if (key == '3') {
        if (view_.program_busy) {
          end_entry();
          set_program("Programming track busy", true);
        } else {
          start_entry(Entry::ProgMenu);
        }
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
    case Entry::ProgMenu:
      if (key == '1' || key == '2') {
        purpose_ = key == '1' ? Purpose::ReadCv : Purpose::WriteCv;
        start_entry(Entry::CvNumber);
      } else if (key == '3') {
        end_entry();
        start_prog(ProgOp::ReadAddress, 0, 0);
      } else if (key == '4') {
        start_entry(Entry::NewAddress);
      } else if (key == '*') {
        end_entry();
      }
      return;
    case Entry::PomConfirm:
      if (key == '#') {
        end_entry();
        send_pom();
      } else if (key == '*') {
        end_entry();
      }
      return;
    case Entry::CabAddress:
    case Entry::UnitAddress:
    case Entry::FunctionNumber:
    case Entry::CvNumber:
    case Entry::CvValue:
    case Entry::NewAddress:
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
    std::uint32_t number = 0;
    for (std::size_t d = 0; d < digit_count_; ++d) {
      number = number * 10u + static_cast<std::uint32_t>(digits_[d] - '0');
    }
    digit_count_ = 0;
    // Each step's range, and the refusal shown when outside it.
    std::uint32_t low = 1;
    std::uint32_t high = kMaxAddress;
    const char* range = "1 to 10239";
    if (entry_ == Entry::FunctionNumber) {
      low = 0;
      high = kMaxFunction;
      range = "0 to 28";
    } else if (entry_ == Entry::CvNumber) {
      high = kMaxCv;
      range = "1 to 1024";
    } else if (entry_ == Entry::CvValue) {
      low = 0;
      high = 255;
      range = "0 to 255";
    }
    if (number >= low && number <= high) {
      finish_number(static_cast<std::uint16_t>(number));
      return;
    }
    entry_error_ = range;
  }
  update_prompt();
}

// A number was entered and is in range for the step.
void Throttle::finish_number(std::uint16_t number) noexcept {
  switch (entry_) {
    case Entry::FunctionNumber:
      finish_function(static_cast<std::uint8_t>(number));
      return;
    case Entry::CvNumber:
      entry_cv_ = number;
      if (purpose_ == Purpose::ReadCv) {
        end_entry();
        start_prog(ProgOp::ReadCv, number, 0);
      } else {
        start_entry(Entry::CvValue);
      }
      return;
    case Entry::CvValue:
      entry_value_ = number;
      if (purpose_ == Purpose::Pom) {
        start_entry(Entry::PomConfirm);
      } else {
        end_entry();
        start_prog(ProgOp::WriteCv, entry_cv_, number);
      }
      return;
    case Entry::NewAddress:
      end_entry();
      start_prog(ProgOp::WriteAddress, 0, number);
      return;
    default:
      finish_address(number);
      return;
  }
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
          : purpose_ == Purpose::Pom        ? "POM on cab: "
                                            : "Function on cab: ");
      if (entry_error_ != nullptr) put(entry_error_);
      break;
    case Entry::ProgMenu: put("Prog: 1 read 2 write 3 addr 4 set"); break;
    case Entry::PomConfirm:
      put("Write CV ");
      append_number(next, sizeof next, pos, entry_cv_);
      put(" = ");
      append_number(next, sizeof next, pos, entry_value_);
      put(" to ");
      append_number(next, sizeof next, pos, cab(entry_cab_).address());
      put("? #");
      break;
    case Entry::CvNumber:
    case Entry::CvValue:
    case Entry::NewAddress:
      if (purpose_ == Purpose::Pom) {
        put("POM cab ");
        append(next, sizeof next, pos, cab_letter(entry_cab_));
        put(" CV");
      } else if (entry_ == Entry::NewAddress) {
        put("Write address");
      } else {
        put(purpose_ == Purpose::ReadCv ? "Read CV" : "Write CV");
      }
      if (entry_ == Entry::CvValue) {
        put(" ");
        append_number(next, sizeof next, pos, entry_cv_);
        put(" value");
      }
      put(": ");
      if (entry_error_ != nullptr) {
        put(entry_error_);
      } else {
        for (std::size_t d = 0; d < digit_count_; ++d) append(next, sizeof next, pos, digits_[d]);
      }
      break;
    case Entry::Facing: put("Facing 1=same 2=rev"); break;
    case Entry::Recent:
      put("Cab ");
      append(next, sizeof next, pos, cab_letter(entry_cab_));
      put(" recent: ");
      if (recent_pos_ >= view_.recent_count) {
        put("none");
        break;
      }
      for (std::size_t u = 0; u < view_.recent[recent_pos_].unit_count; ++u) {
        const Unit& unit = view_.recent[recent_pos_].units[u];
        char digits[6];
        std::size_t n = 0;
        for (std::uint16_t a = unit.address; a != 0; a = static_cast<std::uint16_t>(a / 10)) {
          digits[n++] = static_cast<char>('0' + a % 10);
        }
        if (u > 0) append(next, sizeof next, pos, '+');
        while (n > 0) append(next, sizeof next, pos, digits[--n]);
        if (unit.reversed) append(next, sizeof next, pos, 'r');
      }
      break;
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
  const Unit unit{address, false};
  put_train(i, &unit, address != 0 ? 1 : 0);
}

// Puts a train on cab i, or clears it with no units, and asks the station
// for every unit's state.
void Throttle::put_train(std::size_t i, const Unit* units, std::size_t count) noexcept {
  CabView& c = cab(i);
  const Direction lever = c.lever;
  c = CabView{};
  c.lever = lever;
  for (std::size_t u = 0; u < count; ++u) c.units[u] = units[u];
  c.unit_count = static_cast<std::uint8_t>(count);
  control_[i] = CabControl{};
  touch();
  if (view_.connected) {
    for (std::size_t u = 0; u < count; ++u) send_query(units[u].address);
  }
  if (count == 0) {
    cab_entry_[i] = 0;
    refresh_on_cab();
  } else {
    use_train(i);
  }
}

// --- Recent trains --------------------------------------------------------------------

std::size_t Throttle::recent_index(std::uint8_t id) const noexcept {
  for (std::size_t k = 0; k < view_.recent_count; ++k) {
    if (recent_id_[k] == id) return k;
  }
  return view_.recent_count;
}

// The index of the entry with exactly these units and facings, or the count.
std::size_t Throttle::find_recent(const Unit* units, std::size_t count) const noexcept {
  for (std::size_t k = 0; k < view_.recent_count; ++k) {
    if (same_train(view_.recent[k], units, count)) return k;
  }
  return view_.recent_count;
}

// Cab i has just been given its train: bring its entry to the front, adding
// one if the list does not have this train.
void Throttle::use_train(std::size_t i) noexcept {
  const CabView& c = cab(i);
  std::size_t k = find_recent(c.units, c.unit_count);
  RecentTrain train;
  std::uint8_t id = 0;
  if (k < view_.recent_count) {
    train = view_.recent[k];
    id = recent_id_[k];
  } else {
    if (view_.recent_count == kRecentCapacity) {
      // Full: drop the least recently used train not on a cab. With two
      // cabs and more than two entries there is always one.
      std::size_t drop = view_.recent_count;
      for (std::size_t j = view_.recent_count; j-- > 0 && drop == view_.recent_count;) {
        if (recent_id_[j] != cab_entry_[0] && recent_id_[j] != cab_entry_[1]) drop = j;
      }
      drop_recent(drop);
    }
    for (std::size_t u = 0; u < c.unit_count; ++u) train.units[u] = c.units[u];
    train.unit_count = c.unit_count;
    // The smallest id not in use; there are more ids than entries.
    for (id = 1; recent_index(id) < view_.recent_count; ++id) {
    }
    k = view_.recent_count;
    view_.recent_count = static_cast<std::uint8_t>(view_.recent_count + 1);
  }
  for (std::size_t j = k; j > 0; --j) {  // shift the newer entries down one
    view_.recent[j] = view_.recent[j - 1];
    recent_id_[j] = recent_id_[j - 1];
  }
  view_.recent[0] = train;
  recent_id_[0] = id;
  cab_entry_[i] = id;
  refresh_on_cab();
}

// Cab i's train changed: its entry follows, and any entry not on a cab that
// is now the same train is dropped. An entry shared with the other cab stays
// as the other cab still drives it; this cab gets an entry of its own.
void Throttle::sync_recent(std::size_t i) noexcept {
  const CabView& c = cab(i);
  if (cab_entry_[i] == cab_entry_[1 - i]) {
    use_train(i);
    return;
  }
  for (std::size_t j = 0; j < view_.recent_count;) {
    const bool on_cab = recent_id_[j] == cab_entry_[0] || recent_id_[j] == cab_entry_[1];
    if (!on_cab && same_train(view_.recent[j], c.units, c.unit_count)) {
      drop_recent(j);
    } else {
      ++j;
    }
  }
  RecentTrain& e = view_.recent[recent_index(cab_entry_[i])];
  for (std::size_t u = 0; u < kMaxUnits; ++u) e.units[u] = u < c.unit_count ? c.units[u] : Unit{};
  e.unit_count = c.unit_count;
  touch();
}

void Throttle::drop_recent(std::size_t index) noexcept {
  for (std::size_t j = index; j + 1 < view_.recent_count; ++j) {
    view_.recent[j] = view_.recent[j + 1];
    recent_id_[j] = recent_id_[j + 1];
  }
  view_.recent_count = static_cast<std::uint8_t>(view_.recent_count - 1);
  view_.recent[view_.recent_count] = RecentTrain{};
  recent_id_[view_.recent_count] = 0;
}

void Throttle::refresh_on_cab() noexcept {
  for (std::size_t k = 0; k < view_.recent_count; ++k) {
    for (std::size_t i = 0; i < kCabCount; ++i) {
      view_.recent[k].on_cab[i] = cab_entry_[i] != 0 && recent_id_[k] == cab_entry_[i];
    }
  }
  touch();
}

// The next entry to show for cab `c` after index `after` (kRecentCapacity to
// start), skipping the train already on that cab. The count if there is none.
std::size_t Throttle::next_recent(std::size_t c, std::size_t after) const noexcept {
  const std::size_t n = view_.recent_count;
  const std::size_t start = after < n ? after + 1 : 0;
  for (std::size_t step = 0; step < n; ++step) {
    const std::size_t k = (start + step) % n;
    if (recent_id_[k] != cab_entry_[c]) return k;
  }
  return n;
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
  sync_recent(i);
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
  sync_recent(i);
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

// --- Programming -----------------------------------------------------------------------

void Throttle::set_program(const char* text, bool busy) noexcept {
  if (same_text(text, view_.program) && busy == view_.program_busy) return;
  std::size_t pos = 0;
  append(view_.program, sizeof view_.program, pos, text);  // terminates even when empty
  view_.program_busy = busy;
  touch();
}

// Writes the entered CV on the main, to the lead of the cab's train.
void Throttle::send_pom() noexcept {
  if (!view_.connected) {
    set_program("Not connected", view_.program_busy);
    return;
  }
  const std::uint16_t lead = cab(entry_cab_).address();
  char buf[dccex::kMaxCommandSize];
  const dccex::Encoded r =
      dccex::encode::write_cv_main(buf, lead, entry_cv_, static_cast<std::uint8_t>(entry_value_));
  if (r.ok()) send_(send_ctx_, buf, r.length);
  Text t;
  t << "Sent CV " << entry_cv_ << " = " << entry_value_ << " to " << lead;
  set_program(t.buf, view_.program_busy);
}

void Throttle::start_prog(ProgOp op, std::uint16_t cv, std::uint16_t value) noexcept {
  if (!view_.connected) {
    set_program("Not connected", false);
    return;
  }
  char buf[dccex::kMaxCommandSize];
  dccex::Encoded r;
  Text t;
  switch (op) {
    case ProgOp::ReadCv:
      r = dccex::encode::read_cv(buf, cv);
      t << "Reading CV " << cv << "...";
      break;
    case ProgOp::WriteCv:
      r = dccex::encode::write_cv(buf, cv, static_cast<std::uint8_t>(value));
      t << "Writing CV " << cv << " = " << value << "...";
      break;
    case ProgOp::ReadAddress:
      r = dccex::encode::read_address(buf);
      t << "Reading address...";
      break;
    default:
      r = dccex::encode::write_address(buf, value);
      t << "Writing address " << value << "...";
      break;
  }
  if (r.ok()) send_(send_ctx_, buf, r.length);
  prog_op_ = op;
  prog_cv_ = cv;  // prog_value_ is set from the reply
  prog_started_ms_ = now_;
  set_program(t.buf, true);
}

// Ends the operation under way: with a reason it failed, otherwise the
// result is shown from what was read or written.
void Throttle::end_prog(const char* reason) noexcept {
  const bool cv_op = prog_op_ == ProgOp::ReadCv || prog_op_ == ProgOp::WriteCv;
  Text t;
  if (reason != nullptr) {
    if (cv_op) t << "CV " << prog_cv_;
    else t << "Address";
    t << ": " << reason;
  } else if (cv_op) {
    t << "CV " << prog_cv_ << " = " << prog_value_;
    if (prog_op_ == ProgOp::WriteCv) t << " written";
  } else {
    t << "Address " << prog_value_;
    if (prog_op_ == ProgOp::WriteAddress) t << " written";
  }
  prog_op_ = ProgOp::None;
  set_program(t.buf, false);
}

void Throttle::on_prog_reply(const dccex::Event& e) noexcept {
  if (prog_op_ == ProgOp::None) return;
  const char* no_answer = "no answer from loco";
  switch (e.type) {
    case dccex::EventType::Failed:
      end_prog("refused by station");
      return;
    case dccex::EventType::CvRead:
    case dccex::EventType::CvWritten: {
      const ProgOp op = e.type == dccex::EventType::CvRead ? ProgOp::ReadCv : ProgOp::WriteCv;
      if (prog_op_ != op || e.cv.cv != prog_cv_) return;
      if (!e.cv.ok()) {
        end_prog(no_answer);
        return;
      }
      prog_value_ = static_cast<std::uint16_t>(e.cv.value);
      end_prog(nullptr);
      return;
    }
    case dccex::EventType::AddressRead:
      if (e.address.long_unsupported) {
        if (prog_op_ == ProgOp::WriteAddress) end_prog("long not supported");
        return;
      }
      if (prog_op_ != ProgOp::ReadAddress) return;
      break;
    case dccex::EventType::AddressWritten:
      if (prog_op_ != ProgOp::WriteAddress) return;
      break;
    default:
      return;
  }
  if (!e.address.ok()) {
    end_prog(no_answer);
    return;
  }
  prog_value_ = static_cast<std::uint16_t>(e.address.address);
  end_prog(nullptr);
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
  on_prog_reply(e);
  if (e.type == dccex::EventType::Version) {
    set_station(e.version.major, e.version.minor, e.version.patch, e.version.text);
    return;
  }
  if (e.type == dccex::EventType::PowerAll || e.type == dccex::EventType::PowerTrack ||
      e.type == dccex::EventType::PowerRole) {
    on_power(e);
    return;
  }
  if (e.type != dccex::EventType::Loco) return;
  const dccex::LocoState& loco = e.loco;

  for (std::size_t k = 0; k < view_.recent_count; ++k) {
    RecentTrain& t = view_.recent[k];
    if (t.units[0].address != loco.cab) continue;
    const bool forward = loco.forward != t.units[0].reversed;
    if (!t.known || t.speed != loco.speed || t.forward != forward || t.emergency_stop != loco.emergency_stop) {
      t.known = true;
      t.speed = loco.speed;
      t.forward = forward;
      t.emergency_stop = loco.emergency_stop;
      touch();
    }
  }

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

void Throttle::set_station(std::uint16_t major, std::uint16_t minor, std::uint16_t patch,
                           dccex::StringView text) noexcept {
  char next[kPromptSize];
  std::size_t pos = 0;
  next[0] = '\0';
  for (std::size_t k = 0; k < text.size(); ++k) append(next, sizeof next, pos, text[k]);
  // The description carries the version, so it alone says whether anything changed.
  if (same_text(next, view_.station)) return;
  std::uint16_t* v = view_.station_version;
  v[0] = major;
  v[1] = minor;
  v[2] = patch;
  for (std::size_t k = 0; k <= pos; ++k) view_.station[k] = next[k];
  touch();
}

void Throttle::set_connected(bool connected) noexcept {
  framer_.reset();
  if (!connected) set_station(0, 0, 0, dccex::StringView());
  if (!connected && prog_op_ != ProgOp::None) end_prog("connection lost");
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
  if (prog_op_ != ProgOp::None && now_ - prog_started_ms_ >= kProgTimeoutMs) end_prog("no reply");
}

}  // namespace dnt
