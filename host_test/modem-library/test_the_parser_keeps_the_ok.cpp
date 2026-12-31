// The modem library's receive parser keeps the OK (task p26-01).
//
// On 31 December 2026 a unit asked its modem for 220 bytes, got all 220, and gave the receive up
// thirty seconds later: `walter-modem` 1.5.0's `_parseRxData` had handed the command task
// `\n\r\nOK` where it should have handed it `OK`, because a read of the UART ended between the CR
// and the LF that follow a payload (tasks/phase-25/FOLLOWUPS.md, *Found on the board, 31
// December*; tasks/phase-26/README.md). On a board that is no accident of timing: it is every
// read of 100, 220, 340, 460, 580, 700, 820 or 940 bytes.
//
// What these cases run is **the library's own parser**, lifted at build time out of the file the
// firmware compiles (lift.py; library.h is all of it a test can reach). What they hold is one
// sentence:
//
//   for the answers this firmware asks the modem for, **what reaches the command task does not
//   depend on where the reads were cut.**
//
// The binary is built twice. `modem_library_tests` is the library as the firmware builds it -
// 1.5.0 and the two changes of components/modem/patches/walter-modem-1.5.0/ - and every case
// passes. `modem_library_tests_as_upstream_has_it` is 1.5.0 as the registry has it, and ctest
// holds it to **failing**: the day it passes, the library mended itself (the pin moved to 1.6.0
// or later) and the patch goes (docs/upstream.md, *The modem library, and the one patch on it*).
//
// The last cases say what 1.5.0 does **not** hold, patched or not, each by its name.
#include <doctest.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "wire.h"

using wire::boardRhythm;
using wire::CommandTask;
using wire::cutsBy;
using wire::Ending;
using wire::everySingleCut;
using wire::httpAnswer;
using wire::kBothEndings;
using wire::kBothPaces;
using wire::noCut;
using wire::oneCutAt;
using wire::payloadOf;
using wire::Tally;
using wire::Wire;

namespace {

constexpr int kSocket = 6;  // the record's

// The generator's seed: fixed, so that a failure can be had again, and said in the output and in
// every failure. MODEM_LIBRARY_SEED in the environment gives another for a look around.
std::uint32_t seed() {
  static const std::uint32_t value = [] {
    const char* given = std::getenv("MODEM_LIBRARY_SEED");
    const std::uint32_t s = given != nullptr ? static_cast<std::uint32_t>(std::strtoul(given, nullptr, 10))
                                             : 20261231u;
    std::printf("modem-library: cuts by a generator (std::mt19937) seeded %u\n", static_cast<unsigned>(s));
    return s;
  }();
  return value;
}

void cutBySeed(const Wire& w, std::size_t ways, Tally& tally, const wire::Paces& paces = kBothPaces) {
  std::mt19937 generator(seed());
  for (CommandTask pace : paces) {
    for (std::size_t i = 0; i < ways; ++i) {
      tally.count(w, cutsBy(generator, w.size()), pace,
                  "cutting " + std::to_string(i) + " of seed " + std::to_string(seed()) + wire::named(pace));
    }
  }
}

// One receive alone: the answer to a read of `bytes` bytes, from an empty line.
Wire aReadOf(std::size_t bytes, Ending ending) {
  Wire w;
  w.during({"AT+SQNSRECV="}).receive(kSocket, payloadOf(bytes), ending);
  return w;
}

// What the modem sent in the claim of wake 54 (the record in tasks/phase-25/FOLLOWUPS.md): rings
// of 1500, 215 and 5 twenty milliseconds apart, the close, and then the answers to a read of 1500
// and a read of 220 - an HTTP answer of 1720 bytes in two pieces. `asItCame` puts the silences of
// the record between them; without it everything is one run of bytes.
Wire theRecord(Ending ending, bool asItCame) {
  const std::string answer = httpAnswer(1720);
  Wire w;
  w.during({"AT+SQNSRECV="});
  w.line("+SQNSRING: 6,1500");
  if (asItCame) w.later();
  w.line("+SQNSRING: 6,215");
  if (asItCame) w.later();
  w.line("+SQNSRING: 6,5");
  if (asItCame) w.later();
  w.line("+SQNSH: 6");
  if (asItCame) w.later();
  w.receive(kSocket, answer.substr(0, 1500), ending);
  if (asItCame) w.later();
  w.receive(kSocket, answer.substr(1500), ending);
  return w;
}

// The board's rhythm over one read of `bytes` bytes, both endings and both paces.
void inTheBoardsRhythm(std::size_t bytes, Tally& tally) {
  for (Ending ending : kBothEndings) {
    const Wire w = aReadOf(bytes, ending);
    for (CommandTask pace : kBothPaces) {
      tally.count(w, boardRhythm(w), pace,
                  "a read of " + std::to_string(bytes) + " bytes (" + wire::named(ending) + ")");
    }
  }
}

}  // namespace

