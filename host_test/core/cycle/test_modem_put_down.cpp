// A modem reset by its line is put down by a call, in one boot more (task p25-03).
//
// The unit in service slept at 25.3 mA on 30 December 2026 where it had slept at 15.4 and
// 16.8 mA the same morning: a call had not been answered, the modem was reset by its line, and
// the line leaves it awake. The take-down that leaves it asleep is a call into the library, and
// after a call that was not answered the library can be asked again only in another boot. So the
// wake ends in a restart, and the boot after starts the library, asks, and sleeps what was left
// (core/cycle/modem_put_down.h; the table of every way down is in core/uplink/modem_calls.h).
//
// What is held here, each by a test with its name:
//
//   - the boot after makes two library calls, the start and the take-down, and no other;
//   - it sleeps what was left of the wake's sleep, to the second;
//   - it is no wake: number, list and counters are the wake's;
//   - its own take-down unanswered: no second restart, the line once, the sleep;
//   - no order of failures makes a loop of restarts;
//   - every row of the table of ways down;
//   - its bound is the two calls' ceilings and a margin, and no bound of an ordinary wake moved.
#include <doctest.h>

#include <cstring>
#include <string>
#include <vector>

#include "core/cycle/chip_watchdog.h"
#include "core/cycle/modem_put_down.h"
#include "core/cycle/modem_unanswered.h"
#include "core/cycle/wake_guard.h"
#include "core/cycle/wake_reason.h"
#include "core/uplink/call_in_hand.h"
#include "core/uplink/modem_calls.h"
#include "wake_bench.h"

using bench::WakeBench;
using core::cycle::Ending;
using core::cycle::Outcome;
using core::cycle::Pass;
using core::cycle::PutDown;
using core::cycle::PutDownHow;
using core::cycle::PutDownPayload;
using core::cycle::SleepResult;
using core::cycle::Step;
using core::health::ResetReason;
using core::health::Restart;
using core::uplink::WayDown;
using interfaces::WokeBy;

namespace {

bool has(const std::string& text, const std::string& what) {
  return text.find(what) != std::string::npos;
}

// The journal's lines of this task, newest first.
std::vector<PutDownPayload> putDownEntries(WakeBench& bench) {
  std::vector<PutDownPayload> found;
  core::update::Cursor cursor;
  core::update::Entry e;
  bool more = bench.v().journal.first(&cursor, &e);
  while (more && found.size() < 1024) {
    PutDownPayload p;
    if (core::cycle::decodePutDown(e, &p)) found.push_back(p);
    more = bench.v().journal.previous(&cursor, &e);
  }
  return found;
}

// The calls that reached the library from `from` on.
std::vector<std::string> reachedSince(const WakeBench& bench, std::size_t from) {
  const std::vector<std::string>& all = bench.world.modem.library.reached;
  return std::vector<std::string>(all.begin() + static_cast<std::ptrdiff_t>(from), all.end());
}

// A unit in service whose wake's `call` was not answered: the wake has run and ended in the
// restart. What the wake's sleep would have asked its timer for is returned.
std::uint32_t wakeWithAnUnansweredCall(WakeBench& bench, const char* call = "getSIMState") {
  bench.modemWorks();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  bench.world.modem.library.unanswered = call;
  const Pass& pass = bench.oneWake();
  REQUIRE(pass.ending == Ending::kPutDown);
  REQUIRE(bench.v().restart.asked == 1);
  REQUIRE(bench.putDownOwed());
  return pass.sleep.seconds;
}

const std::vector<std::string> kStartAndTakeDown = {"begin", "setOpState"};

}  // namespace

