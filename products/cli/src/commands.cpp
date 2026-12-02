#include "commands.hpp"

#include <cctype>
#include <cstdlib>
#include <sstream>
#include <string>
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
  if (cmd == "route") {
    long fn = 0;
    if (w.size() != 3 || (w[2] != "train" && w[2] != "lead")) return error("usage: route <function> train|lead");
    if (!parse_int(w[1], fn) || fn < 0 || fn > dnt::kMaxFunction) return error("route: function must be 0 to 28");
    Command c;
    c.kind = Command::Kind::Route;
    c.function = static_cast<std::uint8_t>(fn);
    c.route = w[2] == "train" ? dnt::Route::Train : dnt::Route::Lead;
    return c;
  }
  if (cmd == "button") {
    dnt::Button button;
    long fn = 0;
    if (w.size() != 4 || !parse_button(w[1], button) || button == dnt::Button::Encoder ||
        button == dnt::Button::EmergencyStop || (w[3] != "momentary" && w[3] != "latching")) {
      return error("usage: button horn|bell|fa|fb <function> momentary|latching");
    }
    if (!parse_int(w[2], fn) || fn < 0 || fn > dnt::kMaxFunction) return error("button: function must be 0 to 28");
    Command c;
    c.kind = Command::Kind::Button;
    c.button = button;
    c.function = static_cast<std::uint8_t>(fn);
    c.momentary = w[3] == "momentary";
    return c;
  }
  if (cmd == "settings" && w.size() == 1) return simple(Command::Kind::Settings);
  if (cmd == "recent" && w.size() == 1) return simple(Command::Kind::Recent);
  if (cmd == "screen" && w.size() == 1) return simple(Command::Kind::Screen);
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

bool apply_setting(const Command& command, dnt::Settings& settings) {
  if (command.kind == Command::Kind::Route) {
    settings.set_route(command.function, command.route);
    return true;
  }
  if (command.kind != Command::Kind::Button) return false;
  dnt::ButtonFunction* b = &settings.function_b;
  if (command.button == dnt::Button::Horn) b = &settings.horn;
  else if (command.button == dnt::Button::Bell) b = &settings.bell;
  else if (command.button == dnt::Button::FunctionA) b = &settings.function_a;
  b->function = command.function;
  b->momentary = command.momentary;
  return true;
}

std::string format_settings(const dnt::Settings& settings) {
  const auto button = [](const char* name, const dnt::ButtonFunction& b) {
    return std::string(name) + " F" + std::to_string(b.function) + (b.momentary ? " momentary" : " latching");
  };
  std::string s = button("horn", settings.horn) + " | " + button("bell", settings.bell) + " | " +
                  button("fa", settings.function_a) + " | " + button("fb", settings.function_b) + " | to train:";
  bool any = false;
  for (std::uint8_t f = 0; f <= dnt::kMaxFunction; ++f) {
    if (settings.route(f) == dnt::Route::Train) {
      s += " F" + std::to_string(f);
      any = true;
    }
  }
  if (!any) s += " none";
  return s;
}

std::string settings_file_text(const dnt::Settings& settings) {
  const auto button = [](const char* name, const dnt::ButtonFunction& b) {
    return std::string("button ") + name + ' ' + std::to_string(b.function) +
           (b.momentary ? " momentary\n" : " latching\n");
  };
  std::string s =
      "# dnt-cli settings: the same route and button commands you can type.\n"
      "# Rewritten whenever a setting changes.\n";
  s += button("horn", settings.horn) + button("bell", settings.bell) + button("fa", settings.function_a) +
       button("fb", settings.function_b);
  for (std::uint8_t f = 0; f <= dnt::kMaxFunction; ++f) {
    if (settings.route(f) == dnt::Route::Train) s += "route " + std::to_string(f) + " train\n";
  }
  return s;
}

bool load_settings(const std::string& text, dnt::Settings& settings, std::string& error) {
  dnt::Settings loaded;
  std::istringstream lines(text);
  std::string line;
  for (int number = 1; std::getline(lines, line); ++number) {
    const Command c = parse_command(line);
    if (c.kind == Command::Kind::Empty) continue;
    if (c.kind == Command::Kind::Error) {
      error = "line " + std::to_string(number) + ": " + c.text;
      return false;
    }
    if (!apply_setting(c, loaded)) {
      error = "line " + std::to_string(number) + ": only route and button commands belong in a settings file";
      return false;
    }
  }
  settings = loaded;
  error.clear();
  return true;
}

std::string default_settings_path(const char* xdg_config_home, const char* home) {
  if (xdg_config_home != nullptr && *xdg_config_home != '\0') {
    return std::string(xdg_config_home) + "/dnt-cli/settings";
  }
  if (home != nullptr && *home != '\0') return std::string(home) + "/.config/dnt-cli/settings";
  return std::string();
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
      "route <fn> train|lead     send a function to every unit of a consist, or the lead\n"
      "button <b> <fn> momentary|latching   assign horn, bell, fa or fb to a function\n"
      "settings                  print the button and routing settings\n"
      "recent                    print the recent trains list\n"
      "screen                    print the display as it looks now\n"
      "connect <host> <port>     connect to JMRI or a command station\n"
      "disconnect                close the connection\n"
      "view                      print the full view\n"
      "raw <command>             send a native command as-is, e.g. raw <s>\n"
      "log on|off                show every message sent and received\n"
      "wait <ms>                 pause a script\n"
      "quit                      exit\n";
}

}  // namespace cli