// ---- the record --------------------------------------------------------------------------------

TEST_CASE("the record of 31 December: rings of 1500, 215 and 5, the close, a read of 1500 and a read of 220") {
  for (Ending ending : kBothEndings) {
    const std::string ends = wire::named(ending);
    CAPTURE(ends);
    // As it came, in the board's rhythm: the read of 220 is the one that lost its OK.
    const Wire came = theRecord(ending, true);
    Tally rhythm;
    for (CommandTask pace : kBothPaces) rhythm.count(came, boardRhythm(came), pace, "the board's rhythm");
    CHECK_MESSAGE(rhythm.lost == 0, rhythm.said());

    // As one run of bytes: uncut, and with one forced cut at every one of its positions.
    const Wire run = theRecord(ending, false);
    Tally cuts;
    cuts.count(run, noCut(), CommandTask::kAfterEveryRead, "the largest reads");
    everySingleCut(run, cuts);
    CHECK_MESSAGE(cuts.lost == 0, cuts.said());
  }
}

TEST_CASE("the record of 31 December, cut by a seeded generator") {
  for (Ending ending : kBothEndings) {
    const std::string ends = wire::named(ending);
    CAPTURE(ends);
    Tally tally;
    cutBySeed(theRecord(ending, false), 8000, tally);
    cutBySeed(theRecord(ending, true), 2000, tally);
    CHECK_MESSAGE(tally.lost == 0, tally.said());
  }
}

// ---- the board's rhythm ------------------------------------------------------------------------

TEST_CASE("the board's rhythm, reads ending at 120 k and 120 k + 1: a read of every length from 1 to 1500") {
  Tally tally;
  std::string lengths;
  for (std::size_t bytes = 1; bytes <= 1500; ++bytes) {
    const std::size_t before = tally.lost;
    inTheBoardsRhythm(bytes, tally);
    if (tally.lost != before) lengths += " " + std::to_string(bytes);
  }
  const std::string said = "reads that were not held, by their length:" + lengths + ". " + tally.said();
  CHECK_MESSAGE(tally.lost == 0, said);
}

// The eight lengths that lose their OK every time on a board at 1.5.0, each a case with its name,
// and the four above a thousand the same arithmetic gives.
#define A_READ_IN_THE_BOARDS_RHYTHM(bytes)                                              \
  TEST_CASE("the board's rhythm: a read of " #bytes " bytes keeps its OK") {            \
    Tally tally;                                                                        \
    inTheBoardsRhythm(bytes, tally);                                                    \
    CHECK_MESSAGE(tally.lost == 0, tally.said());                                       \
  }
A_READ_IN_THE_BOARDS_RHYTHM(100)
A_READ_IN_THE_BOARDS_RHYTHM(220)
A_READ_IN_THE_BOARDS_RHYTHM(340)
A_READ_IN_THE_BOARDS_RHYTHM(460)
A_READ_IN_THE_BOARDS_RHYTHM(580)
A_READ_IN_THE_BOARDS_RHYTHM(700)
A_READ_IN_THE_BOARDS_RHYTHM(820)
A_READ_IN_THE_BOARDS_RHYTHM(940)
A_READ_IN_THE_BOARDS_RHYTHM(1059)
A_READ_IN_THE_BOARDS_RHYTHM(1179)
A_READ_IN_THE_BOARDS_RHYTHM(1299)
A_READ_IN_THE_BOARDS_RHYTHM(1419)

