// A call that timed out is the last of its wake (task p24-01).
//
// On 27 December 2026 the unit on the roof stopped at wake 2114: a dial into a host that answered
// nothing was given up on by the modem library at its own 30 seconds, the modem's answer arrived
// a moment later and finished a command that had no caller, and every call into the library after
// it waited for ever - the take-down among them, so the unit never slept and drew the modem's
// current until a person pulled the plug.
//
// These are whole wakes on the wake bench with a modem that leaves **one chosen call**
// unanswered (sim/modem_library.h), and what they hold is the rule of
// core/uplink/modem_calls.h as the wake sees it:
//
//   * the call ends, nothing more reaches the library in that boot, the modem's reset line is
//     pulsed once and the wake reaches its sleep;
//   * the take-down itself may be the call, and the wake still reaches its sleep;
//   * a boot that is not a wake from deep sleep and never started the library pulses the line
//     before it sleeps, and a wake from deep sleep in the same case does nothing;
//   * a call answered with an error is not a time-out;
//   * and the unit says it: the wake's record, the journal, `lte`.
//
// The dial itself - the call of 27 December - needs something that dials, which on this bench is
// the agent: host_test/agent/test_a_dial_that_timed_out.cpp. The rule alone is
// host_test/core/uplink/test_modem_calls.cpp.
#include <doctest.h>

#include <string>
#include <vector>

#include "core/cycle/modem_unanswered.h"
#include "wake_bench.h"

using bench::WakeBench;
using core::cycle::Ending;
using core::cycle::Outcome;
using core::cycle::Pass;
using core::cycle::Step;
using core::uplink::WayDown;
using interfaces::Reached;

namespace {

bool has(const std::string& text, const std::string& what) {
  return text.find(what) != std::string::npos;
}

// The journal's entries about a call that was not answered, newest first.
std::vector<core::cycle::UnansweredPayload> unansweredEntries(WakeBench& bench) {
  std::vector<core::cycle::UnansweredPayload> found;
  core::update::Cursor cursor;
  core::update::Entry e;
  bool more = bench.v().journal.first(&cursor, &e);
  while (more && found.size() < 1024) {
    core::cycle::UnansweredPayload p;
    if (core::cycle::decodeUnanswered(e, &p)) found.push_back(p);
    more = bench.v().journal.previous(&cursor, &e);
  }
  return found;
}

}  // namespace

TEST_CASE("a call of the uplink step is not answered: nothing more is asked, the line is pulsed once, and the wake ends in the restart that puts the modem down") {
  WakeBench bench;
  bench.modemWorks();
  sim::ModemLibrary& library = bench.world.modem.library;
  library.unanswered = "getSIMState";
  const Pass& pass = bench.oneWake();

  // The call was made, it cost the library's whole time-out, and it was the last one.
  CHECK(library.left_unanswered == 1);
  REQUIRE_FALSE(library.reached.empty());
  CHECK(library.reached.back() == "getSIMState");
  CHECK(library.reached_after_unanswered == 0);
  // The modem was reset by its line, once, and is down.
  CHECK(bench.world.modem_line.pulses == 1);
  CHECK(bench.world.modem.line_resets == 1);
  CHECK_FALSE(bench.world.modem.radioOn());
  CHECK(bench.world.modem.last_way_down == WayDown::kLineAlready);
  CHECK(bench.world.modem.take_downs == 0);  // not by asking: nothing was asked

  // The wake went on to its end, which since task p25-03 is a restart and not the sleep: a modem
  // reset by its line draws 25 mA until it is asked, and a boot that may ask it is one restart
  // away (core/cycle/modem_put_down.h, and test_modem_put_down.cpp for that boot).
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kFailed);
  CHECK(pass.ending == Ending::kPutDown);
  CHECK(bench.v().sleeper.sleeps == 0);
  CHECK(bench.v().restart.asked == 1);
  CHECK(bench.v().health.thisBoot().requested == core::health::Restart::kNotRequested);
  // Inside its budget: one time-out is what the budget's arithmetic allows a call.
  CHECK(pass.spent_ms - pass.outside_ms <= core::cycle::kWakeBudgetMs);

  // And it says so. The record line's reason:
  CHECK(pass.reached == Reached::kModemUnanswered);
  char line[224] = {};
  (void)core::cycle::recordLine(pass, line, sizeof line);
  CHECK(has(std::string(line), "nothing sent: a modem call was not answered"));

  // The journal: which call, which wake, and that the modem was reset by its line.
  const std::vector<core::cycle::UnansweredPayload> entries = unansweredEntries(bench);
  REQUIRE(entries.size() == 1);
  CHECK(std::string(entries[0].call) == "getSIMState");
  CHECK(entries[0].wakes == pass.wakes);
  CHECK(entries[0].took_ms == sim::kLibraryCommandTimeoutMs);
  CHECK(entries[0].line_pulsed);
  CHECK(entries[0].woke_from_sleep);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "the modem did not answer `getSIMState`"));
  CHECK(has(journal, "the modem was reset by its line; not asked again that boot"));

  // `lte`, in the same boot: the state is the rule's, with the call beside it.
  const std::string lte = bench.v().runLine("lte");
  INFO(lte);
  CHECK(has(lte, "lte: down: a modem call was not answered, and nothing more is asked before the next boot"));
  CHECK(has(lte, "the modem did not answer `getSIMState` (out for 30000 ms"));
  CHECK(has(lte, "the modem was reset by its line and is not asked again before the next boot"));
  // ... and `lte up`, typed by a person who has not read that, asks the modem nothing either.
  const std::size_t before = library.reached.size();
  const std::string up = bench.v().runLine("lte up");
  INFO(up);
  CHECK(library.reached.size() == before);
  CHECK(has(up, "the modem did not answer `getSIMState`"));
  CHECK(bench.world.modem_line.pulses == 1);

  // **The next boot asks again**: the rule is a boot's, and the modem that was reset answers.
  library.unanswered = nullptr;
  const Pass& next = bench.oneWake();
  CHECK(library.reached_after_unanswered == 0);
  CHECK(next.outcomeOf(Step::kUplink) == Outcome::kDone);
  CHECK(next.ending == Ending::kSlept);
  CHECK(bench.world.modem_line.pulses == 1);
  // By its answer this time - and once before it, in the boot between the two, which is what
  // that boot is for.
  CHECK(bench.put_down_boots == 1);
  CHECK(bench.world.modem.take_downs == 2);
  CHECK(unansweredEntries(bench).size() == 1);
}

