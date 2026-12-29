// Whole wakes ended from outside their own task, and the boot after (task p24-02).
//
// On 27 December 2026 the unit in service told its radio it was going to sleep, asked the modem
// to go down - and that call into the modem's library never returned. Nothing ended the wake for
// forty-six hours (tasks/phase-24/README.md). These are that wake and its relatives on the wake
// bench, with a library call that **does not come back** (sim/modem_library.h, `stuck`) and the
// bench's second task run by the clock (wake_bench.h, `second_task`), which is the firmware's own
// core/cycle/wake_watch.h:
//
//   * the call is ended at its ceiling by a restart, and the boot after says which call: the
//     journal, `wake`, `reboots`, the report; `wakesMidway` one more; one failure of the uplink;
//   * two such ends in a row, and the second boot does not start the modem at all;
//   * a main task that is blocked outside the modem is ended at the wake's bound;
//   * a call that returns a second inside its ceiling changes nothing.
//
// The asker alone, and that the two askers agree, is test_wake_watch.cpp.
#include <doctest.h>

#include <string>
#include <vector>

#include "core/cycle/call_never_returned.h"
#include "core/uplink/call_in_hand.h"
#include "wake_bench.h"

using bench::WakeBench;
using core::cycle::Ending;
using core::cycle::Outcome;
using core::cycle::Pass;
using core::cycle::Step;
using core::health::Restart;

namespace {

bool has(const std::string& text, const std::string& what) {
  return text.find(what) != std::string::npos;
}

// The journal's entries about a wake ended in a modem call, newest first.
std::vector<core::cycle::NeverReturnedPayload> neverReturnedEntries(WakeBench& bench) {
  std::vector<core::cycle::NeverReturnedPayload> found;
  core::update::Cursor cursor;
  core::update::Entry e;
  bool more = bench.v().journal.first(&cursor, &e);
  while (more && found.size() < 1024) {
    core::cycle::NeverReturnedPayload p;
    if (core::cycle::decodeNeverReturned(e, &p)) found.push_back(p);
    more = bench.v().journal.previous(&cursor, &e);
  }
  return found;
}

std::string sectionOf(WakeBench& bench, const char* name) {
  fakes::CaptureOut out;
  REQUIRE(bench.v().console->writeSection(name, out));
  return out.text;
}

}  // namespace

TEST_CASE("the take-down never returns: the wake is ended at the call's ceiling, and the boot after says `setOpState`, counts it and sleeps") {
  // 27 December's wake: everything answered, the radio told, and then the modem's take-down.
  WakeBench bench;
  bench.modemWorks();
  bench.world.backend.answered();
  // An ordinary wake first, so that the totals have something to be one more than.
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  const std::uint32_t midway_before = bench.v().wake_counters.totals().midway;
  const std::uint32_t failures_before = bench.v().uplink.status().failures;
  CHECK(failures_before == 0);

  sim::ModemLibrary& library = bench.world.modem.library;
  library.take_down_stuck = true;
  const std::uint64_t world_before = bench.world.clock.nowMs();
  REQUIRE(bench.wakeEndedByARestart());
  // By the second task, in the call, at its ceiling: 45 s after it went in, and not one more.
  CHECK(bench.v().watch.ended());
  CHECK(std::string(core::uplink::callName(bench.v().watch.endedInCall())) == "setOpState");
  CHECK(bench.v().watch.endedAfterMs() == 45000);
  CHECK(bench.v().restart.asked == 1);
  CHECK(library.stayed_out == 1);
  // It did not sleep, and it was not awake for forty-six hours: the whole wake is under two
  // minutes of the world's clock.
  CHECK(bench.v().sleeper.sleeps == 0);
  CHECK(bench.world.clock.nowMs() - world_before < 120000);
  // The wake's own record already says the step: the tenth, and not *reached sleep*.
  const core::cycle::WakeWhere where = bench.duty().progress().now();
  CHECK(where.step == 10);
  CHECK_FALSE(where.reached_sleep);

  // -- the boot after -------------------------------------------------------------------------
  library.take_down_stuck = false;
  bench.bootAfterRestart();
  CHECK(bench.v().health.thisBoot().requested == Restart::kModemCallStuck);
  CHECK(bench.duty().wake().wake == core::cycle::Wake::kWatchdog);
  const std::size_t reached_before = library.reached.size();
  const Pass& pass = bench.v().run();
  // It is a wake: the modem is started, the uplink comes up, and it reaches its sleep.
  CHECK(pass.reason == core::cycle::Wake::kWatchdog);
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kDone);
  CHECK(library.reached.size() > reached_before);
  CHECK(pass.ending == Ending::kSlept);
  CHECK(bench.v().sleeper.sleeps == 1);
  CHECK(bench.v().restart.asked == 0);

  // 1. The journal's line: the call's name and its seconds.
  const std::vector<core::cycle::NeverReturnedPayload> entries = neverReturnedEntries(bench);
  REQUIRE(entries.size() == 1);
  CHECK(std::string(entries[0].call) == "setOpState");
  CHECK(entries[0].ceiling_s == 45);
  CHECK(entries[0].wakes == pass.wakes);
  CHECK_FALSE(entries[0].again);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "was ended in a modem call: `setOpState` did not return in 45 s"));
  CHECK(has(journal, "ended by the second task, by a restart; counted as a failure of the uplink"));
  // ... beside the line every wake that did not reach sleep leaves, which says the step.
  CHECK(has(journal, "the wake before did not reach sleep (watchdog)"));
  CHECK(has(journal, "step 10 (sleep)"));

  // 2. `wake`'s line, and `reboots`'.
  const std::string wake = bench.v().runLine("wake");
  INFO(wake);
  CHECK(has(wake, "it never reached sleep (a reset, a crash or the bound)"));
  CHECK(has(wake, "ended from outside its own task: `setOpState` did not return in 45 s"));
  const std::string reboots = bench.v().runLine("reboots");
  INFO(reboots);
  CHECK(has(reboots, "software (a modem call did not return): `setOpState` did not return in 45 s"));
  // ... and so a report carries both.
  CHECK(has(sectionOf(bench, "wakes"), "`setOpState` did not return in 45 s"));

  // 3. `wakesMidway` one more.
  CHECK(bench.v().wake_counters.totals().midway == midway_before + 1);

  // 4. One failure of the uplink more, counted by this boot - and then the uplink came up, which
  // is what puts the run of them back to none.
  const std::string said = bench.v().out.text;
  CHECK(bench.v().uplink.status().failures == 0);
  CHECK(bench.v().uplink.status().last_failure == core::uplink::Failure::kNone);

  // The wake after that is an ordinary one and says nothing of any of it.
  const Pass& next = bench.oneWake();
  CHECK(next.ending == Ending::kSlept);
  CHECK(neverReturnedEntries(bench).size() == 1);
  CHECK_FALSE(has(bench.v().runLine("wake"), "ended from outside its own task"));
}