TEST_CASE("the board's rhythm: 820 bytes as the whole `observations` answer, and as 815 and 5") {
  // What failed from November to v0.1.18 whenever the modem held both pieces at a read for 1500,
  // and what v0.1.19 asks for in two reads (task p25-01).
  const std::string answer = httpAnswer(820);
  for (Ending ending : kBothEndings) {
    const std::string ends = wire::named(ending);
    CAPTURE(ends);
    Wire whole;
    whole.during({"AT+SQNSRECV="}).line("+SQNSRING: 6,815").line("+SQNSRING: 6,5").later();
    whole.receive(kSocket, answer, ending);
    Wire two;
    two.during({"AT+SQNSRECV="}).line("+SQNSRING: 6,815").line("+SQNSRING: 6,5").later();
    two.receive(kSocket, answer.substr(0, 815), ending).later().receive(kSocket, answer.substr(815), ending);
    Tally tally;
    for (CommandTask pace : kBothPaces) {
      tally.count(whole, boardRhythm(whole), pace, "one read of 820");
      tally.count(two, boardRhythm(two), pace, "a read of 815 and a read of 5");
    }
    CHECK_MESSAGE(tally.lost == 0, tally.said());
  }
}

// ---- one forced cut at every position ----------------------------------------------------------

TEST_CASE("one forced cut at every position: reads of 100, 220, 340, 460, 580, 700, 820 and 940 bytes and their neighbours") {
  Tally tally;
  for (std::size_t length : {100u, 220u, 340u, 460u, 580u, 700u, 820u, 940u}) {
    for (std::size_t bytes = length - 1; bytes <= length + 1; ++bytes) {
      for (Ending ending : kBothEndings) everySingleCut(aReadOf(bytes, ending), tally);
    }
  }
  CHECK_MESSAGE(tally.lost == 0, tally.said());
}

TEST_CASE("one forced cut at every position: a read of 1500 bytes, the most this firmware asks for") {
  Tally tally;
  for (Ending ending : kBothEndings) {
    Wire w;
    w.during({"AT+SQNSRECV="}).receive(kSocket, httpAnswer(1500), ending);
    everySingleCut(w, tally);
  }
  CHECK_MESSAGE(tally.lost == 0, tally.said());
}

// ---- cuts by a seeded generator ----------------------------------------------------------------

TEST_CASE("cuts by a seeded generator: reads of every length the board loses, and of lengths between") {
  Tally tally;
  for (std::size_t bytes : {1u, 5u, 100u, 219u, 220u, 221u, 379u, 381u, 815u, 820u, 1500u}) {
    for (Ending ending : kBothEndings) cutBySeed(aReadOf(bytes, ending), 500, tally);
  }
  CHECK_MESSAGE(tally.lost == 0, tally.said());
}

// ---- both ways the modem may end a payload ------------------------------------------------------

TEST_CASE("both ways the modem may end a payload hand the command task the same two lines") {
  for (Ending ending : kBothEndings) {
    const std::string ends = wire::named(ending);
    CAPTURE(ends);
    const Wire w = aReadOf(220, ending);
    const wire::Seen seen = wire::run(w, noCut());
    REQUIRE(seen.lines.size() == 2);
    CHECK(seen.lines[0].rfind("+SQNSRECV: 6,220\r\n", 0) == 0);
    CHECK(seen.lines[0].size() == std::string("+SQNSRECV: 6,220\r\n").size() + 220);
    CHECK(seen.lines[1] == "OK");
    // And with the read ending between the CR and the LF that follow the payload: the cut of
    // 31 December, by its place. Header 20 bytes, payload 220, the CR.
    const wire::Seen cut = wire::run(w, oneCutAt(20 + 220 + 1));
    CHECK_MESSAGE(wire::held(w, cut), wire::difference(w, cut));
  }
}

// ---- what a payload may hold --------------------------------------------------------------------

TEST_CASE("a payload may hold anything: CR, LF, NUL, an OK, an ERROR and a prompt of its own") {
  std::vector<std::string> payloads;
  payloads.push_back(std::string("\n\rxxxxxxxx\r\nxxxxxxxxxxxxxxxxxx") + std::string(1, '\0') + "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\r");
  payloads.push_back("ab\r\n");                     // ends in a CRLF of its own
  payloads.push_back("ab\r");                       // ends in a CR
  payloads.push_back("\r\nOK\r\n> \r\nERROR\r\n");  // every word that ends an answer
  payloads.push_back("\r\n+CME ERROR: 4\r\n\r\n+SQNSRING: 6,5\r\n");
  payloads.push_back("\n");
  payloads.push_back("\r");
  payloads.push_back(">>>");
  Tally tally;
  for (const std::string& payload : payloads) {
    for (Ending ending : kBothEndings) {
      Wire w;
      w.during({"AT+SQNSRECV="}).receive(kSocket, payload, ending);
      everySingleCut(w, tally);
      cutBySeed(w, 200, tally);
    }
  }
  CHECK_MESSAGE(tally.lost == 0, tally.said());
}

