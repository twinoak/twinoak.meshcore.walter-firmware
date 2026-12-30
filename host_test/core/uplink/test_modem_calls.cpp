// A call that was not answered is the last of its boot (task p24-01, core/uplink/modem_calls.h):
// the rule alone, with a clock and a line under it and nothing else. The same object, on a whole
// wake, is host_test/core/cycle/test_a_call_that_timed_out.cpp.
#include <doctest.h>

#include <cstring>
#include <string>

#include "core/cycle/modem_unanswered.h"
#include "core/uplink/modem_calls.h"
#include "fakes/fake_clock.h"
#include "fakes/fake_modem_reset.h"

using core::uplink::CallEnd;
using core::uplink::ModemCalls;
using core::uplink::WayDown;

namespace {

struct Rig {
  fakes::FakeClock clock;
  fakes::FakeModemResetLine line;
};

}  // namespace

TEST_CASE("modem calls: every call is asked while every call is answered") {
  Rig rig;
  ModemCalls calls(rig.line, rig.clock, true);
  for (int i = 0; i < 50; ++i) {
    REQUIRE(calls.begin("checkComm"));
    CHECK(calls.end(true, false) == CallEnd::kAnswered);
  }
  CHECK(calls.mayAsk());
  CHECK(calls.asked() == 50);
  CHECK(calls.notAsked() == 0);
  CHECK_FALSE(calls.unanswered().happened);
  CHECK(rig.line.pulses == 0);
}

TEST_CASE("modem calls: a call answered with an error is not a time-out - the next call is made") {
  Rig rig;
  ModemCalls calls(rig.line, rig.clock, true);
  REQUIRE(calls.begin("socketDial"));
  CHECK(calls.end(false, false) == CallEnd::kRefused);
  CHECK(calls.mayAsk());
  CHECK(rig.line.pulses == 0);
  REQUIRE(calls.begin("socketClose"));
  CHECK(calls.end(true, false) == CallEnd::kAnswered);
  CHECK_FALSE(calls.unanswered().happened);
}

TEST_CASE("modem calls: one call not answered - the line is pulsed once and nothing is asked again") {
  Rig rig;
  ModemCalls calls(rig.line, rig.clock, true);
  rig.clock.advance(12000);
  REQUIRE(calls.begin("socketDial"));
  rig.clock.advance(30000);
  CHECK(calls.end(false, true) == CallEnd::kNotAnswered);

  CHECK_FALSE(calls.mayAsk());
  CHECK(rig.line.pulses == 1);
  const core::uplink::Unanswered& what = calls.unanswered();
  REQUIRE(what.happened);
  CHECK(std::string(what.call) == "socketDial");
  CHECK(what.took_ms == 30000);
  CHECK(what.at_ms == 42000);
  CHECK(what.line_pulsed);

  // Every call after it, whatever it is - the close of the socket that was being dialled among
  // them - is refused before it is made, and the line is left alone.
  const char* after[] = {"socketClose", "setOpState", "checkComm", "socketDial", "reset"};
  for (const char* name : after) {
    CHECK_FALSE(calls.begin(name));
  }
  CHECK(calls.notAsked() == 5);
  CHECK(calls.asked() == 1);
  CHECK(rig.line.pulses == 1);
  // The first is the one that is kept: it is the one the boot's story turns on.
  CHECK(std::string(calls.unanswered().call) == "socketDial");

  char said[120] = {};
  (void)core::cycle::describeNow(what, said, sizeof said);
  CHECK(std::string(said) ==
        "the modem did not answer `socketDial` (out for 30000 ms, back 42 s into this boot)");
}

