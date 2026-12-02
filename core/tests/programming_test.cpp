// Programming on the main and on the programming track.

#include <doctest/doctest.h>

#include <string>

#include "rig.hpp"

TEST_SUITE("programming on the main") {

TEST_CASE("D 2, cab, CV, value and a confirming # writes the CV on the cab's loco") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D2");
  CHECK(rig.prompt() == "POM on cab: ");
  rig.keys("A");
  CHECK(rig.prompt() == "POM cab A CV: ");
  rig.keys("29");
  CHECK(rig.prompt() == "POM cab A CV: 29");
  rig.keys("#");
  CHECK(rig.prompt() == "POM cab A CV 29 value: ");
  rig.keys("6#");
  CHECK(rig.prompt() == "Write CV 29 = 6 to 3? #");
  CHECK(rig.take().empty());
  rig.keys("#");
  CHECK(rig.take() == Sent{"<w 3 29 6>\n"});
  CHECK(rig.prompt().empty());
  CHECK(rig.program() == "Sent CV 29 = 6 to 3");
  CHECK_FALSE(rig.busy());
}

TEST_CASE("on a consist, it goes to the lead") {
  Rig rig;
  rig.assign(Cab::B, 3, "<l 3 0 128 0>\n");
  rig.keys("D5B4015#2");
  rig.take();
  rig.keys("D2B3#0##");
  CHECK(rig.take() == Sent{"<w 3 3 0>\n"});
}

TEST_CASE("it works before the loco's state is known") {
  Rig rig;
  rig.keys("A3#");
  rig.take();
  rig.keys("D2A1#5##");
  CHECK(rig.take() == Sent{"<w 3 1 5>\n"});
}

TEST_CASE("a cab with no train is refused at the cab step") {
  Rig rig;
  rig.keys("D2A");
  CHECK(rig.prompt() == "POM on cab: no train on A");
  rig.keys("29#6##");
  CHECK(rig.take().empty());
}

TEST_CASE("CV 1 to 1024 and value 0 to 255; others are refused in the prompt") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D2A0#");
  CHECK(rig.prompt() == "POM cab A CV: 1 to 1024");
  rig.keys("1025#");
  CHECK(rig.prompt() == "POM cab A CV: 1 to 1024");
  rig.keys("1024#256#");
  CHECK(rig.prompt() == "POM cab A CV 1024 value: 0 to 255");
  rig.keys("255##");
  CHECK(rig.take() == Sent{"<w 3 1024 255>\n"});
  rig.keys("D2A1#0##");
  CHECK(rig.take() == Sent{"<w 3 1 0>\n"});
}

TEST_CASE("* abandons at the confirmation; other keys there are ignored") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D2A29#6#5");
  CHECK(rig.prompt() == "Write CV 29 = 6 to 3? #");
  rig.keys("*");
  CHECK(rig.prompt().empty());
  CHECK(rig.take().empty());
}

TEST_CASE("* deletes digits, then abandons, at the CV and value steps") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D2A29*");
  CHECK(rig.prompt() == "POM cab A CV: 2");
  rig.keys("*9#6*");
  CHECK(rig.prompt() == "POM cab A CV 9 value: ");
  rig.keys("*");
  CHECK(rig.prompt().empty());
}

TEST_CASE("while disconnected nothing is sent") {
  Rig rig(/*connected=*/false);
  rig.keys("A3#D2A29#6##");
  CHECK(rig.take().empty());
  CHECK(rig.program() == "Not connected");
}

}  // TEST_SUITE