TEST_CASE("after a call that was not answered the wake ends in a restart, and the boot after it makes two library calls: the start and the take-down") {
  WakeBench bench;
  (void)wakeWithAnUnansweredCall(bench);
  sim::ModemLibrary& library = bench.world.modem.library;

  // The wake: everything it always did, and then the restart in place of the sleep.
  CHECK(bench.v().sleeper.sleeps == 0);
  CHECK(bench.world.modem_line.pulses == 1);
  CHECK(bench.world.modem.last_way_down == WayDown::kLineAlready);
  CHECK(library.reached_after_unanswered == 0);
  const std::string after_wake = bench.v().runLine("journal");
  CHECK(has(after_wake, "getSIMState"));

  // The boot after it. What reaches the library is counted by the library's own log - the
  // door's, which is every call there is (rail R26) - and it is these two and no other.
  const std::size_t reached_before = library.reached.size();
  const std::size_t radio_before = bench.world.rak.requests.size();
  const std::size_t server_before = bench.world.http.server.requests.size();
  const int not_asked_before = library.not_asked;
  const SleepResult slept = bench.putDownBoot();

  CHECK(reachedSince(bench, reached_before) == kStartAndTakeDown);
  CHECK(library.not_asked == not_asked_before);
  CHECK(library.reached_after_unanswered == 0);
  CHECK(bench.world.modem.last_way_down == WayDown::kStartAndAsk);
  CHECK(bench.world.modem.take_downs == 2);  // the wake before the two, and this boot
  CHECK_FALSE(bench.world.modem.radioOn());
  // Nothing else: no frame to the radio, no request to a server, no pulse of the line by us.
  CHECK(bench.world.rak.requests.size() == radio_before);
  CHECK(bench.world.http.server.requests.size() == server_before);
  CHECK(bench.world.modem_line.pulses == 1);
  // And then the sleep, with no restart of its own.
  CHECK(slept.slept());
  CHECK(bench.v().sleeper.sleeps == 1);
  CHECK(bench.v().restart.asked == 0);
  // Who asked for the restart this boot followed is said like any other.
  CHECK(bench.v().health.thisBoot().requested == Restart::kModemPutDown);
  CHECK(std::string(core::health::name(Restart::kModemPutDown)) ==
        "to put the modem down by a call, before the sleep");

  // One line in the journal says it.
  const std::vector<PutDownPayload> entries = putDownEntries(bench);
  REQUIRE(entries.size() == 1);
  CHECK(entries[0].how == PutDownHow::kAsked);
  CHECK(entries[0].call == core::uplink::kCallNone);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "its modem had been reset by its line; one boot more to put it down by a call"));
  CHECK(has(journal, "the library started and the take-down asked, in "));

  // The wake after it is an ordinary one, from deep sleep, and its modem answers.
  library.unanswered = nullptr;
  const Pass& next = bench.oneWake();
  CHECK(next.outcomeOf(Step::kUplink) == Outcome::kDone);
  CHECK(next.ending == Ending::kSlept);
  CHECK(bench.put_down_boots == 1);
  CHECK(bench.world.modem_line.pulses == 1);
}

TEST_CASE("the boot that puts the modem down sleeps what was left of the wake's sleep, to the second") {
  SUBCASE("the modem's start takes four seconds") {
    WakeBench bench;
    const std::uint32_t owed_s = wakeWithAnUnansweredCall(bench);
    REQUIRE(owed_s > 60);
    const std::uint64_t restarted_at = bench.world.clock.nowMs();
    const SleepResult slept = bench.putDownBoot();
    const std::uint64_t took_ms = bench.world.clock.nowMs() - restarted_at - slept.seconds * 1000ull;
    const std::uint32_t took_s = static_cast<std::uint32_t>((took_ms + 500) / 1000);
    CHECK(took_s >= 4);
    CHECK(slept.interval_s == owed_s);
    CHECK(slept.seconds == owed_s - took_s);
    REQUIRE(bench.v().sleeper.sleeps == 1);
    CHECK(bench.v().sleeper.last().seconds == owed_s - took_s);
    // So the wake after it begins when the wake's own sleep would have ended it, to the second.
    const std::uint64_t woke_at = bench.world.clock.nowMs();
    const std::uint64_t due_at = restarted_at + owed_s * 1000ull;
    const std::uint64_t off = woke_at > due_at ? woke_at - due_at : due_at - woke_at;
    CHECK(off <= 500);
    // The journal's line carries the three figures.
    const std::vector<PutDownPayload> entries = putDownEntries(bench);
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].owed_s == owed_s);
    CHECK(entries[0].slept_s == owed_s - took_s);
    CHECK(entries[0].took_s == took_s);
    // And the wake after it reads the sleep it followed as what was slept.
    bench.world.modem.library.unanswered = nullptr;
    (void)bench.oneWake();
    CHECK(bench.v().duty->reason().lastSleepAskedS() == owed_s - took_s);
  }
  SUBCASE("a start that takes thirty-seven seconds and a bit") {
    WakeBench bench;
    const std::uint32_t owed_s = wakeWithAnUnansweredCall(bench);
    bench.world.modem.reset_cost_ms = 37400;
    const std::uint64_t restarted_at = bench.world.clock.nowMs();
    const SleepResult slept = bench.putDownBoot();
    const std::uint64_t took_ms = bench.world.clock.nowMs() - restarted_at - slept.seconds * 1000ull;
    CHECK(took_ms >= 37400);
    CHECK(slept.seconds == owed_s - static_cast<std::uint32_t>((took_ms + 500) / 1000));
    const std::uint64_t woke_at = bench.world.clock.nowMs();
    const std::uint64_t due_at = restarted_at + owed_s * 1000ull;
    const std::uint64_t off = woke_at > due_at ? woke_at - due_at : due_at - woke_at;
    CHECK(off <= 500);
  }
  SUBCASE("a sleep a person typed for ten seconds, and a boot that outlasts it: one second") {
    WakeBench bench;
    bench.modemWorks();
    REQUIRE(bench.oneWake().ending == Ending::kSlept);
    bench.world.modem.library.unanswered = "getSIMState";
    bench.boot();
    bench.v().begin();
    (void)bench.v().runLine("lte up");
    REQUIRE(bench.v().uplink.unanswered() != nullptr);
    const std::string said = bench.v().runLine("sleep 10");
    INFO(said);
    CHECK(has(said, "a modem call was not answered in this boot: the board restarts first"));
    CHECK(has(said, "restarting, not asleep yet"));
    CHECK(bench.v().restart.asked == 1);
    CHECK(bench.v().sleeper.sleeps == 0);
    REQUIRE(bench.putDownOwed());
    bench.world.modem.reset_cost_ms = 12000;
    const SleepResult slept = bench.putDownBoot();
    CHECK(slept.interval_s == 10);
    CHECK(slept.seconds == 1);
    CHECK(bench.v().sleeper.last().seconds == 1);
  }
}