TEST_CASE("the take-down itself is not answered: the line is pulsed, and the sleep follows the one boot more") {
  WakeBench bench;
  bench.modemWorks();
  sim::ModemLibrary& library = bench.world.modem.library;
  library.take_down_unanswered = true;
  const Pass& pass = bench.oneWake();

  // Everything before the sleep was answered, so the wake is an ordinary one up to there.
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kDone);
  CHECK(library.left_unanswered == 1);
  CHECK(library.reached.back() == "setOpState");
  CHECK(library.reached_after_unanswered == 0);
  // The modem is down all the same: by its line, once.
  CHECK(bench.world.modem_line.pulses == 1);
  CHECK(bench.world.modem.line_resets == 1);
  CHECK_FALSE(bench.world.modem.radioOn());
  CHECK(pass.ending == Ending::kPutDown);
  {
    const std::vector<core::cycle::UnansweredPayload> entries = unansweredEntries(bench);
    REQUIRE(entries.size() == 1);
    CHECK(std::string(entries[0].call) == "setOpState");
    CHECK(entries[0].line_pulsed);
  }
  // And the unit is asleep one boot later - which on 27 December it never was. The modem that
  // would not answer the take-down does not answer it in that boot either: the line once more,
  // no second restart, and the sleep.
  const core::cycle::SleepResult slept = bench.putDownBoot();
  CHECK(slept.slept());
  CHECK(bench.v().sleeper.sleeps == 1);
  CHECK(bench.v().restart.asked == 0);
  CHECK(bench.world.modem_line.pulses == 2);
}