// ---- what stands beside a receive on the wire ---------------------------------------------------

TEST_CASE("rings and a close before, between and after two receives") {
  const std::string answer = httpAnswer(600);
  Tally tally;
  for (Ending ending : kBothEndings) {
    Wire w;
    w.during({"AT+SQNSRECV="});
    w.line("+SQNSRING: 6,380").line("+SQNSH: 6");
    w.receive(kSocket, answer.substr(0, 380), ending);
    w.line("+SQNSRING: 6,215").line("+SQNSRING: 6,5").line("+SQNSH: 6");
    w.receive(kSocket, answer.substr(380), ending);
    w.line("+SQNSRING: 6,1500").line("+SQNSH: 6").line("+CEREG: 5");
    // Twelve lines in seven hundred bytes, nine of them in the last three reads: the command
    // task takes its queue after every read here (wire.h, kAtOnce).
    everySingleCut(w, tally, wire::kAtOnce);
    cutBySeed(w, 4000, tally, wire::kAtOnce);
    tally.count(w, boardRhythm(w), CommandTask::kAfterEveryRead, "the board's rhythm");
  }
  CHECK_MESSAGE(tally.lost == 0, tally.said());
}

TEST_CASE("a send's prompt, the OK after its bytes, and the rings around them") {
  // AT+SQNSSENDEXT: the prompt, then nothing until the command task has written the bytes, then
  // OK. A ring or a close may come before the prompt and after the OK, and after the silence.
  Tally tally;
  Wire w;
  w.during({"AT+SQNSSENDEXT="});
  w.line("+SQNSRING: 6,5").prompt().ok().line("+SQNSRING: 6,1500").line("+SQNSH: 6");
  everySingleCut(w, tally);
  cutBySeed(w, 2000, tally);
  Wire ringFirst;
  ringFirst.during({"AT+SQNSSENDEXT="}).prompt().line("+SQNSH: 6").ok();
  everySingleCut(ringFirst, tally);
  cutBySeed(ringFirst, 2000, tally);
  CHECK_MESSAGE(tally.lost == 0, tally.said());
}

TEST_CASE("ERROR and +CME ERROR in place of an answer, with a ring either side") {
  Tally tally;
  for (const char* refusal : {"ERROR", "+CME ERROR: 4", "+CME ERROR: operation not allowed"}) {
    Wire w;
    w.during({"AT+SQNSRECV="}).line("+SQNSRING: 6,220").line(refusal).line("+SQNSH: 6");
    everySingleCut(w, tally);
    cutBySeed(w, 500, tally);
  }
  CHECK_MESSAGE(tally.lost == 0, tally.said());
}

TEST_CASE("an answer with no payload: a bare OK, a line and its OK, a receive that counts 0") {
  Tally tally;
  Wire bare;
  bare.ok();
  Wire lineAndOk;
  lineAndOk.during({"AT+CEREG?"}).line("+CEREG: 1,5").ok();
  Wire nothing;
  nothing.during({"AT+SQNSRECV="}).line("+SQNSRECV: 6,0").ok();
  for (const Wire* w : {&bare, &lineAndOk, &nothing}) {
    everySingleCut(*w, tally);
    cutBySeed(*w, 500, tally);
    for (CommandTask pace : kBothPaces) tally.count(*w, boardRhythm(*w), pace, "the board's rhythm");
  }
  CHECK_MESSAGE(tally.lost == 0, tally.said());
}

// ---- every answer this firmware asks for --------------------------------------------------------