TEST_CASE("the boot that puts the modem down is no wake: the wake's number, the list of wakes and the counters are what the wake left") {
  WakeBench bench;
  (void)wakeWithAnUnansweredCall(bench);
  const core::cycle::WakeReason& wake = bench.v().duty->reason();
  const std::uint32_t number = wake.info().wakes;
  const std::size_t listed = wake.count();
  std::vector<core::cycle::WakeEntry> list;
  for (std::size_t i = 0; i < listed; ++i) list.push_back(wake.at(i));
  const core::cycle::WakeTotals totals = bench.v().wake_counters.totals();
  const std::uint32_t sum = totals.timer + totals.radio + totals.spurious + totals.silent + totals.midway;

  (void)bench.putDownBoot();
  const core::cycle::WakeReason& after = bench.v().duty->reason();
  CHECK(after.putDownBoot());
  CHECK(after.info().wakes == number);
  CHECK(after.info().wake == core::cycle::Wake::kTimer);  // the wake it belongs to
  REQUIRE(after.count() == listed);
  for (std::size_t i = 0; i < listed; ++i) {
    INFO(i);
    CHECK(std::memcmp(&after.at(i), &list[i], sizeof(core::cycle::WakeEntry)) == 0);
  }
  // `wake` at that boot's console says the same number.
  const std::string said = bench.v().runLine("wake");
  INFO(said);

  // And the wake after it is the next one: one more in the number, one more in the list (which
  // holds ten), one more timer wake in the counters - and not two of any.
  bench.world.modem.library.unanswered = nullptr;
  const Pass& next = bench.oneWake();
  CHECK(next.wakes == number + 1);
  CHECK(bench.v().duty->reason().info().wakes == number + 1);
  const core::cycle::WakeTotals now = bench.v().wake_counters.totals();
  CHECK(now.timer == totals.timer + 1);
  CHECK(now.timer + now.radio + now.spurious + now.silent + now.midway == sum + 1);
  CHECK(now.midway == totals.midway);  // and it is not read as a wake that was cut short
  CHECK(bench.v().duty->reason().info().wake == core::cycle::Wake::kTimer);
}

