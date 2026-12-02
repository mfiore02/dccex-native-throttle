#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "commands.hpp"

using cli::Command;
using cli::parse_command;
using dnt::Button;
using dnt::Cab;
using dnt::Direction;
using dnt::Input;
using Kind = Command::Kind;
using dnt::Route;
using dnt::Settings;

namespace {

void check_error(const std::string& line) {
  CAPTURE(line);
  const auto c = parse_command(line);
  CHECK(c.kind == Kind::Error);
  CHECK_FALSE(c.text.empty());
}

}  // namespace

TEST_SUITE("commands") {

TEST_CASE("turn") {
  auto c = parse_command("turn a +3");
  REQUIRE(c.kind == Kind::Inputs);
  REQUIRE(c.inputs.size() == 1);
  CHECK(c.inputs[0].type == Input::Type::Turn);
  CHECK(c.inputs[0].cab == Cab::A);
  CHECK(c.inputs[0].detents == 3);

  c = parse_command("turn b -1");
  REQUIRE(c.kind == Kind::Inputs);
  CHECK(c.inputs[0].cab == Cab::B);
  CHECK(c.inputs[0].detents == -1);

  c = parse_command("turn a 2");
  REQUIRE(c.kind == Kind::Inputs);
  CHECK(c.inputs[0].detents == 2);

  check_error("turn c 1");
  check_error("turn a x");
  check_error("turn a");
}

TEST_CASE("dir") {
  struct Case { const char* line; Direction d; };
  const Case cases[] = {
      {"dir a fwd", Direction::Forward}, {"dir a f", Direction::Forward},
      {"dir a forward", Direction::Forward}, {"dir b n", Direction::Neutral},
      {"dir b neutral", Direction::Neutral}, {"dir a rev", Direction::Reverse},
      {"dir a r", Direction::Reverse}, {"dir a reverse", Direction::Reverse},
  };
  for (const auto& k : cases) {
    CAPTURE(k.line);
    const auto c = parse_command(k.line);
    REQUIRE(c.kind == Kind::Inputs);
    CHECK(c.inputs[0].type == Input::Type::Direction);
    CHECK(c.inputs[0].direction == k.d);
  }
  check_error("dir a sideways");
}

TEST_CASE("press, release and tap") {
  auto c = parse_command("press horn a");
  REQUIRE(c.kind == Kind::Inputs);
  REQUIRE(c.inputs.size() == 1);
  CHECK(c.inputs[0].type == Input::Type::Press);
  CHECK(c.inputs[0].button == Button::Horn);
  CHECK(c.inputs[0].cab == Cab::A);

  c = parse_command("release fb b");
  REQUIRE(c.kind == Kind::Inputs);
  CHECK(c.inputs[0].type == Input::Type::Release);
  CHECK(c.inputs[0].button == Button::FunctionB);
  CHECK(c.inputs[0].cab == Cab::B);

  c = parse_command("tap bell a");
  REQUIRE(c.kind == Kind::Inputs);
  REQUIRE(c.inputs.size() == 2);
  CHECK(c.inputs[0].type == Input::Type::Press);
  CHECK(c.inputs[1].type == Input::Type::Release);
  CHECK(c.inputs[1].button == Button::Bell);

  c = parse_command("press enc b");
  REQUIRE(c.kind == Kind::Inputs);
  CHECK(c.inputs[0].button == Button::Encoder);
  c = parse_command("press fa a");
  REQUIRE(c.kind == Kind::Inputs);
  CHECK(c.inputs[0].button == Button::FunctionA);

  c = parse_command("press estop");
  REQUIRE(c.kind == Kind::Inputs);
  CHECK(c.inputs[0].button == Button::EmergencyStop);

  check_error("press horn");      // which cab?
  check_error("press whistle a");
  check_error("press estop a");   // the layout stop has no cab
}

TEST_CASE("key") {
  auto c = parse_command("key A 4014 #");
  REQUIRE(c.kind == Kind::Inputs);
  std::string keys;
  for (const auto& in : c.inputs) {
    CHECK(in.type == Input::Type::Key);
    keys += in.key;
  }
  CHECK(keys == "A4014#");

  c = parse_command("key A4014#");
  REQUIRE(c.kind == Kind::Inputs);
  CHECK(c.inputs.size() == 6);

  check_error("key A4z");
  check_error("key");
}

TEST_CASE("connection commands") {
  auto c = parse_command("connect 192.168.1.50 2560");
  REQUIRE(c.kind == Kind::Connect);
  CHECK(c.host == "192.168.1.50");
  CHECK(c.port == 2560);
  CHECK(parse_command("disconnect").kind == Kind::Disconnect);
  check_error("connect host");
  check_error("connect host 70000");
  check_error("connect host x");
}

TEST_CASE("helpers") {
  CHECK(parse_command("view").kind == Kind::View);
  CHECK(parse_command("quit").kind == Kind::Quit);
  CHECK(parse_command("exit").kind == Kind::Quit);
  CHECK(parse_command("help").kind == Kind::Help);

  auto c = parse_command("raw <s>");
  REQUIRE(c.kind == Kind::Raw);
  CHECK(c.text == "<s>");
  c = parse_command("raw <t 3 # odd>");
  REQUIRE(c.kind == Kind::Raw);
  CHECK(c.text == "<t 3 # odd>");
  check_error("raw");

  c = parse_command("log on");
  REQUIRE(c.kind == Kind::Log);
  CHECK(c.on);
  c = parse_command("log off");
  REQUIRE(c.kind == Kind::Log);
  CHECK_FALSE(c.on);
  check_error("log maybe");

  c = parse_command("wait 500");
  REQUIRE(c.kind == Kind::Wait);
  CHECK(c.ms == 500);
  check_error("wait soon");
}

TEST_CASE("blank lines and comments") {
  CHECK(parse_command("").kind == Kind::Empty);
  CHECK(parse_command("   ").kind == Kind::Empty);
  CHECK(parse_command("# a comment").kind == Kind::Empty);
  auto c = parse_command("wait 100   # let it settle");
  REQUIRE(c.kind == Kind::Wait);
  CHECK(c.ms == 100);
}

TEST_CASE("unknown commands are errors that say what was typed") {
  const auto c = parse_command("bogus 1");
  REQUIRE(c.kind == Kind::Error);
  CHECK(c.text.find("bogus") != std::string::npos);
}

TEST_CASE("help mentions every command") {
  const std::string help = cli::command_help();
  for (const char* word : {"turn", "dir", "press", "release", "tap", "key", "connect",
                           "disconnect", "view", "raw", "log", "wait", "quit"}) {
    CAPTURE(word);
    CHECK(help.find(word) != std::string::npos);
  }
}

TEST_CASE("route a function to the train or the lead") {
  auto c = parse_command("route 5 train");
  REQUIRE(c.kind == Kind::Route);
  CHECK(c.function == 5);
  CHECK(c.route == Route::Train);
  c = parse_command("route 28 lead");
  REQUIRE(c.kind == Kind::Route);
  CHECK(c.function == 28);
  CHECK(c.route == Route::Lead);
  check_error("route 29 train");
  check_error("route 5");
  check_error("route 5 both");
  check_error("route x train");
}

TEST_CASE("assign a button to a function") {
  auto c = parse_command("button horn 4 momentary");
  REQUIRE(c.kind == Kind::Button);
  CHECK(c.button == Button::Horn);
  CHECK(c.function == 4);
  CHECK(c.momentary);
  c = parse_command("button fb 0 latching");
  REQUIRE(c.kind == Kind::Button);
  CHECK(c.button == Button::FunctionB);
  CHECK_FALSE(c.momentary);
  check_error("button estop 1 latching");
  check_error("button enc 1 latching");
  check_error("button horn 29 momentary");
  check_error("button horn 2");
  check_error("button horn 2 sticky");
}

TEST_CASE("screen prints the display") {
  CHECK(parse_command("screen").kind == Kind::Screen);
  check_error("screen now");
}

TEST_CASE("recent prints the list") {
  CHECK(parse_command("recent").kind == Kind::Recent);
  check_error("recent 3");
}

TEST_CASE("settings prints them") {
  CHECK(parse_command("settings").kind == Kind::Settings);
  check_error("settings now");
}

TEST_CASE("route and button commands change settings") {
  Settings s;
  CHECK(cli::apply_setting(parse_command("route 5 train"), s));
  CHECK(s.route(5) == Route::Train);
  CHECK(cli::apply_setting(parse_command("button bell 7 momentary"), s));
  CHECK(s.bell.function == 7);
  CHECK(s.bell.momentary);
  CHECK(cli::apply_setting(parse_command("button horn 9 latching"), s));
  CHECK(cli::apply_setting(parse_command("button fa 10 latching"), s));
  CHECK(cli::apply_setting(parse_command("button fb 11 momentary"), s));
  CHECK(s.horn.function == 9);
  CHECK_FALSE(s.horn.momentary);
  CHECK(s.function_a.function == 10);
  CHECK(s.function_b.function == 11);
  CHECK(cli::apply_setting(parse_command("route 5 lead"), s));
  CHECK(s.route(5) == Route::Lead);
  CHECK_FALSE(cli::apply_setting(parse_command("view"), s));
}

TEST_CASE("settings are printed on one line") {
  Settings s;
  CHECK(cli::format_settings(s) == "horn F2 momentary | bell F1 latching | fa F0 latching | fb F3 latching | to train: none");
  s.set_route(5, Route::Train);
  s.set_route(28, Route::Train);
  s.bell.momentary = true;
  CHECK(cli::format_settings(s) == "horn F2 momentary | bell F1 momentary | fa F0 latching | fb F3 latching | to train: F5 F28");
}

TEST_CASE("settings files: the same commands, defaults first, then train routes") {
  Settings s;
  s.set_route(5, Route::Train);
  s.set_route(28, Route::Train);
  s.bell = {7, true};
  CHECK(cli::settings_file_text(s) ==
        "# dnt-cli settings: the same route and button commands you can type.\n"
        "# Rewritten whenever a setting changes.\n"
        "button horn 2 momentary\n"
        "button bell 7 momentary\n"
        "button fa 0 latching\n"
        "button fb 3 latching\n"
        "route 5 train\n"
        "route 28 train\n");
}

TEST_CASE("a settings file reads back to the same settings") {
  Settings s;
  s.set_route(0, Route::Train);
  s.horn = {9, false};
  s.function_b = {28, true};
  Settings loaded;
  std::string error;
  REQUIRE(cli::load_settings(cli::settings_file_text(s), loaded, error));
  CHECK(error.empty());
  CHECK(loaded.horn.function == 9);
  CHECK_FALSE(loaded.horn.momentary);
  CHECK(loaded.function_b.function == 28);
  CHECK(loaded.function_b.momentary);
  CHECK(loaded.train_functions == s.train_functions);
}

TEST_CASE("a settings file may be partial, with blank lines and comments") {
  Settings loaded;
  loaded.set_route(3, Route::Train);  // replaced: loading starts from the defaults
  std::string error;
  REQUIRE(cli::load_settings("\n# mine\nroute 8 train   # sound mute\n\n", loaded, error));
  CHECK(loaded.route(8) == Route::Train);
  CHECK(loaded.route(3) == Route::Lead);
  CHECK(loaded.horn.function == 2);
}

TEST_CASE("a bad line rejects the whole file and says which line") {
  Settings loaded;
  loaded.set_route(3, Route::Train);
  std::string error;
  CHECK_FALSE(cli::load_settings("route 8 train\nroute 99 train\n", loaded, error));
  CHECK(error == "line 2: route: function must be 0 to 28");
  CHECK(loaded.route(3) == Route::Train);  // unchanged
  CHECK(loaded.route(8) == Route::Lead);
  CHECK_FALSE(cli::load_settings("route 8 train\nturn a +3", loaded, error));
  CHECK(error == "line 2: only route and button commands belong in a settings file");
}

TEST_CASE("where settings are kept by default") {
  CHECK(cli::default_settings_path("/x/config", "/home/m") == "/x/config/dnt-cli/settings");
  CHECK(cli::default_settings_path(nullptr, "/home/m") == "/home/m/.config/dnt-cli/settings");
  CHECK(cli::default_settings_path("", "/home/m") == "/home/m/.config/dnt-cli/settings");
  CHECK(cli::default_settings_path(nullptr, nullptr).empty());
  CHECK(cli::default_settings_path("", "").empty());
}

}  // TEST_SUITE
