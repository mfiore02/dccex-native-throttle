#include "commands.hpp"

#include <cctype>
#include <cstdlib>
#include <sstream>
#include <utility>

namespace cli {
namespace {

Command error(std::string text) {
  Command c;
  c.kind = Command::Kind::Error;
  c.text = std::move(text);
  return c;
}

Command simple(Command::Kind kind) {
  Command c;
  c.kind = kind;
  return c;
}

std::vector<std::string> words(const std::string& line) {
  std::istringstream in(line);
  std::vector<std::string> out;
  std::string w;
  while (in >> w) {
    if (w[0] == '#') break;  // comment to end of line
    out.push_back(w);
  }
  return out;
}

// Everything after the first word, trimmed.
std::string rest_after_first_word(const std::string& line) {
  auto pos = line.find_first_not_of(" \t");
  pos = line.find_first_of(" \t", pos);
  if (pos == std::string::npos) return {};
  pos = line.find_first_not_of(" \t", pos);
  if (pos == std::string::npos) return {};
  auto end = line.find_last_not_of(" \t\r\n");
  return line.substr(pos, end - pos + 1);
}

bool parse_int(const std::string& s, long& out) {
  if (s.empty()) return false;
  char* end = nullptr;
  out = std::strtol(s.c_str(), &end, 10);
  return end != nullptr && *end == '\0';
}

bool parse_cab(const std::string& s, dnt::Cab& cab) {
  if (s == "a") cab = dnt::Cab::A;
  else if (s == "b") cab = dnt::Cab::B;
  else return false;
  return true;
}

bool parse_button(const std::string& s, dnt::Button& b) {
  if (s == "enc") b = dnt::Button::Encoder;
  else if (s == "horn") b = dnt::Button::Horn;
  else if (s == "bell") b = dnt::Button::Bell;
  else if (s == "fa") b = dnt::Button::FunctionA;
  else if (s == "fb") b = dnt::Button::FunctionB;
  else if (s == "estop") b = dnt::Button::EmergencyStop;
  else return false;
  return true;
}

bool is_keypad(char c) {
  return (c >= '0' && c <= '9') || c == '*' || c == '#' || (c >= 'A' && c <= 'D');
}

Command inputs(std::vector<dnt::Input> in) {
  Command c;
  c.kind = Command::Kind::Inputs;
  c.inputs = std::move(in);
  return c;
}

}  // namespace

Command parse_command(const std::string& line) {
  // `key` and `raw` keep '#', so they are checked before comments are cut.
  std::istringstream first_in(line);
  std::string first;
  first_in >> first;

  if (first == "key") {
    std::vector<dnt::Input> keys;
    for (char ch : rest_after_first_word(line)) {
      if (ch == ' ' || ch == '\t') continue;
      if (!is_keypad(ch)) return error(std::string("not a keypad key: ") + ch);
      keys.push_back(dnt::Input::keypad(ch));
    }
    if (keys.empty()) return error("key: which keys?");
    return inputs(std::move(keys));
  }
  if (first == "raw") {
    const std::string text = rest_after_first_word(line);
    if (text.empty()) return error("raw: what to send?");
    Command c;
    c.kind = Command::Kind::Raw;
    c.text = text;
    return c;
  }

  const auto w = words(line);
  if (w.empty()) return simple(Command::Kind::Empty);
  const std::string& cmd = w[0];

  if (cmd == "turn") {
    dnt::Cab cab;
    long n = 0;
    if (w.size() != 3 || !parse_cab(w[1], cab)) return error("usage: turn a|b <detents>");
    if (!parse_int(w[2], n) || n < -1000 || n > 1000) return error("turn: detents must be -1000 to 1000");
    return inputs({dnt::Input::turn(cab, static_cast<std::int16_t>(n))});
  }
  if (cmd == "dir") {
    dnt::Cab cab;
    if (w.size() != 3 || !parse_cab(w[1], cab)) return error("usage: dir a|b fwd|n|rev");
    const std::string& d = w[2];
    dnt::Direction dir;
    if (d == "fwd" || d == "f" || d == "forward") dir = dnt::Direction::Forward;
    else if (d == "n" || d == "neutral") dir = dnt::Direction::Neutral;
    else if (d == "rev" || d == "r" || d == "reverse") dir = dnt::Direction::Reverse;
    else return error("dir: use fwd, n or rev");
    return inputs({dnt::Input::set_direction(cab, dir)});
  }
  if (cmd == "press" || cmd == "release" || cmd == "tap") {
    dnt::Button button;
    if (w.size() < 2 || !parse_button(w[1], button)) {
      return error("usage: " + cmd + " enc|horn|bell|fa|fb a|b, or " + cmd + " estop");
    }
    dnt::Cab cab = dnt::Cab::A;
    if (button == dnt::Button::EmergencyStop) {
      if (w.size() != 2) return error("estop applies to the whole layout: no cab");
    } else if (w.size() != 3 || !parse_cab(w[2], cab)) {
      return error(cmd + " " + w[1] + ": which cab, a or b?");
    }
    std::vector<dnt::Input> in;
    if (cmd != "release") in.push_back(dnt::Input::press(button, cab));
    if (cmd != "press") in.push_back(dnt::Input::release(button, cab));
    return inputs(std::move(in));
  }
  if (cmd == "connect") {
    long port = 0;
    if (w.size() != 3) return error("usage: connect <host> <port>");
    if (!parse_int(w[2], port) || port < 1 || port > 65535) return error("connect: port must be 1 to 65535");
    Command c;
    c.kind = Command::Kind::Connect;
    c.host = w[1];
    c.port = static_cast<std::uint16_t>(port);
    return c;
  }
  if (cmd == "disconnect" && w.size() == 1) return simple(Command::Kind::Disconnect);
  if (cmd == "view" && w.size() == 1) return simple(Command::Kind::View);
  if ((cmd == "quit" || cmd == "exit") && w.size() == 1) return simple(Command::Kind::Quit);
  if (cmd == "help" && w.size() == 1) return simple(Command::Kind::Help);
  if (cmd == "log") {
    if (w.size() != 2 || (w[1] != "on" && w[1] != "off")) return error("usage: log on|off");
    Command c;
    c.kind = Command::Kind::Log;
    c.on = w[1] == "on";
    return c;
  }
  if (cmd == "wait") {
    long ms = 0;
    if (w.size() != 2 || !parse_int(w[1], ms) || ms < 0) return error("usage: wait <milliseconds>");
    Command c;
    c.kind = Command::Kind::Wait;
    c.ms = static_cast<std::uint32_t>(ms);
    return c;
  }
  return error("unknown command: " + line + " (try help)");
}

const char* command_help() {
  return
      "turn a|b <detents>        turn a cab's speed encoder, e.g. turn a +3\n"
      "dir a|b fwd|n|rev         set a cab's direction lever\n"
      "press <button> a|b        press a button: enc, horn, bell, fa, fb\n"
      "release <button> a|b      release it\n"
      "tap <button> a|b          press and release\n"
      "press|release|tap estop   the layout emergency stop\n"
      "key <keys>                keypad keys, e.g. key A 4014 #\n"
      "connect <host> <port>     connect to JMRI or a command station\n"
      "disconnect                close the connection\n"
      "view                      print the full view\n"
      "raw <command>             send a native command as-is, e.g. raw <s>\n"
      "log on|off                show every message sent and received\n"
      "wait <ms>                 pause a script\n"
      "quit                      exit\n";
}

}  // namespace cli