TEST_CASE("the take-down is not answered in the boot that puts the modem down: no second restart, the line pulsed once, and the sleep") {
  SUBCASE("the take-down") {
    WakeBench bench;
    const std::uint32_t owed_s = wakeWithAnUnansweredCall(bench);
    sim::ModemLibrary& library = bench.world.modem.library;
    library.take_down_unanswered = true;
    const std::size_t reached_before = library.reached.size();
    const SleepResult slept = bench.putDownBoot();

    CHECK(reachedSince(bench, reached_before) == kStartAndTakeDown);
    CHECK(library.reached_after_unanswered == 0);
    CHECK(bench.world.modem_line.pulses == 2);  // the wake's, and this boot's: once each
    CHECK(bench.v().restart.asked == 0);
    CHECK(slept.slept());
    CHECK_FALSE(slept.put_down_restart);
    CHECK(bench.v().sleeper.sleeps == 1);
    CHECK(slept.seconds < owed_s);
    CHECK(bench.v().duty->reason().putDown() == PutDown::kRunning);

    const std::vector<PutDownPayload> entries = putDownEntries(bench);
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].how == PutDownHow::kNotAnswered);
    CHECK(entries[0].call == core::uplink::callNumber("setOpState"));
    const std::string journal = bench.v().runLine("journal");
    INFO(journal);
    CHECK(has(journal, "`setOpState` was not answered: the line once more, and no second restart"));

    // The wake from that sleep is an ordinary one, and may end in a restart of its own: there
    // was a sleep between the two.
    library.take_down_unanswered = false;
    const Pass& next = bench.oneWake();
    CHECK(next.ending == Ending::kPutDown);  // `getSIMState` is still not answered
    CHECK(bench.put_down_boots == 1);
  }
  SUBCASE("the start") {
    WakeBench bench;
    (void)wakeWithAnUnansweredCall(bench, "begin");
    sim::ModemLibrary& library = bench.world.modem.library;
    const std::size_t reached_before = library.reached.size();
    const SleepResult slept = bench.putDownBoot();
    const std::vector<std::string> only = {"begin"};
    CHECK(reachedSince(bench, reached_before) == only);
    CHECK(library.reached_after_unanswered == 0);
    CHECK(bench.world.modem_line.pulses == 2);
    CHECK(bench.v().restart.asked == 0);
    CHECK(slept.slept());
    const std::vector<PutDownPayload> entries = putDownEntries(bench);
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].how == PutDownHow::kNotAnswered);
    CHECK(entries[0].call == core::uplink::callNumber("begin"));
  }
  SUBCASE("a line that will not take the pulse either") {
    WakeBench bench;
    (void)wakeWithAnUnansweredCall(bench);
    bench.world.modem.library.take_down_unanswered = true;
    bench.world.modem_line.refuse = true;
    const SleepResult slept = bench.putDownBoot();
    CHECK(bench.v().restart.asked == 0);
    CHECK(slept.slept());
  }
}