TEST_SUITE("programming track") {

TEST_CASE("D 3 lists the operations") {
  Rig rig;
  rig.keys("D3");
  CHECK(rig.prompt() == "Prog: 1 read 2 write 3 addr 4 set");
  rig.keys("9");
  CHECK(rig.prompt() == "Prog: 1 read 2 write 3 addr 4 set");
  rig.keys("*");
  CHECK(rig.prompt().empty());
}

TEST_CASE("reading a CV") {
  Rig rig;
  rig.keys("D31");
  CHECK(rig.prompt() == "Read CV: ");
  rig.keys("29#");
  CHECK(rig.take() == Sent{"<R 29>\n"});
  CHECK(rig.prompt().empty());
  CHECK(rig.busy());
  CHECK(rig.program() == "Reading CV 29...");
  rig.reply("<v 29 6>\n");
  CHECK_FALSE(rig.busy());
  CHECK(rig.program() == "CV 29 = 6");
}

TEST_CASE("writing a CV") {
  Rig rig;
  rig.keys("D32");
  CHECK(rig.prompt() == "Write CV: ");
  rig.keys("29#");
  CHECK(rig.prompt() == "Write CV 29 value: ");
  rig.keys("38#");
  CHECK(rig.take() == Sent{"<W 29 38>\n"});
  CHECK(rig.program() == "Writing CV 29 = 38...");
  rig.reply("<r 29 38>\n");
  CHECK_FALSE(rig.busy());
  CHECK(rig.program() == "CV 29 = 38 written");
}

TEST_CASE("reading the address") {
  Rig rig;
  rig.keys("D33");
  CHECK(rig.take() == Sent{"<R>\n"});
  CHECK(rig.prompt().empty());
  CHECK(rig.program() == "Reading address...");
  rig.reply("<r 4014>\n");
  CHECK(rig.program() == "Address 4014");
  CHECK_FALSE(rig.busy());
}

TEST_CASE("writing the address") {
  Rig rig;
  rig.keys("D34");
  CHECK(rig.prompt() == "Write address: ");
  rig.keys("4014#");
  CHECK(rig.take() == Sent{"<W 4014>\n"});
  CHECK(rig.program() == "Writing address 4014...");
  rig.reply("<w 4014>\n");
  CHECK(rig.program() == "Address 4014 written");
  CHECK_FALSE(rig.busy());
}

TEST_CASE("ranges are checked in the prompt") {
  Rig rig;
  rig.keys("D310#");
  CHECK(rig.prompt() == "Read CV: 1 to 1024");
  rig.keys("*D321025#");
  CHECK(rig.prompt() == "Write CV: 1 to 1024");
  rig.keys("1#256#");
  CHECK(rig.prompt() == "Write CV 1 value: 0 to 255");
  rig.keys("*D3410240#");
  CHECK(rig.prompt() == "Write address: 1 to 10239");
  rig.keys("0#");
  CHECK(rig.prompt() == "Write address: 1 to 10239");
  CHECK(rig.take().empty());
}

TEST_CASE("the decoder not answering") {
  Rig rig;
  rig.keys("D3129#");
  rig.reply("<v 29 -1>\n");
  CHECK(rig.program() == "CV 29: no answer from loco");
  CHECK_FALSE(rig.busy());
  rig.keys("D3229#6#");
  rig.reply("<r 29 -1>\n");
  CHECK(rig.program() == "CV 29: no answer from loco");
  rig.keys("D33");
  rig.reply("<r -1>\n");
  CHECK(rig.program() == "Address: no answer from loco");
  rig.keys("D343#");
  rig.reply("<w -1>\n");
  CHECK(rig.program() == "Address: no answer from loco");
}

TEST_CASE("a long address the decoder cannot hold") {
  Rig rig;
  rig.keys("D344014#");
  rig.reply("<r LONG 4014 UNSUPPORTED>\n");
  CHECK(rig.program() == "Address: long not supported");
  CHECK_FALSE(rig.busy());
}

TEST_CASE("replies for another CV or another operation are ignored") {
  Rig rig;
  rig.keys("D3129#");
  rig.reply("<v 30 1>\n<r 29 6>\n<r 3>\n<w 3>\n");
  CHECK(rig.busy());
  CHECK(rig.program() == "Reading CV 29...");
  rig.reply("<v 29 6>\n");
  CHECK(rig.program() == "CV 29 = 6");
}

TEST_CASE("replies after the result are ignored") {
  Rig rig;
  rig.keys("D3129#");
  rig.reply("<v 29 6>\n<v 29 7>\n<X>\n");
  CHECK(rig.program() == "CV 29 = 6");
  rig.advance(20000);
  CHECK(rig.program() == "CV 29 = 6");
}

TEST_CASE("replies with nothing under way are ignored") {
  Rig rig;
  rig.reply("<v 29 6>\n<X>\n");
  CHECK(rig.program().empty());
  CHECK_FALSE(rig.busy());
}

TEST_CASE("the station refusing") {
  Rig rig;
  rig.keys("D3129#");
  rig.reply("<X>\n");
  CHECK(rig.program() == "CV 29: refused by station");
  CHECK_FALSE(rig.busy());
  rig.keys("D33");
  rig.reply("<X>\n");
  CHECK(rig.program() == "Address: refused by station");
}

TEST_CASE("no reply in 15 seconds") {
  Rig rig;
  rig.advance(5000);
  rig.keys("D3129#");
  rig.advance(14999);
  CHECK(rig.busy());
  rig.advance(1);
  CHECK_FALSE(rig.busy());
  CHECK(rig.program() == "CV 29: no reply");
}

TEST_CASE("the connection dropping") {
  Rig rig;
  rig.keys("D34");
  rig.keys("3#");
  rig.throttle.set_connected(false);
  CHECK_FALSE(rig.busy());
  CHECK(rig.program() == "Address: connection lost");
}

TEST_CASE("connecting and disconnecting with nothing under way leave the line empty") {
  Rig rig;
  rig.throttle.set_connected(false);
  rig.throttle.set_connected(true);
  CHECK(rig.program().empty());
}

TEST_CASE("a key with nothing to clear does not change the revision") {
  Rig rig;
  const auto before = rig.throttle.view().revision;
  rig.keys("5");
  CHECK(rig.throttle.view().revision == before);
}

TEST_CASE("one operation at a time") {
  Rig rig;
  rig.keys("D3129#");
  rig.take();
  rig.keys("D3");
  CHECK(rig.prompt().empty());
  CHECK(rig.program() == "Programming track busy");
  CHECK(rig.busy());
  CHECK(rig.take().empty());
  rig.reply("<v 29 6>\n");
  CHECK(rig.program() == "CV 29 = 6");
}

TEST_CASE("programming on the main is allowed while the track is busy") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.keys("D3129#");
  rig.take();
  rig.keys("D2A1#5##");
  CHECK(rig.take() == Sent{"<w 3 1 5>\n"});
  CHECK(rig.busy());
}

