#pragma once

// Terminal keyboard input: decoding escape sequences into key events, and
// tracking which keys are held.

#include <cstdint>
#include <string>
#include <vector>

namespace cli {

enum class KeyKind : std::uint8_t { Char, Up, Down, Left, Right, Tab, Enter, Backspace, Escape };

struct Key {
  KeyKind kind = KeyKind::Char;
  char ch = '\0';      // for Char: the character typed, shift already applied
  bool ctrl = false;
  // The physical key, unshifted ('3' for '#'), when known. A key can be
  // released after Shift, so its release reports the unshifted character;
  // held keys are matched on this.
  char base = '\0';

  static Key character(char c, bool ctrl = false) { return {KeyKind::Char, c, ctrl, '\0'}; }
  static Key special(KeyKind k) { return {k, '\0', false, '\0'}; }

  // Identity of the physical key, for matching a release to its press.
  bool same_physical_key(const Key& o) const {
    return kind == o.kind && (base != '\0' ? base : ch) == (o.base != '\0' ? o.base : o.ch);
  }
  // Equality ignores `base`: two events are the same key if they mean the same thing.
  bool operator==(const Key& o) const { return kind == o.kind && ch == o.ch && ctrl == o.ctrl; }
  bool operator!=(const Key& o) const { return !(*this == o); }
};

enum class KeyAction : std::uint8_t { Press, Repeat, Release };

struct KeyEvent {
  Key key;
  KeyAction action = KeyAction::Press;
  bool operator==(const KeyEvent& o) const { return key == o.key && action == o.action; }
};

// Escape sequences sent to the terminal.
namespace sequences {
// Ask the terminal whether it supports the kitty keyboard protocol.
constexpr const char* kQueryProtocol = "\x1b[?u";
// Enable it: disambiguate (1), report press/repeat/release (2), report the
// shifted key (4), report all keys as escape codes (8).
constexpr const char* kEnableProtocol = "\x1b[>15u";
constexpr const char* kDisableProtocol = "\x1b[<u";
}  // namespace sequences

// Decodes raw terminal bytes into key events. Understands kitty keyboard
// protocol sequences and plain legacy input; sequences may be split across
// feed() calls.
class KeyDecoder {
public:
  void feed(const char* data, std::size_t len, std::vector<KeyEvent>& out);

  // True once the terminal has answered the protocol query.
  bool protocol_supported() const { return protocol_supported_; }

private:
  std::string pending_;
  bool protocol_supported_ = false;
};

// Normalizes key events into press, repeat and release.
//
// With the kitty protocol (infer_releases = false), a press for a key already
// down becomes a repeat, and a release for a key not down is dropped.
//
// Without it (infer_releases = true), terminals report only keystrokes. For
// the keys in `held_keys`, the first keystroke is a press, later ones within
// the timeout are repeats, and a release is generated once they stop: after
// 600 ms if the key never repeated (the terminal's initial repeat delay),
// 150 ms after the last repeat otherwise. Other keys pass through as presses.
class HeldKeys {
public:
  HeldKeys(bool infer_releases, std::string held_keys);

  void on_event(const KeyEvent& event, std::uint32_t now_ms, std::vector<KeyEvent>& out);
  void tick(std::uint32_t now_ms, std::vector<KeyEvent>& out);

  static constexpr std::uint32_t kFirstRepeatMs = 600;
  static constexpr std::uint32_t kRepeatGapMs = 150;

private:
  struct Held {
    Key key;
    std::uint32_t last_ms;
    bool repeated;
  };

  bool infer_releases_;
  std::string held_keys_;
  std::vector<Held> held_;
};

}  // namespace cli