TEST_CASE("a loop of restarts cannot be made: one boot to put the modem down for one wake, whatever ends it") {
  SUBCASE("that boot is ended inside its take-down: the wake after it takes no restart for its modem") {
    WakeBench bench;
    (void)wakeWithAnUnansweredCall(bench);
    sim::ModemLibrary& library = bench.world.modem.library;
    // The take-down goes out and never comes back: the second task ends the boot at the call's
    // ceiling (core/cycle/wake_watch.h), as it would any boot.
    library.take_down_stuck = true;
    REQUIRE(bench.putDownBootEndedByARestart());
    CHECK(bench.v().sleeper.sleeps == 0);
    CHECK(library.stayed_out == 1);
    CHECK_FALSE(bench.putDownOwed());
    CHECK(bench.v().duty->reason().putDown() == PutDown::kRunning);

    // The boot after: a wake like any other after a restart - and its modem does not answer
    // either. It sleeps. No restart.
    library.take_down_stuck = false;
    bench.bootAfterRestart();
    CHECK_FALSE(bench.v().duty->putDownBoot());
    CHECK(bench.v().duty->reason().putDown() == PutDown::kLost);
    const Pass& pass = bench.v().run();
    CHECK(bench.world.modem.library.left_unanswered == 2);
    CHECK(pass.ending == Ending::kSlept);
    CHECK(bench.v().sleeper.sleeps == 1);
    CHECK(bench.v().restart.asked == 0);
    CHECK(bench.world.modem.last_way_down == WayDown::kLineAlready);
    // It says what it found.
    const std::vector<PutDownPayload> entries = putDownEntries(bench);
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].how == PutDownHow::kLost);
    const std::string journal = bench.v().runLine("journal");
    INFO(journal);
    CHECK(has(journal, "the boot before it was to put the modem down by a call and did not reach its sleep"));
    CHECK(has(journal, "one such boot for one wake: this wake takes no restart for its modem"));

    // A crash in that wake changes nothing either: the boot after it is still not one.
    bench.boot(WokeBy::kNotFromSleep, ResetReason::kPanic);
    bench.v().begin();
    CHECK(bench.v().duty->reason().putDown() == PutDown::kLost);
    CHECK(bench.v().run().ending == Ending::kSlept);
    CHECK(bench.v().restart.asked == 0);
    CHECK(putDownEntries(bench).size() == 1);  // said once

    // And the wake from that sleep starts again from nothing owed.
    const Pass& next = bench.oneWake();
    CHECK(next.ending == Ending::kPutDown);
    CHECK(bench.v().restart.asked == 1);
  }
  SUBCASE("the record, boot by boot: the restart is taken from `none` alone, and only a wake from deep sleep gets back to it") {
    WakeBench bench;
    bench.modemWorks();
    (void)bench.oneWake();
    core::health::BootRecord from_sleep{};
    from_sleep.reason = ResetReason::kDeepSleepWake;
    const ResetReason others[] = {ResetReason::kSoftware, ResetReason::kPanic,
                                  ResetReason::kWatchdog, ResetReason::kPowerOn,
                                  ResetReason::kBrownout, ResetReason::kResetPin};
    for (const ResetReason other : others) {
      INFO(static_cast<int>(other));
      core::health::BootRecord not_from_sleep{};
      not_from_sleep.reason = other;
      // A wake from deep sleep: nothing owed, and it may take the restart.
      {
        core::cycle::WakeReason wake(bench.world.retained, bench.world.clock);
        CHECK_FALSE(wake.beginPutDown(from_sleep, false));
        wake.begin(from_sleep, WokeBy::kTimer, false, nullptr);
        CHECK(wake.putDown() == PutDown::kNone);
        REQUIRE(wake.mayRestartToPutDown());
        wake.endingInSleep(40, 3600);
        wake.restartingToPutDown(false);
        CHECK(wake.putDown() == PutDown::kOwed);
        CHECK_FALSE(wake.mayRestartToPutDown());
      }
      // The boot after is the one, whatever sort of reset it reads itself as - other than a
      // power-on or a brown-out, which lose the record and with it the word.
      bool taken = false;
      {
        core::cycle::WakeReason one(bench.world.retained, bench.world.clock);
        taken = one.beginPutDown(not_from_sleep, false);
        if (taken) {
          CHECK(one.putDown() == PutDown::kRunning);
          CHECK(one.putDownBoot());
          CHECK_FALSE(one.mayRestartToPutDown());
          CHECK(one.lastSleepAskedS() == 3600);
        } else {
          one.begin(not_from_sleep, WokeBy::kNotFromSleep, false, nullptr);
          CHECK_FALSE(one.mayRestartToPutDown());
        }
      }
      CHECK(taken);
      // Any number of boots that are not wakes from deep sleep after it: never that boot again,
      // and never the restart.
      for (int i = 0; i < 4; ++i) {
        core::cycle::WakeReason lost(bench.world.retained, bench.world.clock);
        CHECK_FALSE(lost.beginPutDown(not_from_sleep, false));
        lost.begin(not_from_sleep, WokeBy::kNotFromSleep, false, nullptr);
        CHECK(lost.putDown() == PutDown::kLost);
        CHECK_FALSE(lost.putDownBoot());
        CHECK_FALSE(lost.mayRestartToPutDown());
      }
      // A wake from deep sleep, and it is as it was.
      {
        core::cycle::WakeReason wake(bench.world.retained, bench.world.clock);
        CHECK_FALSE(wake.beginPutDown(from_sleep, false));
        wake.begin(from_sleep, WokeBy::kTimer, false, nullptr);
        CHECK(wake.putDown() == PutDown::kNone);
        CHECK(wake.mayRestartToPutDown());
      }
    }
    // A word that is owed and a boot that is a wake from deep sleep - which no board reaches,
    // because nothing slept - is not that boot either: the sleep is what the word waits for.
    {
      core::cycle::WakeReason wake(bench.world.retained, bench.world.clock);
      wake.begin(from_sleep, WokeBy::kTimer, false, nullptr);
      wake.endingInSleep(40, 3600);
      wake.restartingToPutDown(true);
      core::cycle::WakeReason next(bench.world.retained, bench.world.clock);
      CHECK_FALSE(next.beginPutDown(from_sleep, false));
      next.begin(from_sleep, WokeBy::kTimer, false, nullptr);
      CHECK(next.putDown() == PutDown::kNone);
    }
  }
  SUBCASE("a modem that never answers again, for forty wakes: one restart a wake, and a sleep after every one") {
    WakeBench bench;
    bench.modemWorks();
    REQUIRE(bench.oneWake().ending == Ending::kSlept);
    sim::ModemLibrary& library = bench.world.modem.library;
    library.unanswered = "begin";
    int restarts = 0;
    int sleeps = 0;
    for (int wake = 0; wake < 40; ++wake) {
      const Pass& pass = bench.oneWake();
      REQUIRE(pass.ending == Ending::kPutDown);
      restarts += bench.v().restart.asked;
      REQUIRE(bench.v().sleeper.sleeps == 0);
      const SleepResult slept = bench.putDownBoot();
      restarts += bench.v().restart.asked;
      REQUIRE(slept.slept());
      sleeps += bench.v().sleeper.sleeps;
    }
    CHECK(restarts == 40);
    CHECK(sleeps == 40);
    CHECK(bench.put_down_boots == 40);
    CHECK(library.reached_after_unanswered == 0);
  }
}

// -- the table of ways down (core/uplink/modem_calls.h), a test to a row --------------------------