TEST_CASE("driving goes on while busy, and the busy line stays") {
  Rig rig;
  rig.assign(Cab::A, 3, "<l 3 0 128 0>\n");
  rig.lever(Cab::A, Direction::Forward);
  rig.keys("D3129#");
  rig.take();
  rig.turn(Cab::A, 2);
  CHECK(rig.take() == Sent{"<t 3 2 1>\n"});
  rig.keys("B");
  CHECK(rig.program() == "Reading CV 29...");
}

TEST_CASE("a result stays until the next keypad key, which still does its job") {
  Rig rig;
  rig.keys("D3129#");
  rig.reply("<v 29 6>\n");
  rig.turn(Cab::A, 1);
  CHECK(rig.program() == "CV 29 = 6");
  rig.keys("A");
  CHECK(rig.program().empty());
  CHECK(rig.prompt() == "Cab A address: ");
}

TEST_CASE("while disconnected nothing is sent and nothing is under way") {
  Rig rig(/*connected=*/false);
  rig.keys("D3129#");
  CHECK(rig.take().empty());
  CHECK_FALSE(rig.busy());
  CHECK(rig.program() == "Not connected");
  rig.keys("D33");
  CHECK(rig.program() == "Not connected");
}

TEST_CASE("programming changes the revision") {
  Rig rig;
  rig.keys("D3129");
  auto before = rig.throttle.view().revision;
  rig.keys("#");
  CHECK(rig.throttle.view().revision != before);
  before = rig.throttle.view().revision;
  rig.reply("<v 29 6>\n");
  CHECK(rig.throttle.view().revision != before);
}

}  // TEST_SUITE