TEST_CASE("the boot after a wake ended in a modem call: one failure of the uplink more, before anything is tried") {
  // The count itself, seen before this boot's own attempt can put it back: a modem that does not
  // come up in the boot after either.
  WakeBench bench;
  bench.modemWorks();
  bench.world.backend.answered();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  sim::ModemLibrary& library = bench.world.modem.library;
  library.stuck = "getSIMState";
  REQUIRE(bench.wakeEndedByARestart());
  CHECK(std::string(core::uplink::callName(bench.v().watch.endedInCall())) == "getSIMState");
  library.stuck = nullptr;

  bench.bootAfterRestart();
  // Nothing of that wake reached the uplink's record: it was ended inside the attempt.
  CHECK(bench.v().uplink.status().last_failure == core::uplink::Failure::kNone);
  const std::uint32_t tries_before = bench.v().uplink.status().tries;
  bench.modemSilent();
  const Pass& pass = bench.v().run();
  CHECK(pass.ending == Ending::kSlept);
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kFailed);
  // Two in a row now: the one this boot counted for the wake before, and its own.
  CHECK(bench.v().uplink.status().last_failure == core::uplink::Failure::kModemSilent);
  CHECK(bench.v().uplink.status().failures == 2);
  // And the counting was not an attempt.
  CHECK(bench.v().uplink.status().tries == tries_before + 1);
  CHECK(has(bench.v().runLine("journal"), "`getSIMState` did not return in 45 s"));
}