TEST_CASE("the ways down, row 1: the library was started and may be asked - by its answer") {
  WakeBench bench;
  bench.modemWorks();
  const Pass& pass = bench.oneWake();
  CHECK(pass.ending == Ending::kSlept);
  CHECK(bench.world.modem.last_way_down == WayDown::kAsk);
  CHECK(bench.world.modem.take_downs == 1);
  CHECK(bench.world.modem_line.pulses == 0);
  CHECK(bench.world.modem.library.reached.back() == "setOpState");
  CHECK_FALSE(bench.world.modem.radioOn());
}

TEST_CASE("the ways down, row 2: never started, in a wake from deep sleep - nothing") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.rak.battery_mv = 3300;  // `critical`: the wake leaves the modem alone
  const Pass& pass = bench.oneWake();
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
  CHECK(pass.ending == Ending::kSlept);
  CHECK(bench.world.modem.last_way_down == WayDown::kNothing);
  CHECK(bench.world.modem.library.reached.empty());
  CHECK(bench.world.modem_line.pulses == 0);
}

TEST_CASE("the ways down, row 3: never started, in a boot that is not a wake from deep sleep - started and asked, in that boot") {
  const ResetReason resets[] = {ResetReason::kPowerOn, ResetReason::kPanic, ResetReason::kSoftware,
                                ResetReason::kWatchdog};
  for (const ResetReason reset : resets) {
    INFO(static_cast<int>(reset));
    WakeBench bench;
    bench.modemWorks();
    // The life before left the modem up and registered, and was cut short.
    bench.boot();
    bench.v().begin();
    REQUIRE(bench.v().uplink.bringUp(bench.v().clock.nowMs() + 60000).up);
    REQUIRE(bench.world.modem.radioOn());
    const std::size_t reached_before = bench.world.modem.library.reached.size();
    bench.world.rak.battery_mv = 3300;
    bench.boot(WokeBy::kNotFromSleep, reset);
    bench.v().begin();
    const Pass& pass = bench.v().run();
    CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
    CHECK(bench.world.modem.last_way_down == WayDown::kStartAndAsk);
    CHECK(reachedSince(bench, reached_before) == kStartAndTakeDown);
    CHECK(bench.world.modem_line.pulses == 0);
    CHECK_FALSE(bench.world.modem.radioOn());
    // The same boot: it sleeps, and no restart was needed for it.
    CHECK(pass.ending == Ending::kSlept);
    CHECK(bench.v().sleeper.sleeps == 1);
    CHECK(bench.v().restart.asked == 0);
    CHECK(putDownEntries(bench).empty());
  }
}

TEST_CASE("the ways down, row 4: a call of this boot was not answered - the line already, and the sleep put off by one restart") {
  WakeBench bench;
  (void)wakeWithAnUnansweredCall(bench, "definePDPContext");
  CHECK(bench.world.modem.last_way_down == WayDown::kLineAlready);
  CHECK(bench.world.modem_line.pulses == 1);
  CHECK(bench.world.modem.take_downs == 1);  // the wake before's: nothing was asked in this one
  CHECK(bench.v().sleeper.sleeps == 0);
  CHECK(bench.v().restart.asked == 1);
  // The take-down of rows 1 and 3 going unanswered is this row too.
  SUBCASE("row 1's take-down") {
    WakeBench other;
    other.modemWorks();
    other.world.modem.library.take_down_unanswered = true;
    const Pass& pass = other.oneWake();
    CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kDone);
    CHECK(pass.ending == Ending::kPutDown);
    CHECK(other.world.modem_line.pulses == 1);
  }
  SUBCASE("row 3's take-down") {
    WakeBench other;
    other.modemWorks();
    other.world.rak.battery_mv = 3300;
    other.world.modem.library.take_down_unanswered = true;
    const Pass& pass = other.firstWake();
    CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
    CHECK(other.world.modem.last_way_down == WayDown::kStartAndAsk);
    CHECK(pass.ending == Ending::kPutDown);
    CHECK(other.world.modem_line.pulses == 1);
  }
}

TEST_CASE("the ways down, row 5: asking failed in the boot that only puts the modem down, or that boot was lost - the line already, and the sleep") {
  SUBCASE("in the boot that only puts the modem down") {
    WakeBench bench;
    (void)wakeWithAnUnansweredCall(bench);
    bench.world.modem.library.take_down_unanswered = true;
    const SleepResult slept = bench.putDownBoot();
    CHECK(slept.slept());
    CHECK(bench.v().restart.asked == 0);
    CHECK(bench.v().modem_calls.wayDown(true) == WayDown::kLineAlready);
    CHECK(bench.world.modem_line.pulses == 2);
  }
  SUBCASE("in the boot after one that did not reach its sleep") {
    WakeBench bench;
    (void)wakeWithAnUnansweredCall(bench);
    bench.world.modem.library.take_down_stuck = true;
    REQUIRE(bench.putDownBootEndedByARestart());
    bench.world.modem.library.take_down_stuck = false;
    bench.bootAfterRestart();
    const Pass& pass = bench.v().run();
    CHECK(pass.ending == Ending::kSlept);
    CHECK(bench.world.modem.last_way_down == WayDown::kLineAlready);
    CHECK(bench.v().restart.asked == 0);
  }
}

