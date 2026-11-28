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

}  // TEST_SUITE