TEST_CASE("a boot that is not a wake from deep sleep and never ran the uplink step starts the library and asks before it sleeps; a wake from deep sleep does not") {
  // `critical`: the band does not allow the modem, so step 6 is skipped and the library is never
  // started. After a reset the modem is in whatever state the life before left it in - a crash
  // in the middle of a wake leaves it registered and drawing - and nobody is going to ask it.
  SUBCASE("a power-up") {
    WakeBench bench;
    bench.modemWorks();
    bench.world.rak.battery_mv = 3300;
    const Pass& pass = bench.firstWake();
    CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
    // Since task p25-03 it is asked and not reset: a reset by the line leaves the modem awake
    // and drawing 25 mA, and this boot has made no call that was not answered, so it may ask.
    const std::vector<std::string> both = {"begin", "setOpState"};
    CHECK(bench.world.modem.library.reached == both);
    CHECK(bench.world.modem_line.pulses == 0);
    CHECK(bench.world.modem.last_way_down == WayDown::kStartAndAsk);
    CHECK(pass.ending == Ending::kSlept);
    // Not a call that went unanswered: nothing is written about one.
    CHECK(unansweredEntries(bench).empty());
    CHECK(pass.reached != Reached::kModemUnanswered);
  }
  SUBCASE("a restart after a crash, with the modem left up by the life before") {
    WakeBench bench;
    bench.modemWorks();
    // A wake that brings the modem up and is then cut short: the bench's modem stays as it was.
    bench.boot();
    bench.v().begin();
    REQUIRE(bench.v().uplink.bringUp(bench.v().clock.nowMs() + 60000).up);
    REQUIRE(bench.world.modem.radioOn());
    // The boot after it, which is not a wake from sleep, in a band that leaves the modem alone.
    bench.world.rak.battery_mv = 3300;
    bench.boot(interfaces::WokeBy::kNotFromSleep, core::health::ResetReason::kPanic);
    bench.v().begin();
    const Pass& pass = bench.v().run();
    CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
    CHECK(bench.world.modem_line.pulses == 0);
    CHECK(bench.world.modem.last_way_down == WayDown::kStartAndAsk);
    CHECK_FALSE(bench.world.modem.radioOn());  // asked, by a library started for nothing else
    CHECK(pass.ending == Ending::kSlept);
  }
  SUBCASE("a wake from deep sleep in the same case: nothing") {
    WakeBench bench;
    bench.modemWorks();
    bench.world.rak.battery_mv = 3300;
    const Pass& pass = bench.oneWake();
    CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
    CHECK(bench.world.modem.library.reached.empty());
    CHECK(bench.world.modem_line.pulses == 0);
    CHECK(bench.world.modem.last_way_down == WayDown::kNothing);
    CHECK(pass.ending == Ending::kSlept);
  }
}

TEST_CASE("a call answered with an error is not a time-out: the next call is made") {
  WakeBench bench;
  bench.modemWorks();
  sim::ModemLibrary& library = bench.world.modem.library;
  library.refused = "getSIMState";
  const Pass& pass = bench.oneWake();

  // The modem said no, and went on being asked: the way down is by its answer, as ever.
  CHECK(library.left_unanswered == 0);
  CHECK(library.count("getSIMState") >= 1);
  REQUIRE_FALSE(library.reached.empty());
  CHECK(library.reached.back() == "setOpState");
  CHECK(library.not_asked == 0);
  CHECK(bench.world.modem_line.pulses == 0);
  CHECK(bench.world.modem.last_way_down == WayDown::kAsk);
  CHECK(bench.world.modem.take_downs >= 1);
  CHECK(pass.ending == Ending::kSlept);
  CHECK(pass.reached != Reached::kModemUnanswered);
  CHECK(unansweredEntries(bench).empty());
  const std::string lte = bench.v().runLine("lte");
  CHECK_FALSE(has(lte, "did not answer"));
}

TEST_CASE("a line that will not take the pulse: said as it is, and the wake still ends") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.modem_line.refuse = true;
  bench.world.modem.library.unanswered = "checkComm";
  const Pass& pass = bench.oneWake();
  CHECK(bench.world.modem.library.reached_after_unanswered == 0);
  CHECK(pass.ending == Ending::kPutDown);
  const std::vector<core::cycle::UnansweredPayload> entries = unansweredEntries(bench);
  REQUIRE(entries.size() == 1);
  CHECK_FALSE(entries[0].line_pulsed);
  const std::string journal = bench.v().runLine("journal");
  CHECK(has(journal, "its reset line would not take the pulse"));
}

TEST_CASE("every call of the uplink step, left unanswered in turn: the wake ends every time, nothing follows the call, and the boot after sleeps") {
  const char* calls[] = {"begin",      "checkComm",        "getSIMState", "getRAT",
                         "setOpState", "definePDPContext", "getClock"};
  for (const char* name : calls) {
    WakeBench bench;
    bench.modemWorks();
    bench.world.modem.library.unanswered = name;
    const Pass& pass = bench.oneWake();
    INFO(name);
    CHECK(bench.world.modem.library.left_unanswered == 1);
    CHECK(bench.world.modem.library.reached_after_unanswered == 0);
    CHECK(bench.world.modem_line.pulses == 1);
    CHECK(pass.ending == Ending::kPutDown);
    CHECK(bench.v().sleeper.sleeps == 0);
    const std::vector<core::cycle::UnansweredPayload> entries = unansweredEntries(bench);
    REQUIRE(entries.size() == 1);
    CHECK(std::string(entries[0].call) == name);
    // The boot after is the one that sleeps, whatever the call was - `begin` and `setOpState`
    // among them, which are the two it makes itself and which this modem still does not answer.
    CHECK(bench.putDownBoot().slept());
    CHECK(bench.v().sleeper.sleeps == 1);
    CHECK(bench.v().restart.asked == 0);
  }
}