TEST_CASE("the ways down, row 6: never started, and the modem must not be asked - by the line") {
  WakeBench bench;
  bench.modemWorks();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  sim::ModemLibrary& library = bench.world.modem.library;
  // Two boots in a row ended from outside, inside a call that never returned (task p24-02).
  library.take_down_stuck = true;
  REQUIRE(bench.wakeEndedByARestart());
  REQUIRE(bench.wakeEndedByARestart(WokeBy::kNotFromSleep, ResetReason::kSoftware));
  const std::size_t reached_before = library.reached.size();
  const int pulses_before = bench.world.modem_line.pulses;
  bench.bootAfterRestart();
  const Pass& pass = bench.v().run();
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
  CHECK(bench.v().modem_calls.mustNotBeAsked());
  // Not one call: the take-down that hung twice is not tried a third time.
  CHECK(library.reached.size() == reached_before);
  CHECK(library.stayed_out == 2);
  CHECK(bench.world.modem.last_way_down == WayDown::kByLine);
  CHECK(bench.world.modem_line.pulses == pulses_before + 1);
  // And it sleeps: no call of this boot went unanswered, so there is no restart to take.
  CHECK(pass.ending == Ending::kSlept);
  CHECK(bench.v().restart.asked == 0);
  CHECK(putDownEntries(bench).empty());
}

// -- bounded and watched ------------------------------------------------------------------------

TEST_CASE("the bound of the boot that puts the modem down is the ceilings of its two calls and half a minute, and the chip's watchdog is a minute behind it") {
  const std::uint32_t begin_ms = core::uplink::callCeilingMs(core::uplink::callNumber("begin"));
  const std::uint32_t take_down_ms =
      core::uplink::callCeilingMs(core::uplink::callNumber("setOpState"));
  CHECK(begin_ms == 105000);
  CHECK(take_down_ms == 45000);
  CHECK(core::cycle::kPutDownBoundMs == begin_ms + take_down_ms + core::cycle::kPutDownMarginMs);
  CHECK(core::cycle::kPutDownBoundMs == 180000);
  // Under an ordinary wake's, which did not move.
  CHECK(core::cycle::kPutDownBoundMs < core::cycle::kWakeBoundMs);

  WakeBench bench;
  (void)wakeWithAnUnansweredCall(bench);
  const int arms_before = bench.world.chip_watchdog.arms;
  (void)bench.putDownBoot();
  // The guard armed with that bound tells the chip's watchdog the bound and a minute, as it does
  // for a wake - which is where the figure is read back: a guard that is disarmed, as this one is
  // once the sleep was taken, answers with a wake's.
  CHECK(bench.world.chip_watchdog.arms == arms_before + 1);
  CHECK(bench.world.chip_watchdog.timeout_ms ==
        core::cycle::kPutDownBoundMs + core::cycle::kChipMarginMs);
  // Off before the sleep, as before any sleep.
  CHECK_FALSE(bench.world.chip_watchdog.on);
}

TEST_CASE("a take-down that never returns in the boot that puts the modem down is ended by the second task at the call's ceiling") {
  WakeBench bench;
  (void)wakeWithAnUnansweredCall(bench);
  bench.world.modem.library.take_down_stuck = true;
  const std::uint64_t began = bench.world.clock.nowMs();
  REQUIRE(bench.putDownBootEndedByARestart());
  const std::uint64_t lasted = bench.world.clock.nowMs() - began;
  // The start's four seconds and the take-down's ceiling: well inside the boot's own bound.
  CHECK(lasted >= 45000);
  CHECK(lasted < core::cycle::kPutDownBoundMs);
  CHECK(bench.v().health.thisBoot().requested == Restart::kModemPutDown);
  // What the boot after reads: a call that never returned, as after any boot.
  bench.world.modem.library.take_down_stuck = false;
  bench.world.modem.library.unanswered = nullptr;
  bench.bootAfterRestart();
  CHECK(bench.v().health.thisBoot().requested == Restart::kModemCallStuck);
  CHECK(bench.v().run().ending == Ending::kSlept);
}