namespace {

// What the modem answers each call the door makes (components/modem/include/modem/walter_door.h;
// the names are core/uplink/call_in_hand.cpp's table, which a case below holds this one to). The
// figures in them are nobody's: an identity here is zeros.
std::map<std::string, Wire> theDoorsAnswers() {
  std::map<std::string, Wire> answers;
  answers["begin"].line("+SYSSTART").later().ok().later().ok();
  answers["reset"].line("+SYSSTART");
  answers["checkComm"].ok();
  answers["setOpState"].ok().line("+CEREG: 2");
  answers["getRAT"].line("+SQNMODEACTIVE: 1").ok();
  answers["setRAT"].ok();
  answers["getSIMState"].line("+CPIN: READY").ok();
  answers["unlockSIM"].ok();
  answers["getSIMCardID"].line("+SQNCCID: \"00000000000000000000\",\"\"").ok();
  answers["getSIMCardIMSI"].line("000000000000000").ok();
  answers["getIdentity"].line("+CGSN: \"0000000000000000\"").ok();
  answers["definePDPContext"].ok();
  answers["configPSM"].ok();
  answers["setNetworkSelectionMode"].ok();
  answers["getNetworkRegState"].line("+CEREG: 1,5").ok();
  answers["getPDPAddress"].line("+CGPADDR: 1,\"10.0.0.2\"").ok();
  answers["getClock"].line("+CCLK: \"26/12/31,10:25:54+04\"").ok();
  answers["getRSSI"].line("+CSQ: 21,99").ok();
  answers["getSignalQuality"].line("+CESQ: 99,99,255,255,20,50").ok();
  answers["getCellInformation"]
      .line("+SQNMONI: \"Operator\" Cc:238 Nc:01 RSRP:-98.20 CINR:9.80 RSRQ:-11.40 TAC:1 Id:101 EARFCN:6400 PWR:-71.56 PAGING:128 CID:0x0000001 BAND:20 BW:10000 CE:0")
      .ok();
  answers["setNetworkEventHandler"];  // stores a pointer: the modem is not asked
  answers["setSocketEventHandler"];
  answers["tlsWriteCredential"].during({"AT+SQNSNVW="}).prompt().ok();
  answers["tlsConfigProfile"].ok();
  answers["socketConfig"].ok();
  answers["socketConfigExtended"].ok();
  answers["socketConfigSecure"].ok();
  answers["socketDial"].ok();
  answers["socketSend"].during({"AT+SQNSSENDEXT="}).prompt().ok().line("+SQNSRING: 6,1500");
  answers["socketReceive"].during({"AT+SQNSRECV="}).receive(kSocket, httpAnswer(381), Ending::kEmptyLineThenOk);
  answers["socketClose"].ok().line("+SQNSH: 6");
  return answers;
}

// The names of core/uplink/call_in_hand.cpp's table, read from the file.
std::vector<std::string> theDoorsCalls() {
  std::ifstream in(std::string(TWINOAK_REPO_ROOT) + "/components/core/uplink/call_in_hand.cpp");
  std::stringstream text;
  text << in.rdbuf();
  const std::string source = text.str();
  // A row is `{"name", n},` and nothing else in that file begins with a brace and a quote.
  std::vector<std::string> names;
  for (std::size_t at = source.find("{\""); at != std::string::npos; at = source.find("{\"", at + 1)) {
    const std::size_t end = source.find("\", ", at);
    if (end == std::string::npos) break;
    names.push_back(source.substr(at + 2, end - at - 2));
  }
  return names;
}

}  // namespace

TEST_CASE("every call the door makes has its answer here") {
  const std::vector<std::string> calls = theDoorsCalls();
  const std::map<std::string, Wire> answers = theDoorsAnswers();
  REQUIRE(calls.size() >= 31);
  std::string missing;
  for (const std::string& call : calls) {
    if (answers.count(call) == 0) missing += " " + call;
  }
  const std::string said = "calls of core/uplink/call_in_hand.cpp with no answer in this file:" + missing;
  CHECK_MESSAGE(missing.empty(), said);
  CHECK(answers.size() == calls.size());
}

TEST_CASE("the answer to every call the door makes is the same however it is cut") {
  Tally tally;
  for (const auto& [call, w] : theDoorsAnswers()) {
    const std::size_t before = tally.lost;
    tally.count(w, noCut(), CommandTask::kAfterEveryRead, "the largest reads");
    everySingleCut(w, tally);
    cutBySeed(w, 300, tally);
    for (CommandTask pace : kBothPaces) tally.count(w, boardRhythm(w), pace, "the board's rhythm");
    if (tally.lost != before && tally.first.rfind(call, 0) != 0) tally.first = call + ": " + tally.first;
  }
  CHECK_MESSAGE(tally.lost == 0, tally.said());
}

