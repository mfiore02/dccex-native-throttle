#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "keys.hpp"

using cli::HeldKeys;
using cli::Key;
using cli::KeyAction;
using cli::KeyDecoder;
using cli::KeyEvent;
using cli::KeyKind;
using Events = std::vector<KeyEvent>;

namespace {

Events decode(const std::string& bytes) {
  KeyDecoder d;
  Events out;
  d.feed(bytes.data(), bytes.size(), out);
  return out;
}

KeyEvent press(Key k) { return {k, KeyAction::Press}; }
KeyEvent repeat(Key k) { return {k, KeyAction::Repeat}; }
KeyEvent release(Key k) { return {k, KeyAction::Release}; }
Key ch(char c) { return Key::character(c); }

}  // namespace

namespace doctest {
template <>
struct StringMaker<KeyEvent> {
  static String convert(const KeyEvent& e) {
    std::string s = "{kind " + std::to_string(int(e.key.kind)) + " '" + std::string(1, e.key.ch) +
                    "'" + (e.key.ctrl ? " ctrl" : "") + " action " + std::to_string(int(e.action)) + "}";
    return String(s.c_str());
  }
};
}  // namespace doctest

TEST_SUITE("keys: kitty protocol") {

TEST_CASE("press, repeat and release of a letter") {
  CHECK(decode("\x1b[104u") == Events{press(ch('h'))});
  CHECK(decode("\x1b[104;1:2u") == Events{repeat(ch('h'))});
  CHECK(decode("\x1b[104;1:3u") == Events{release(ch('h'))});
}

TEST_CASE("the sequence captured from iTerm2 decodes") {
  CHECK(decode("\x1b[13;1:3u\x1b[104u\x1b[104;1:3u") ==
        Events{release(Key::special(KeyKind::Enter)), press(ch('h')), release(ch('h'))});
}

TEST_CASE("shifted keys use the reported shifted character") {
  CHECK(decode("\x1b[51:35;2u") == Events{press(ch('#'))});
  CHECK(decode("\x1b[97:65;2u") == Events{press(ch('A'))});
  CHECK(decode("\x1b[51:35;2:3u") == Events{release(ch('#'))});
}

TEST_CASE("without a reported shifted character, a US layout is assumed") {
  CHECK(decode("\x1b[51;2u") == Events{press(ch('#'))});
  CHECK(decode("\x1b[56;2u") == Events{press(ch('*'))});
  CHECK(decode("\x1b[49;2u") == Events{press(ch('!'))});
  CHECK(decode("\x1b[59;2u") == Events{press(ch(':'))});
  CHECK(decode("\x1b[44;2u") == Events{press(ch('<'))});
  CHECK(decode("\x1b[100;2u") == Events{press(ch('D'))});
}

TEST_CASE("control keys") {
  CHECK(decode("\x1b[99;5u") == Events{press(Key::character('c', true))});
  CHECK(decode("\x1b[100;5u") == Events{press(Key::character('d', true))});
}

TEST_CASE("lock-key modifiers are ignored") {
  CHECK(decode("\x1b[104;65u") == Events{press(ch('h'))});    // caps lock
  CHECK(decode("\x1b[104;129u") == Events{press(ch('h'))});   // num lock
}

TEST_CASE("special keys") {
  CHECK(decode("\x1b[9u") == Events{press(Key::special(KeyKind::Tab))});
  CHECK(decode("\x1b[13u") == Events{press(Key::special(KeyKind::Enter))});
  CHECK(decode("\x1b[127u") == Events{press(Key::special(KeyKind::Backspace))});
  CHECK(decode("\x1b[27u") == Events{press(Key::special(KeyKind::Escape))});
}

TEST_CASE("arrow keys with and without event types") {
  CHECK(decode("\x1b[A") == Events{press(Key::special(KeyKind::Up))});
  CHECK(decode("\x1b[B") == Events{press(Key::special(KeyKind::Down))});
  CHECK(decode("\x1b[1;1:2A") == Events{repeat(Key::special(KeyKind::Up))});
  CHECK(decode("\x1b[1;1:3B") == Events{release(Key::special(KeyKind::Down))});
  CHECK(decode("\x1b[C\x1b[D") ==
        Events{press(Key::special(KeyKind::Right)), press(Key::special(KeyKind::Left))});
}

TEST_CASE("modifier keys on their own and unknown keys are ignored") {
  CHECK(decode("\x1b[57441u").empty());    // left shift
  CHECK(decode("\x1b[57441;2:3u").empty());
  CHECK(decode("\x1b[3~").empty());        // delete
  CHECK(decode("\x1b[15~").empty());       // F5
}

TEST_CASE("an associated-text field does not confuse decoding") {
  CHECK(decode("\x1b[97;1;97u") == Events{press(ch('a'))});
}

TEST_CASE("the reply to the protocol query is recognized and not a key") {
  KeyDecoder d;
  Events out;
  const std::string reply = "\x1b[?15u";
  d.feed(reply.data(), reply.size(), out);
  CHECK(out.empty());
  CHECK(d.protocol_supported());
}

TEST_CASE("sequences split across reads are reassembled") {
  KeyDecoder d;
  Events out;
  d.feed("\x1b[10", 4, out);
  CHECK(out.empty());
  d.feed("4;1:3u", 6, out);
  CHECK(out == Events{release(ch('h'))});
}

}  // TEST_SUITE