TEST_CASE("no bound of an ordinary wake moved for the boot that puts the modem down") {
  CHECK(core::cycle::kWakeBoundMs == 5u * 60 * 1000);
  CHECK(core::cycle::kChipMarginMs == 60u * 1000);
  WakeBench bench;
  bench.modemWorks();
  bench.boot();
  bench.v().begin();
  CHECK(bench.v().duty->guard().bound() == core::cycle::kWakeBoundMs);
  CHECK(bench.world.chip_watchdog.timeout_ms == core::cycle::kWakeBoundMs + core::cycle::kChipMarginMs);
  // And a wake that ends in the restart was an ordinary wake up to there: inside its budget.
  bench.world.modem.library.unanswered = "getSIMState";
  const Pass& pass = bench.v().run();
  CHECK(pass.ending == Ending::kPutDown);
  CHECK(pass.spent_ms - pass.outside_ms <= core::cycle::kWakeBudgetMs);
}

// -- a cable, and the radio's line ----------------------------------------------------------------

TEST_CASE("a cable changes nothing: the boot that puts the modem down runs and sleeps under a USB host") {
  WakeBench bench;
  (void)wakeWithAnUnansweredCall(bench);
  bench.world.usb = true;
  const std::size_t reached_before = bench.world.modem.library.reached.size();
  const SleepResult slept = bench.putDownBoot();
  CHECK(reachedSince(bench, reached_before) == kStartAndTakeDown);
  CHECK(slept.slept());
  CHECK(bench.v().sleeper.sleeps == 1);
}

TEST_CASE("the sleep after the boot that puts the modem down is armed as the wake's would have been") {
  WakeBench bench;
  (void)wakeWithAnUnansweredCall(bench);
  const bool armed = bench.v().duty->sleeper().last().radio_line_armed;
  const SleepResult slept = bench.putDownBoot();
  CHECK(slept.radio_line_armed == armed);
  REQUIRE(bench.v().sleeper.sleeps == 1);
  CHECK(bench.v().sleeper.last().radio_line == armed);
}

// -- the journal's line ---------------------------------------------------------------------------

TEST_CASE("the journal's line of a modem put down reads back, reads as nothing else, and fits a console line") {
  PutDownPayload p;
  p.how = PutDownHow::kNotAnswered;
  p.call = core::uplink::callNumber("setOpState");
  p.took_s = 49;
  p.wakes = 4000000000u;
  p.owed_s = 86400;
  p.slept_s = 86351;
  std::uint8_t bytes[core::cycle::kPutDownPayloadBytes];
  core::cycle::encodePutDown(p, bytes);
  core::update::Entry e{};
  e.kind = core::update::kind::kModemPutDown;
  e.size = core::cycle::kPutDownPayloadBytes;
  std::memcpy(e.payload, bytes, sizeof bytes);
  PutDownPayload back;
  REQUIRE(core::cycle::decodePutDown(e, &back));
  CHECK(back.how == p.how);
  CHECK(back.call == p.call);
  CHECK(back.took_s == p.took_s);
  CHECK(back.wakes == p.wakes);
  CHECK(back.owed_s == p.owed_s);
  CHECK(back.slept_s == p.slept_s);

  // Another kind, or another length, is not one of these.
  core::update::Entry other = e;
  other.kind = core::update::kind::kModemUnanswered;
  CHECK_FALSE(core::cycle::decodePutDown(other, &back));
  other = e;
  other.size = core::cycle::kPutDownPayloadBytes - 1;
  CHECK_FALSE(core::cycle::decodePutDown(other, &back));

  // Every way it reads, at its longest: two sentences, each inside a console line of 200 bytes.
  const PutDownHow hows[] = {PutDownHow::kAsked, PutDownHow::kNotAnswered, PutDownHow::kLost};
  for (const PutDownHow how : hows) {
    p.how = how;
    p.took_s = 65535;
    p.owed_s = 4294967295u;
    p.slept_s = 4294967295u;
    p.call = core::uplink::callNumber("definePDPContext");
    char first[200] = {};
    char second[200] = {};
    core::cycle::describePutDown(p, first, sizeof first, second, sizeof second);
    INFO(first);
    INFO(second);
    CHECK(std::strlen(first) > 20);
    CHECK(std::strlen(second) > 20);
    CHECK(std::strlen(first) < 180);
    CHECK(std::strlen(second) < 180);
  }
  p.how = PutDownHow::kAsked;
  p.wakes = 731;
  p.took_s = 5;
  p.owed_s = 3555;
  p.slept_s = 3550;
  char first[200] = {};
  char second[200] = {};
  core::cycle::describePutDown(p, first, sizeof first, second, sizeof second);
  CHECK(std::string(first) ==
        "wake 731: its modem had been reset by its line; one boot more to put it down by a call");
  CHECK(std::string(second) ==
        "the library started and the take-down asked, in 5 s; then asleep for the 3550 s left of 3555");
}
