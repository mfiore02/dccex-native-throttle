#pragma once

// Typed commands: what scripts and the ':' prompt use.

#include <cstdint>
#include <string>
#include <vector>

#include "dnt/throttle.hpp"

namespace cli {

struct Command {
  enum class Kind {
    Empty,       // blank line or comment
    Inputs,      // throttle controls: `inputs`
    Connect,     // `host`, `port`
    Disconnect,
    View,
    Raw,         // `text`: a native command to send as-is
    Log,         // `on`
    Wait,        // `ms`
    Quit,
    Help,
    Route,       // `function`, `route`
    Button,      // `button`, `function`, `momentary`
    Settings,
    Recent,
    Error,       // `text`: what was wrong
  };

  Kind kind = Kind::Empty;
  std::vector<dnt::Input> inputs;
  std::string host;
  std::uint16_t port = 0;
  std::string text;
  bool on = false;
  std::uint32_t ms = 0;
  std::uint8_t function = 0;
  dnt::Route route = dnt::Route::Lead;
  dnt::Button button = dnt::Button::Horn;
  bool momentary = false;
};

// Parses one line. Everything after '#' that starts a word is a comment,
// except in `key` and `raw`, where '#' is meaningful.
Command parse_command(const std::string& line);

// Applies a Route or Button command to `settings`. Returns false, changing
// nothing, for any other command.
bool apply_setting(const Command& command, dnt::Settings& settings);

// The settings on one line, for `settings` and after a change.
std::string format_settings(const dnt::Settings& settings);

// One line per command, for `help`.
const char* command_help();

}  // namespace cli