TEST_SUITE("keys: legacy input") {

TEST_CASE("plain characters are presses") {
  CHECK(decode("h#A") == Events{press(ch('h')), press(ch('#')), press(ch('A'))});
}

TEST_CASE("legacy control bytes") {
  CHECK(decode("\t") == Events{press(Key::special(KeyKind::Tab))});
  CHECK(decode("\r") == Events{press(Key::special(KeyKind::Enter))});
  CHECK(decode("\n") == Events{press(Key::special(KeyKind::Enter))});
  CHECK(decode("\x7f") == Events{press(Key::special(KeyKind::Backspace))});
  CHECK(decode("\x03") == Events{press(Key::character('c', true))});
  CHECK(decode("\x04") == Events{press(Key::character('d', true))});
}

TEST_CASE("legacy arrow keys") {
  CHECK(decode("\x1b[A\x1b[B") ==
        Events{press(Key::special(KeyKind::Up)), press(Key::special(KeyKind::Down))});
  CHECK(decode("\x1bOA") == Events{press(Key::special(KeyKind::Up))});  // application mode
}

TEST_CASE("an escape followed by an ordinary key is the Escape key") {
  KeyDecoder d;
  Events out;
  d.feed("\x1b", 1, out);
  CHECK(out.empty());
  d.feed("x", 1, out);
  CHECK(out == Events{press(Key::special(KeyKind::Escape)), press(ch('x'))});
}

}  // TEST_SUITE

TEST_SUITE("keys: held key tracking") {

TEST_CASE("with the protocol, a press of a held key is a repeat") {
  HeldKeys held(false, "");
  Events out;
  held.on_event(press(ch('h')), 0, out);
  held.on_event(press(ch('h')), 30, out);
  held.on_event(release(ch('h')), 60, out);
  CHECK(out == Events{press(ch('h')), repeat(ch('h')), release(ch('h'))});
}

TEST_CASE("a shifted key released after Shift still releases") {
  // Press Shift+3 for '#', let go of Shift, then of 3: the release reports '3'.
  KeyDecoder decoder;
  Events raw;
  const std::string bytes = "\x1b[51:35;2u\x1b[51;1:3u";
  decoder.feed(bytes.data(), bytes.size(), raw);
  HeldKeys held(false, "");
  Events out;
  for (const auto& e : raw) held.on_event(e, 0, out);
  CHECK(out == Events{press(ch('#')), release(ch('#'))});

  // The next '#' is a fresh press, not a repeat of a key stuck down.
  out.clear();
  decoder.feed("\x1b[51:35;2u", 11, raw);
  held.on_event(raw.back(), 10, out);
  CHECK(out == Events{press(ch('#'))});
}

TEST_CASE("with the protocol, a release of a key never pressed is dropped") {
  HeldKeys held(false, "");
  Events out;
  held.on_event(release(Key::special(KeyKind::Enter)), 0, out);
  CHECK(out.empty());
}

TEST_CASE("with the protocol, a repeat of a key not held becomes a press") {
  HeldKeys held(false, "");
  Events out;
  held.on_event(repeat(ch('h')), 0, out);
  held.on_event(repeat(ch('h')), 30, out);
  CHECK(out == Events{press(ch('h')), repeat(ch('h'))});
}

TEST_CASE("with the protocol, releases are never invented") {
  HeldKeys held(false, "");
  Events out;
  held.on_event(press(ch('h')), 0, out);
  held.tick(10000, out);
  CHECK(out == Events{press(ch('h'))});
}

TEST_CASE("without the protocol, a held key is released after the first-repeat delay") {
  HeldKeys held(true, "h");
  Events out;
  held.on_event(press(ch('h')), 0, out);
  held.tick(HeldKeys::kFirstRepeatMs - 1, out);
  CHECK(out == Events{press(ch('h'))});
  held.tick(HeldKeys::kFirstRepeatMs, out);
  CHECK(out == Events{press(ch('h')), release(ch('h'))});
}

TEST_CASE("without the protocol, auto-repeat keeps a key held until it stops") {
  HeldKeys held(true, "h");
  Events out;
  held.on_event(press(ch('h')), 0, out);
  held.on_event(press(ch('h')), 400, out);
  held.on_event(press(ch('h')), 430, out);
  held.tick(430 + HeldKeys::kRepeatGapMs - 1, out);
  CHECK(out == Events{press(ch('h')), repeat(ch('h')), repeat(ch('h'))});
  held.tick(430 + HeldKeys::kRepeatGapMs, out);
  REQUIRE(out.size() == 4);
  CHECK(out.back() == release(ch('h')));
}

TEST_CASE("without the protocol, other keys are always plain presses") {
  HeldKeys held(true, "h");
  Events out;
  held.on_event(press(ch('4')), 0, out);
  held.on_event(press(ch('4')), 10, out);
  held.tick(10000, out);
  CHECK(out == Events{press(ch('4')), press(ch('4'))});
}

}  // TEST_SUITE