TEST_CASE("two such ends in a row: the second boot makes no call to the fake modem and reaches sleep") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.backend.answered();
  bench.world.inService();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  sim::ModemLibrary& library = bench.world.modem.library;

  // The first: a timer's wake, ended in the take-down.
  library.take_down_stuck = true;
  REQUIRE(bench.wakeEndedByARestart());
  // The boot after it is a wake and starts the modem - and is ended the same way.
  REQUIRE(bench.wakeEndedByARestart(interfaces::WokeBy::kNotFromSleep,
                                    core::health::ResetReason::kSoftware));
  CHECK(library.stayed_out == 2);
  CHECK(bench.v().health.thisBoot().requested == Restart::kModemCallStuck);

  // The second boot in a row that follows such an end. The modem would hang again if it were
  // asked: it is not asked.
  const std::size_t reached_before = library.reached.size();
  const int pulses_before = bench.world.modem_line.pulses;
  bench.bootAfterRestart();
  const Pass& pass = bench.v().run();
  CHECK(library.reached.size() == reached_before);
  CHECK(library.stayed_out == 2);
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
  CHECK(std::string(pass.step[static_cast<std::size_t>(Step::kUplink)].why) ==
        "two wakes in a row ended in a modem call");
  // It leaves the modem down by its reset line - this boot is not a wake from deep sleep and
  // never started the library (task p24-01) - and it sleeps what the policy gives: a watchdog's
  // sleep, which is longer than the band's and never shorter.
  CHECK(bench.world.modem_line.pulses == pulses_before + 1);
  CHECK(bench.world.modem.last_way_down == core::uplink::WayDown::kByLine);
  CHECK(pass.ending == Ending::kSlept);
  REQUIRE(bench.v().sleeper.sleeps == 1);
  CHECK(bench.v().sleeper.last().seconds >= pass.decision.interval_seconds);
  CHECK(bench.v().sleeper.last().seconds > 0);
  CHECK(bench.v().restart.asked == 0);
  // The journal says both, and that the second one kept the modem down.
  const std::vector<core::cycle::NeverReturnedPayload> entries = neverReturnedEntries(bench);
  REQUIRE(entries.size() == 2);
  CHECK(entries[0].again);
  CHECK_FALSE(entries[1].again);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "the second in a row, so the modem is not started in this boot"));
  // A failure of the uplink is counted for this one too. It is the first of a run and not the
  // second: the boot between the two brought the uplink up before it was ended, and an uplink
  // that came up ends a run of failures.
  CHECK(bench.v().uplink.status().last_failure == core::uplink::Failure::kModemSilent);
  CHECK(bench.v().uplink.status().failures == 1);

  // And it is not for ever: the wake after it is a timer's, follows no such end, and starts the
  // modem again.
  library.take_down_stuck = false;
  const Pass& next = bench.oneWake();
  CHECK(next.outcomeOf(Step::kUplink) == Outcome::kDone);
  CHECK(library.reached.size() > reached_before);
  CHECK(next.ending == Ending::kSlept);
}

TEST_CASE("a main task blocked outside the modem is ended at the wake's bound by the second task, and the boot after reads a watchdog") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.backend.hangsInCall("heartbeat");
  bench.world.backend.blocked = true;  // it ticks nothing: no pump, no guard
  bench.boot();
  bench.v().begin();
  const std::uint64_t began = bench.v().clock.nowMs();
  bench.v().restart.does_not_return = true;
  bool ended = false;
  try {
    (void)bench.v().run();
  } catch (const fakes::FakeRestart::Restarted&) {
    ended = true;
  }
  bench.v().restart.does_not_return = false;
  REQUIRE(ended);
  CHECK(bench.v().watch.ended());
  CHECK(bench.v().watch.endedInCall() == core::uplink::kCallNone);
  // At the bound, within the second the second task asks in.
  const std::uint64_t lasted = bench.v().clock.nowMs() - began;
  CHECK(lasted >= core::cycle::kWakeBoundMs);
  CHECK(lasted < core::cycle::kWakeBoundMs + 2000);

  bench.world.backend.forget();
  bench.world.backend.answered();
  bench.bootAfterRestart();
  CHECK(bench.v().health.thisBoot().requested == Restart::kWakeOverrun);
  const Pass& pass = bench.v().run();
  CHECK(pass.reason == core::cycle::Wake::kWatchdog);
  CHECK(pass.ending == Ending::kSlept);
  // The line every such wake leaves, and none about a modem call.
  const std::string wake = bench.v().runLine("wake");
  INFO(wake);
  CHECK(has(wake, "the call out: `heartbeat`"));
  CHECK_FALSE(has(wake, "ended from outside its own task"));
  CHECK(neverReturnedEntries(bench).empty());
}

TEST_CASE("a call that returns a second inside its ceiling restarts nothing: the wake goes on to its sleep") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.backend.answered();
  sim::ModemLibrary& library = bench.world.modem.library;
  library.stuck = "getSIMState";
  library.stays_out_ms = 44000;  // one command's ceiling is 45 s
  const Pass& pass = bench.oneWake();
  CHECK(library.stayed_out == 1);
  CHECK_FALSE(bench.v().watch.ended());
  CHECK(bench.v().restart.asked == 0);
  // A call that took 44 s is far past the deadline its step gave it, and the step says so - that
  // is the policy's business, as it always was. What it is not is a wake ended from outside.
  CHECK(pass.ending == Ending::kSlept);
  CHECK(bench.v().sleeper.sleeps == 1);
  // And the next boot has nothing to say about it.
  library.stuck = nullptr;
  const Pass& next = bench.oneWake();
  CHECK(next.ending == Ending::kSlept);
  CHECK(neverReturnedEntries(bench).empty());
  CHECK(bench.v().wake_counters.totals().midway == 0);
}
