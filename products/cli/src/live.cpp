#include "live.hpp"

namespace cli {
namespace {

bool is_keypad(char c) {
  return (c >= '0' && c <= '9') || c == '*' || c == '#' || (c >= 'A' && c <= 'D');
}

bool button_for(char c, dnt::Button& button) {
  switch (c) {
    case 'h': button = dnt::Button::Horn; return true;
    case 'b': button = dnt::Button::Bell; return true;
    case 'j': button = dnt::Button::FunctionA; return true;
    case 'k': button = dnt::Button::FunctionB; return true;
    case 'x': button = dnt::Button::Encoder; return true;
    default: return false;
  }
}

}  // namespace

LiveResult LiveKeys::on_key(const KeyEvent& event) {
  LiveResult r;
  const Key& key = event.key;
  const bool press = event.action == KeyAction::Press;
  const bool release = event.action == KeyAction::Release;

  switch (key.kind) {
    case KeyKind::Up:
    case KeyKind::Down:
      if (!release) r.inputs.push_back(dnt::Input::turn(selected_, key.kind == KeyKind::Up ? 1 : -1));
      return r;
    case KeyKind::Tab:
      if (press) {
        selected_ = selected_ == dnt::Cab::A ? dnt::Cab::B : dnt::Cab::A;
        r.cab_changed = true;
      }
      return r;
    case KeyKind::Char:
      break;
    default:
      return r;
  }

  if (key.ctrl) {
    if (press && (key.ch == 'c' || key.ch == 'd')) r.quit = true;
    return r;
  }

  const char c = key.ch;
  dnt::Button button;
  if (button_for(c, button)) {
    dnt::Cab& cab = pressed_on_[static_cast<int>(button)];
    if (press) {
      cab = selected_;
      r.inputs.push_back(dnt::Input::press(button, cab));
    }
    if (release) r.inputs.push_back(dnt::Input::release(button, cab));
  } else if (c == '!') {
    if (press) r.inputs.push_back(dnt::Input::press(dnt::Button::EmergencyStop));
    if (release) r.inputs.push_back(dnt::Input::release(dnt::Button::EmergencyStop));
  } else if (press && (c == 'f' || c == 'n' || c == 'r')) {
    const auto d = c == 'f' ? dnt::Direction::Forward
                 : c == 'n' ? dnt::Direction::Neutral
                            : dnt::Direction::Reverse;
    r.inputs.push_back(dnt::Input::set_direction(selected_, d));
  } else if (press && c == ':') {
    r.open_prompt = true;
  } else if (press && is_keypad(c)) {
    r.inputs.push_back(dnt::Input::keypad(c));
  }
  return r;
}

LineEditor::Outcome LineEditor::on_key(const KeyEvent& event) {
  if (event.action == KeyAction::Release) return Outcome::Editing;
  const Key& key = event.key;
  switch (key.kind) {
    case KeyKind::Enter: return Outcome::Submitted;
    case KeyKind::Escape: return Outcome::Cancelled;
    case KeyKind::Backspace:
      if (!text_.empty()) text_.pop_back();
      return Outcome::Editing;
    case KeyKind::Char:
      if (key.ctrl) return key.ch == 'c' || key.ch == 'd' ? Outcome::Cancelled : Outcome::Editing;
      text_ += key.ch;
      return Outcome::Editing;
    default:
      return Outcome::Editing;
  }
}

}  // namespace cli
