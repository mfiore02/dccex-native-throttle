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
    Screen,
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

// A settings file: the route and button commands that rebuild `settings`.
std::string settings_file_text(const dnt::Settings& settings);

// Reads a settings file over the defaults. On a bad line, returns false with
// `error` naming it, and leaves `settings` unchanged.
bool load_settings(const std::string& text, dnt::Settings& settings, std::string& error);

// $XDG_CONFIG_HOME/dnt-cli/settings, else $HOME/.config/dnt-cli/settings;
// empty if neither is set.
std::string default_settings_path(const char* xdg_config_home, const char* home);

// One line per command, for `help`.
const char* command_help();

}  // namespace cli