TEST_CASE("modem calls: the way down - by answer, by line, already, or nothing at all") {
  SUBCASE("the library was started and answers: it is asked") {
    Rig rig;
    ModemCalls calls(rig.line, rig.clock, true);
    CHECK(calls.wayDown(true) == WayDown::kAsk);
    CHECK(rig.line.pulses == 0);
  }
  SUBCASE("a call was left unanswered: the line has been pulsed already, and is not pulsed twice") {
    Rig rig;
    ModemCalls calls(rig.line, rig.clock, true);
    REQUIRE(calls.begin("getSIMState"));
    (void)calls.end(false, true);
    CHECK(calls.wayDown(true) == WayDown::kLineAlready);
    CHECK(calls.wayDown(true) == WayDown::kLineAlready);
    CHECK(rig.line.pulses == 1);
  }
  SUBCASE("the take-down itself is not answered: the line, once") {
    Rig rig;
    ModemCalls calls(rig.line, rig.clock, true);
    REQUIRE(calls.wayDown(true) == WayDown::kAsk);
    REQUIRE(calls.begin("setOpState"));
    CHECK(calls.end(false, true) == CallEnd::kNotAnswered);
    CHECK(rig.line.pulses == 1);
    CHECK(calls.wayDown(true) == WayDown::kLineAlready);
    CHECK(rig.line.pulses == 1);
  }
  SUBCASE("a boot that is not a wake from deep sleep and never started the library: it is started and asked") {
    Rig rig;
    ModemCalls calls(rig.line, rig.clock, false);
    CHECK(calls.wayDown(false) == WayDown::kStartAndAsk);
    CHECK(rig.line.pulses == 0);
    // The answer is the same however often it is asked for: nothing was done by asking.
    CHECK(calls.wayDown(false) == WayDown::kStartAndAsk);
    CHECK(rig.line.pulses == 0);
  }
  SUBCASE("the same boot, where the modem must not be asked: by the line, once") {
    Rig rig;
    ModemCalls calls(rig.line, rig.clock, false);
    calls.mustNotAsk();
    CHECK(calls.mustNotBeAsked());
    CHECK(calls.wayDown(false) == WayDown::kByLine);
    CHECK(rig.line.pulses == 1);
    // Asked again in the same boot (a sleep a person typed after a refused one): not twice.
    CHECK(calls.wayDown(false) == WayDown::kLineAlready);
    CHECK(rig.line.pulses == 1);
  }
  SUBCASE("a wake from deep sleep that never started the library: nothing") {
    Rig rig;
    ModemCalls calls(rig.line, rig.clock, true);
    CHECK(calls.wayDown(false) == WayDown::kNothing);
    CHECK(rig.line.pulses == 0);
  }
}

TEST_CASE("modem calls: a line that refuses the pulse is said, and nothing is asked all the same") {
  Rig rig;
  rig.line.refuse = true;
  ModemCalls calls(rig.line, rig.clock, true);
  REQUIRE(calls.begin("socketReceive"));
  (void)calls.end(false, true);
  CHECK_FALSE(calls.unanswered().line_pulsed);
  CHECK_FALSE(calls.mayAsk());
  CHECK_FALSE(calls.begin("socketClose"));
}

TEST_CASE("modem calls: the journal's entry carries the call, the wake and the line, and reads back") {
  Rig rig;
  ModemCalls calls(rig.line, rig.clock, true);
  rig.clock.advance(15500);
  REQUIRE(calls.begin("socketDial"));
  rig.clock.advance(30000);
  (void)calls.end(false, true);

  core::update::Entry entry{};
  entry.kind = core::update::kind::kModemUnanswered;
  entry.size = core::cycle::kUnansweredPayloadBytes;
  core::cycle::encodeUnanswered(calls.unanswered(), true, 2114, 1798400000u, entry.payload);

  core::cycle::UnansweredPayload p;
  REQUIRE(core::cycle::decodeUnanswered(entry, &p));
  CHECK(std::string(p.call) == "socketDial");
  CHECK(p.wakes == 2114);
  CHECK(p.took_ms == 30000);
  CHECK(p.at_s == 45);
  CHECK(p.at_epoch == 1798400000u);
  CHECK(p.line_pulsed);
  CHECK(p.woke_from_sleep);

  char first[96] = {};
  char second[128] = {};
  core::cycle::describeUnanswered(p, first, sizeof first, second, sizeof second);
  CHECK(std::string(first) == "wake 2114: the modem did not answer `socketDial`");
  CHECK(std::string(second) ==
        "out for 30000 ms, back 45 s into the boot; the modem was reset by its line; not asked "
        "again that boot");

  // Another kind of entry, and one that is too short, are not this.
  entry.kind = core::update::kind::kWakeCycle;
  CHECK_FALSE(core::cycle::decodeUnanswered(entry, &p));
  entry.kind = core::update::kind::kModemUnanswered;
  entry.size = 8;
  CHECK_FALSE(core::cycle::decodeUnanswered(entry, &p));

  // A name longer than the entry has room for is cut, never run past.
  core::uplink::Unanswered longer = calls.unanswered();
  longer.call = "setNetworkSelectionModeAndThenSomeMore";
  entry.size = core::cycle::kUnansweredPayloadBytes;
  core::cycle::encodeUnanswered(longer, false, 7, 0, entry.payload);
  REQUIRE(core::cycle::decodeUnanswered(entry, &p));
  CHECK(std::strlen(p.call) == core::cycle::kUnansweredCallBytes - 1);
  CHECK_FALSE(p.woke_from_sleep);
  // ... and the longest name the door is given goes in whole.
  longer.call = "setNetworkSelectionMode";
  core::cycle::encodeUnanswered(longer, false, 7, 0, entry.payload);
  REQUIRE(core::cycle::decodeUnanswered(entry, &p));
  CHECK(std::string(p.call) == "setNetworkSelectionMode");
}