TEST_CASE("the parser drops nothing: the pool of eight buffers is never dry and is given back") {
  const Wire w = theRecord(Ending::kEmptyLineThenOk, false);
  const wire::Seen seen = wire::run(w, boardRhythm(w), CommandTask::kAfterEveryThirdRead);
  CHECK(seen.complaints == 0);
  CHECK(modem_library::Parser::buffersOut() == 0);
  CHECK(modem_library::kLargestRead == 128);
  CHECK(modem_library::kBufferBytes == 1540);
  CHECK(modem_library::kBuffers == 8);
}

// ---- answers this firmware never asks for, which hold as well -----------------------------------

TEST_CASE("held as well, though this firmware never asks for them: a certificate read back and an HTTP body") {
  Tally tally;
  // AT+SQNSNVR: a payload with no count, ended by the OK the parser looks for in it.
  Wire certificate;
  certificate.during({"AT+SQNSNVR="})
      .raw("\r\n+SQNSNVR: \"certificate\",5,1234\r\n-----BEGIN-----\r\nabc\r\n-----END-----\r\n")
      .expect("+SQNSNVR: \"certificate\",5,1234\r\n-----BEGIN-----\r\nabc\r\n-----END-----")
      .ok();
  everySingleCut(certificate, tally);
  cutBySeed(certificate, 500, tally);
  // AT+SQNHTTPRCV: `<<<`, the body counted off the command's own arguments, OK with no empty line.
  Wire body;
  body.during({"AT+SQNHTTPRCV=", "0", ",", "40"})
      .raw("\r\n<<<" + std::string(40, 'h') + "\r\n")
      .expect("<<<" + std::string(40, 'h'))
      .raw("OK\r\n")
      .expect("OK");
  everySingleCut(body, tally);
  cutBySeed(body, 500, tally);
  CHECK_MESSAGE(tally.lost == 0, tally.said());
}

// ---- what 1.5.0 does not hold, patched or not ---------------------------------------------------

// A prompt is the one thing the modem sends that ends in no CRLF, and the parser queues it the
// moment its buffer holds `> ` at its third byte - whatever else that buffer has by then. So a
// line that arrives **glued to a prompt**, in the same read, is not held: with the read ending
// after that line's CR, the prompt is handed over as `> \r` and the line after it begins with the
// LF. The command task reads its lines by their first bytes, so the prompt still starts the send;
// the line glued to it is lost.
//
// It needs the modem to raise an event in the instant between a prompt and the bytes it waits
// for, and a read to end inside that event's first two bytes. The two changes of task p26-01 do
// not touch it, upstream's 1.6.0 has the same lines, and it is here by name so that nobody takes
// the sentence at the top of this file for more than it holds. A case that begins to pass is a
// library that mended it: drop the case.
TEST_CASE("NOT HELD by 1.5.0, patched or not: an event glued to a send's prompt, the read ending after its CR") {
  Wire w;
  w.during({"AT+SQNSSENDEXT="}).raw("\r\n> ").expect("> ").line("+SQNSH: 6").ok();
  // The wire has no silence after the prompt: that is the case.
  REQUIRE(w.gaps().empty());
  const wire::Seen uncut = wire::run(w, noCut());
  CHECK_MESSAGE(wire::held(w, uncut), wire::difference(w, uncut));
  const wire::Seen cut = wire::run(w, oneCutAt(5));  // CR LF `>` space CR | LF ...
  REQUIRE(cut.lines.size() == 3);
  CHECK(cut.lines[0] == "> \r");
  CHECK(cut.lines[1] == "\n+SQNSH: 6");
  CHECK(cut.lines[2] == "OK");
}

TEST_CASE("NOT HELD by 1.5.0, patched or not, and never asked for: the `>>>` prompt with its OK glued to it") {
  // The prompt of the modem's own HTTP and of its firmware update, which this firmware does not
  // use (docs/ARCHITECTURE.md §9: sockets only).
  Wire w;
  w.raw(">>>").expect(">>>").ok();
  const wire::Seen cut = wire::run(w, oneCutAt(4));
  REQUIRE(cut.lines.size() == 2);
  CHECK(cut.lines[0] == ">>>\r");
  CHECK(cut.lines[1] == "\nOK");
}
