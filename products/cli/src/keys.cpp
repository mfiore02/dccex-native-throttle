#include "keys.hpp"

#include <cstdlib>
#include <utility>

namespace cli {
namespace {

constexpr char kEsc = '\x1b';

// Shifted characters on a US keyboard, for terminals that report the
// unshifted key with a Shift modifier but not the shifted character.
char us_shift(char c) {
  if (c >= 'a' && c <= 'z') return static_cast<char>(c - 'a' + 'A');
  static const char pairs[] = "1!2@3#4$5%6^7&8*9(0)-_=+[{]}\\|;:'\",<.>/?`~";
  for (const char* p = pairs; p[0] != '\0'; p += 2) {
    if (p[0] == c) return p[1];
  }
  return c;
}

// Splits s on sep.
std::vector<std::string> split(const std::string& s, char sep) {
  std::vector<std::string> parts;
  std::string::size_type start = 0;
  for (;;) {
    const auto pos = s.find(sep, start);
    parts.push_back(s.substr(start, pos == std::string::npos ? std::string::npos : pos - start));
    if (pos == std::string::npos) return parts;
    start = pos + 1;
  }
}

int number(const std::string& s, int fallback) {
  if (s.empty()) return fallback;
  return std::atoi(s.c_str());
}

KeyAction action_from(int event) {
  switch (event) {
    case 2: return KeyAction::Repeat;
    case 3: return KeyAction::Release;
    default: return KeyAction::Press;
  }
}

// Parses the "modifiers[:event]" field of a kitty sequence.
void modifiers(const std::vector<std::string>& fields, bool& shift, bool& ctrl, KeyAction& action) {
  int mods = 1;
  int event = 1;
  if (fields.size() > 1) {
    const auto sub = split(fields[1], ':');
    mods = number(sub[0], 1);
    if (sub.size() > 1) event = number(sub[1], 1);
  }
  const int bits = (mods > 0 ? mods - 1 : 0) & ~(64 | 128);  // ignore caps lock, num lock
  shift = (bits & 1) != 0;
  ctrl = (bits & 4) != 0;
  action = action_from(event);
}

// Handles one CSI sequence: params between "ESC [" and the final byte.
void csi(const std::string& params, char final, bool& protocol_supported, std::vector<KeyEvent>& out) {
  if (final == 'u' && !params.empty() && params[0] == '?') {
    protocol_supported = true;  // reply to the protocol query
    return;
  }

  const auto fields = split(params, ';');
  bool shift = false;
  bool ctrl = false;
  KeyAction action = KeyAction::Press;
  modifiers(fields, shift, ctrl, action);

  if (final == 'A' || final == 'B' || final == 'C' || final == 'D') {
    const KeyKind kind = final == 'A' ? KeyKind::Up
                       : final == 'B' ? KeyKind::Down
                       : final == 'C' ? KeyKind::Right
                                      : KeyKind::Left;
    out.push_back({Key::special(kind), action});
    return;
  }
  if (final != 'u') return;  // function keys, navigation keys: unused

  const auto codes = split(fields[0], ':');
  const int code = number(codes[0], -1);
  const int shifted = codes.size() > 1 ? number(codes[1], -1) : -1;

  Key key;
  switch (code) {
    case 9: key = Key::special(KeyKind::Tab); break;
    case 13: key = Key::special(KeyKind::Enter); break;
    case 8:
    case 127: key = Key::special(KeyKind::Backspace); break;
    case 27: key = Key::special(KeyKind::Escape); break;
    default:
      if (code < 32 || code > 126) return;  // modifier keys and other non-text keys
      {
        const char base = static_cast<char>(code);
        char c = base;
        if (shift) c = (shifted >= 32 && shifted <= 126) ? static_cast<char>(shifted) : us_shift(base);
        key = Key::character(c, ctrl);
        key.base = base;
      }
  }
  out.push_back({key, action});
}

}  // namespace

void KeyDecoder::feed(const char* data, std::size_t len, std::vector<KeyEvent>& out) {
  pending_.append(data, len);
  std::size_t i = 0;
  while (i < pending_.size()) {
    const char c = pending_[i];

    if (c == kEsc) {
      if (i + 1 >= pending_.size()) break;  // wait for more
      const char next = pending_[i + 1];
      if (next == '[') {
        std::size_t j = i + 2;
        while (j < pending_.size() && !(pending_[j] >= 0x40 && pending_[j] <= 0x7e)) ++j;
        if (j >= pending_.size()) {
          if (pending_.size() - i > 64) {  // not a sequence we will ever finish
            i = pending_.size();
            break;
          }
          break;  // wait for more
        }
        csi(pending_.substr(i + 2, j - i - 2), pending_[j], protocol_supported_, out);
        i = j + 1;
        continue;
      }
      if (next == 'O') {  // SS3: arrow keys in application mode
        if (i + 2 >= pending_.size()) break;
        csi("", pending_[i + 2], protocol_supported_, out);
        i += 3;
        continue;
      }
      out.push_back({Key::special(KeyKind::Escape), KeyAction::Press});
      ++i;
      continue;
    }

    const auto b = static_cast<unsigned char>(c);
    if (c == '\t') {
      out.push_back({Key::special(KeyKind::Tab), KeyAction::Press});
    } else if (c == '\r' || c == '\n') {
      out.push_back({Key::special(KeyKind::Enter), KeyAction::Press});
    } else if (b == 0x7f || b == 0x08) {
      out.push_back({Key::special(KeyKind::Backspace), KeyAction::Press});
    } else if (b >= 1 && b <= 26) {
      out.push_back({Key::character(static_cast<char>('a' + b - 1), true), KeyAction::Press});
    } else if (b >= 32 && b <= 126) {
      out.push_back({Key::character(c), KeyAction::Press});
    }
    ++i;
  }
  pending_.erase(0, i);
}

HeldKeys::HeldKeys(bool infer_releases, std::string held_keys)
    : infer_releases_(infer_releases), held_keys_(std::move(held_keys)) {}

void HeldKeys::on_event(const KeyEvent& event, std::uint32_t now_ms, std::vector<KeyEvent>& out) {
  auto found = held_.end();
  for (auto it = held_.begin(); it != held_.end(); ++it) {
    if (it->key.same_physical_key(event.key)) found = it;
  }

  if (!infer_releases_) {
    if (event.action == KeyAction::Release) {
      if (found == held_.end()) return;  // never saw it go down
      out.push_back({found->key, KeyAction::Release});
      held_.erase(found);
      return;
    }
    if (found != held_.end()) {
      out.push_back({found->key, KeyAction::Repeat});
      return;
    }
    held_.push_back({event.key, now_ms, false});
    out.push_back({event.key, KeyAction::Press});
    return;
  }

  const bool tracked = event.key.kind == KeyKind::Char && !event.key.ctrl &&
                       held_keys_.find(event.key.ch) != std::string::npos;
  if (!tracked) {
    out.push_back(event);
    return;
  }
  if (found != held_.end()) {
    found->last_ms = now_ms;
    found->repeated = true;
    out.push_back({found->key, KeyAction::Repeat});
    return;
  }
  held_.push_back({event.key, now_ms, false});
  out.push_back({event.key, KeyAction::Press});
}

void HeldKeys::tick(std::uint32_t now_ms, std::vector<KeyEvent>& out) {
  if (!infer_releases_) return;
  for (auto it = held_.begin(); it != held_.end();) {
    const std::uint32_t limit = it->repeated ? kRepeatGapMs : kFirstRepeatMs;
    if (now_ms - it->last_ms >= limit) {
      out.push_back({it->key, KeyAction::Release});
      it = held_.erase(it);
    } else {
      ++it;
    }
  }
}

}  // namespace cli
