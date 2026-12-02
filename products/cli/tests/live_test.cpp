#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "live.hpp"

using cli::Key;
using cli::KeyAction;
using cli::KeyEvent;
using cli::KeyKind;
using cli::LineEditor;
using cli::LiveKeys;
using dnt::Button;
using dnt::Cab;
using dnt::Direction;
using dnt::Input;

namespace {

KeyEvent press(Key k) { return {k, KeyAction::Press}; }
KeyEvent repeat(Key k) { return {k, KeyAction::Repeat}; }
KeyEvent release(Key k) { return {k, KeyAction::Release}; }
Key ch(char c) { return Key::character(c); }
Key up() { return Key::special(KeyKind::Up); }
Key down() { return Key::special(KeyKind::Down); }
Key tab() { return Key::special(KeyKind::Tab); }

bool same(const Input& a, const Input& b) {
  if (a.type != b.type) return false;
  switch (a.type) {
    case Input::Type::Turn: return a.cab == b.cab && a.detents == b.detents;
    case Input::Type::Direction: return a.cab == b.cab && a.direction == b.direction;
    case Input::Type::Press:
    case Input::Type::Release:
      return a.button == b.button && (a.button == Button::EmergencyStop || a.cab == b.cab);
    case Input::Type::Key: return a.key == b.key;
  }
  return false;
}

// The inputs produced by one key event, which must be exactly `expected`.
void expect_inputs(LiveKeys& live, const KeyEvent& e, std::vector<Input> expected) {
  const auto r = live.on_key(e);
  REQUIRE(r.inputs.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) CHECK(same(r.inputs[i], expected[i]));
}

}  // namespace

TEST_SUITE("live keys") {

TEST_CASE("up and down turn the selected cab's encoder, including on repeat") {
  LiveKeys live;
  expect_inputs(live, press(up()), {Input::turn(Cab::A, 1)});
  expect_inputs(live, repeat(up()), {Input::turn(Cab::A, 1)});
  expect_inputs(live, release(up()), {});
  expect_inputs(live, press(down()), {Input::turn(Cab::A, -1)});
}

TEST_CASE("tab switches the selected cab") {
  LiveKeys live;
  const auto r = live.on_key(press(tab()));
  CHECK(r.cab_changed);
  CHECK(live.selected() == Cab::B);
  expect_inputs(live, press(up()), {Input::turn(Cab::B, 1)});
  live.on_key(press(tab()));
  CHECK(live.selected() == Cab::A);
}

TEST_CASE("f, n and r set the direction lever") {
  LiveKeys live;
  expect_inputs(live, press(ch('f')), {Input::set_direction(Cab::A, Direction::Forward)});
  expect_inputs(live, press(ch('n')), {Input::set_direction(Cab::A, Direction::Neutral)});
  expect_inputs(live, press(ch('r')), {Input::set_direction(Cab::A, Direction::Reverse)});
}

TEST_CASE("button keys press and release the selected cab's buttons") {
  struct Case { char key; Button button; };
  const Case cases[] = {
      {'h', Button::Horn}, {'b', Button::Bell}, {'j', Button::FunctionA},
      {'k', Button::FunctionB}, {'x', Button::Encoder},
  };
  for (const auto& c : cases) {
    CAPTURE(c.key);
    LiveKeys live;
    live.on_key(press(tab()));  // cab B
    expect_inputs(live, press(ch(c.key)), {Input::press(c.button, Cab::B)});
    expect_inputs(live, repeat(ch(c.key)), {});
    expect_inputs(live, release(ch(c.key)), {Input::release(c.button, Cab::B)});
  }
}

TEST_CASE("a button is released on the cab it was pressed on, even after Tab") {
  LiveKeys live;
  expect_inputs(live, press(ch('h')), {Input::press(Button::Horn, Cab::A)});
  live.on_key(press(tab()));  // cab B selected while the horn is held
  expect_inputs(live, release(ch('h')), {Input::release(Button::Horn, Cab::A)});
  expect_inputs(live, press(ch('h')), {Input::press(Button::Horn, Cab::B)});
  live.on_key(press(tab()));
  expect_inputs(live, release(ch('h')), {Input::release(Button::Horn, Cab::B)});
}

TEST_CASE("! is the layout emergency stop") {
  LiveKeys live;
  expect_inputs(live, press(ch('!')), {Input::press(Button::EmergencyStop)});
  expect_inputs(live, release(ch('!')), {Input::release(Button::EmergencyStop)});
}

TEST_CASE("keypad characters go to the keypad on press only") {
  LiveKeys live;
  for (char k : std::string("0123456789*#ABCD")) {
    CAPTURE(k);
    expect_inputs(live, press(ch(k)), {Input::keypad(k)});
    expect_inputs(live, repeat(ch(k)), {});
    expect_inputs(live, release(ch(k)), {});
  }
}

TEST_CASE(": opens the command prompt") {
  LiveKeys live;
  const auto r = live.on_key(press(ch(':')));
  CHECK(r.open_prompt);
  CHECK(r.inputs.empty());
}

TEST_CASE("control-C and control-D quit") {
  LiveKeys live;
  CHECK(live.on_key(press(Key::character('c', true))).quit);
  CHECK(live.on_key(press(Key::character('d', true))).quit);
}

TEST_CASE("other keys do nothing") {
  LiveKeys live;
  const auto r = live.on_key(press(ch('z')));
  CHECK(r.inputs.empty());
  CHECK_FALSE(r.quit);
  CHECK_FALSE(r.open_prompt);
}

}  // TEST_SUITE

TEST_SUITE("line editor") {

TEST_CASE("typing builds the line; repeats type too, releases do not") {
  LineEditor ed;
  ed.on_key(press(ch('v')));
  ed.on_key(repeat(ch('v')));
  ed.on_key(release(ch('v')));
  CHECK(ed.text() == "vv");
}

TEST_CASE("backspace deletes, enter submits, escape cancels") {
  LineEditor ed;
  ed.on_key(press(ch('v')));
  ed.on_key(press(ch('x')));
  CHECK(ed.on_key(press(Key::special(KeyKind::Backspace))) == LineEditor::Outcome::Editing);
  CHECK(ed.text() == "v");
  CHECK(ed.on_key(press(Key::special(KeyKind::Enter))) == LineEditor::Outcome::Submitted);
  CHECK(ed.text() == "v");

  LineEditor ed2;
  ed2.on_key(press(ch('v')));
  CHECK(ed2.on_key(press(Key::special(KeyKind::Escape))) == LineEditor::Outcome::Cancelled);
  CHECK(ed2.on_key(press(Key::character('c', true))) == LineEditor::Outcome::Cancelled);
}

TEST_CASE("backspace on an empty line does nothing") {
  LineEditor ed;
  CHECK(ed.on_key(press(Key::special(KeyKind::Backspace))) == LineEditor::Outcome::Editing);
  CHECK(ed.text().empty());
}

}  // TEST_SUITE
