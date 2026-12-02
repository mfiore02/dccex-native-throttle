#pragma once

// Live keys: single keystrokes acting as the throttle's controls.

#include <string>
#include <vector>

#include "dnt/throttle.hpp"
#include "keys.hpp"

namespace cli {

// Keys whose holding matters, for HeldKeys when releases must be inferred.
constexpr const char* kLiveHeldKeys = "hbjkx!";

struct LiveResult {
  std::vector<dnt::Input> inputs;
  bool open_prompt = false;   // ':' pressed: switch to the typed-command prompt
  bool quit = false;          // Ctrl-C or Ctrl-D
  bool cab_changed = false;   // Tab switched the selected cab
};

// Maps key events to core inputs for the selected cab.
class LiveKeys {
public:
  LiveResult on_key(const KeyEvent& event);
  dnt::Cab selected() const { return selected_; }

private:
  dnt::Cab selected_ = dnt::Cab::A;
  // The cab each button was pressed on, so its release goes there even if
  // Tab has changed the selection meanwhile. Indexed by dnt::Button.
  dnt::Cab pressed_on_[6] = {};
};

// The one-line typed-command prompt opened by ':'.
class LineEditor {
public:
  enum class Outcome { Editing, Submitted, Cancelled };

  Outcome on_key(const KeyEvent& event);
  const std::string& text() const { return text_; }
  void clear() { text_.clear(); }

private:
  std::string text_;
};

}  // namespace cli
