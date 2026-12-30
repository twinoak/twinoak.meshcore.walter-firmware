// The chip's own watchdog under the bound (task p24-04, core/cycle/chip_watchdog.h).
//
// Tasks p24-01 and p24-02 end a wake that the firmware can still see is stuck. This is the layer
// for the day it cannot: armed with each wake's bound and a minute, told again only when the
// bound changes, off where the bound is held off and across the call that sleeps. The tests watch
// it through the seam (fakes/fake_chip_watchdog.h): what it was told, and when.
//
//   * through the guard alone: armed, raised and put back, off under a host and under `stay`;
//   * every sequence test_wake_guard.cpp runs, a second at a time, is in test_wake_watch.cpp -
//     where those sequences are written down - under the name the task gives it;
//   * whole wakes on the wake bench: off before the sleep, a sleep the chip refused, and a wake
//     nothing of the firmware ends;
//   * the boot after: a watchdog wake with words of its own, journalled and counted - and a
//     restart somebody asked for, which is not taken for it.
#include <doctest.h>

#include <string>
#include <vector>

#include "core/cycle/chip_watchdog.h"
#include "core/cycle/chip_watchdog_entry.h"
#include "core/cycle/wake_cycle.h"
#include "core/cycle/wake_guard.h"
#include "core/cycle/wake_reason.h"
#include "core/health/health.h"
#include "cycle_bench.h"
#include "fakes/capture.h"
#include "fakes/fake_chip_watchdog.h"
#include "fakes/fake_clock.h"
#include "fakes/fake_retained.h"
#include "wake_bench.h"

using bench::WakeBench;
using core::cycle::Ending;
using core::cycle::Guard;
using core::cycle::kChipLongestMs;
using core::cycle::kChipMarginMs;
using core::cycle::kRaisedBoundMax;
using core::cycle::kUsbGraceMs;
using core::cycle::kWakeBoundMs;
using core::cycle::Pass;
using core::cycle::Wake;
using core::cycle::WakeGuard;
using core::health::ResetReason;
using core::health::Restart;

namespace {

constexpr std::uint32_t kMin = 60u * 1000;

struct ChipBench {
  fakes::FakeClock clock;
  fakes::FakeRetained retained;
  fakes::FakeRestart restart;
  fakes::FakeChipWatchdog chip{clock};
  core::health::Health health{retained, clock};
  WakeGuard guard{clock, restart, health};

  ChipBench() {
    health.begin(ResetReason::kPowerOn, core::health::WakeCause::kNotFromSleep);
    guard.watchedByChip(&chip);
  }

  // The loop turning for `ms`, a tick every hundred milliseconds as main's does.
  bool run(std::uint32_t ms) {
    for (std::uint32_t at = 0; at < ms; at += 100) {
      if (guard.tick()) return true;
      clock.advance(100);
    }
    return guard.tick();
  }
};

bool has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

std::vector<core::cycle::ChipWatchdogPayload> chipEntries(WakeBench& bench) {
  std::vector<core::cycle::ChipWatchdogPayload> found;
  core::update::Cursor cursor;
  core::update::Entry e;
  bool more = bench.v().journal.first(&cursor, &e);
  while (more && found.size() < 1024) {
    core::cycle::ChipWatchdogPayload p;
    if (core::cycle::decodeChipWatchdog(e, &p)) found.push_back(p);
    more = bench.v().journal.previous(&cursor, &e);
  }
  return found;
}

}  // namespace

// -- through the seam ----------------------------------------------------------------------------

TEST_CASE("the chip's watchdog is armed with the wake, at the bound and a minute, and nothing feeds it") {
  ChipBench b;
  // A guard nobody armed tells the chip nothing: start-up left it off and it stays off.
  CHECK_FALSE(b.chip.on);
  CHECK(b.chip.arms == 0);
  CHECK(b.chip.offs == 0);
  CHECK_FALSE(b.run(10 * kMin));
  CHECK(b.chip.arms == 0);

  b.guard.arm();
  CHECK(b.chip.on);
  CHECK(b.guard.chipInForce());
  CHECK(b.chip.arms == 1);
  CHECK(b.chip.timeout_ms == kWakeBoundMs + kChipMarginMs);
  const std::uint64_t armed_at = b.clock.nowMs();
  CHECK(b.chip.deadline_ms == armed_at + kWakeBoundMs + kChipMarginMs);

  // Four minutes of the loop turning, ten ticks a second: 2 400 ticks, and the chip is told
  // nothing again. Nothing here is on a timer.
  CHECK_FALSE(b.run(4 * kMin));
  CHECK(b.chip.arms == 1);
  CHECK(b.chip.offs == 0);
  CHECK(b.chip.deadline_ms == armed_at + kWakeBoundMs + kChipMarginMs);
  // And the bound's own asker always comes first: a minute of the watchdog is left when the
  // guard ends the wake.
  CHECK(b.run(2 * kMin));
  CHECK(b.restart.asked == 1);
  CHECK(b.clock.nowMs() == armed_at + kWakeBoundMs);
  CHECK(b.chip.leftMs() == kChipMarginMs);
}

TEST_CASE("the chip's watchdog is raised and put back with the bound") {
  ChipBench b;
  b.guard.arm();
  const std::uint64_t armed_at = b.clock.nowMs();
  CHECK_FALSE(b.run(4 * kMin));

  // `allow()`: a machine needs 46 min 10 s. The watchdog counts from now and the bound from the
  // arming, so it is told what is left of the bound and the margin - and ends where the bound
  // and a minute end.
  const std::uint32_t allowed = 46u * kMin + 10000;
  b.guard.allow(allowed);
  CHECK(b.chip.arms == 2);
  CHECK(b.chip.timeout_ms == allowed - 4 * kMin + kChipMarginMs);
  CHECK(b.chip.deadline_ms == armed_at + allowed + kChipMarginMs);
  // Asked for the same again, or for less: the bound does not move and the chip is not told.
  b.guard.allow(allowed);
  b.guard.allow(kWakeBoundMs);
  CHECK(b.chip.arms == 2);

  // `raiseFor()` and `putBack()`: a command that returns puts the bound back, and the watchdog
  // with it.
  ChipBench c;
  c.guard.arm();
  const std::uint64_t c_armed_at = c.clock.nowMs();
  CHECK_FALSE(c.run(1 * kMin));
  const std::uint32_t was = c.guard.raiseFor(kRaisedBoundMax);
  CHECK(c.chip.arms == 2);
  CHECK(c.chip.deadline_ms == c_armed_at + kRaisedBoundMax + kChipMarginMs);
  // The longest it is ever told: seventy minutes and the margin, less what the wake has spent.
  CHECK(c.chip.timeout_ms == kChipLongestMs - 1 * kMin);
  CHECK_FALSE(c.run(2 * kMin));
  CHECK(c.chip.arms == 2);
  c.guard.putBack(was);
  CHECK(c.chip.arms == 3);
  CHECK(c.chip.on);
  CHECK(c.chip.deadline_ms == c_armed_at + kWakeBoundMs + kChipMarginMs);

  // And a wake armed again is timed from then, with the watchdog.
  c.clock.advance(1000);
  c.guard.arm();
  CHECK(c.chip.arms == 4);
  CHECK(c.chip.deadline_ms == c.clock.nowMs() + kWakeBoundMs + kChipMarginMs);
}

TEST_CASE("the chip's watchdog is off under a USB host and under `stay`, and on again after") {
  // A USB host: a person is at the console, and the bound ends nothing.
  ChipBench b;
  b.guard.arm();
  CHECK(b.chip.on);
  b.guard.usbHostIs(true);
  CHECK(b.guard.status().state == Guard::kUsbHost);
  CHECK_FALSE(b.chip.on);
  CHECK(b.chip.offs == 1);
  CHECK_FALSE(b.run(20 * kMin));
  CHECK_FALSE(b.chip.on);
  CHECK(b.chip.arms == 1);
  // The cable goes: the grace is still a person's, and it is still off.
  b.guard.usbHostIs(false);
  CHECK_FALSE(b.run(kUsbGraceMs - 1000));
  CHECK_FALSE(b.chip.on);
  // After the grace the bound applies again and the watchdog is in force with it - for the
  // margin, because that bound has long passed - and the guard ends the wake in the same tick.
  b.clock.advance(2000);
  CHECK(b.guard.tick());
  CHECK(b.chip.on);
  CHECK(b.chip.arms == 2);
  CHECK(b.chip.timeout_ms == kChipMarginMs);

  // A host that goes while the bound still has time left: what is left of it, and the margin.
  ChipBench e;
  e.guard.arm();
  const std::uint64_t e_armed_at = e.clock.nowMs();
  e.guard.usbHostIs(true);
  CHECK_FALSE(e.run(1 * kMin));
  e.guard.usbHostIs(false);
  CHECK_FALSE(e.run(kUsbGraceMs + 1000));
  CHECK(e.chip.on);
  CHECK(e.chip.deadline_ms == e_armed_at + kWakeBoundMs + kChipMarginMs);

  // `stay`: the bench, with no cable.
  ChipBench s;
  s.guard.arm();
  const std::uint64_t s_armed_at = s.clock.nowMs();
  s.guard.stayAwake(true);
  CHECK(s.guard.status().state == Guard::kStaying);
  CHECK_FALSE(s.chip.on);
  CHECK_FALSE(s.run(2 * kMin));
  CHECK_FALSE(s.chip.on);
  s.guard.stayAwake(false);
  CHECK(s.chip.on);
  CHECK(s.chip.deadline_ms == s_armed_at + kWakeBoundMs + kChipMarginMs);

  // And a disarmed guard - a wake that reached its sleep on the host, a person who took over.
  s.guard.disarm();
  CHECK_FALSE(s.chip.on);
  CHECK_FALSE(s.guard.chipInForce());
}

TEST_CASE("once the restart has been asked for the chip's watchdog is left as it was: a restart that does not restart") {
  ChipBench b;
  b.guard.arm();
  const std::uint64_t armed_at = b.clock.nowMs();
  CHECK(b.run(kWakeBoundMs + 1000));
  CHECK(b.restart.asked == 1);
  CHECK(b.guard.status().state == Guard::kOverrun);
  // On a board the restart does not return, and it takes the watchdog over for its own second.
  // Here it returned - which on a board is a restart that hung - and the watchdog is still
  // armed for the bound and a minute, never switched off and never told again.
  CHECK(b.chip.on);
  CHECK(b.chip.arms == 1);
  CHECK(b.chip.offs == 0);
  CHECK(b.chip.deadline_ms == armed_at + kWakeBoundMs + kChipMarginMs);
  CHECK_FALSE(b.run(30000));
  CHECK(b.chip.on);
  CHECK(b.chip.arms == 1);
  CHECK(b.chip.leftMs() > 0);
  b.clock.advance(kChipMarginMs);
  CHECK(b.chip.ranOut());
}

TEST_CASE("the chip's watchdog is off before the sleep, and in force again where the chip refused the sleep") {
  ChipBench b;
  b.guard.arm();
  const std::uint64_t armed_at = b.clock.nowMs();
  CHECK_FALSE(b.run(1 * kMin));
  b.guard.aboutToSleep();
  CHECK_FALSE(b.chip.on);
  CHECK(b.chip.offs == 1);
  // The guard is still armed - on a board nothing follows the call that sleeps - and a tick
  // between the two does not put the watchdog back.
  CHECK(b.guard.armed());
  CHECK_FALSE(b.guard.tick());
  CHECK_FALSE(b.chip.on);
  // The call that does not return, returned: in force again, at the bound and a minute.
  b.guard.sleepRefused();
  CHECK(b.chip.on);
  CHECK(b.chip.deadline_ms == armed_at + kWakeBoundMs + kChipMarginMs);
}

// -- whole wakes ---------------------------------------------------------------------------------

TEST_CASE("a whole wake: the chip's watchdog is armed by the boot, in force through the modem's way down, and off before the sleep") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.backend.answered();
  fakes::FakeChipWatchdog& chip = bench.world.chip_watchdog;
  // The fake sleeper holds every sleep of this bench to it (fakes/fake_sleeper.h): a sleep
  // entered with the watchdog armed fails the test in the sleep itself.
  const Pass& pass = bench.oneWake();
  REQUIRE(pass.ending == Ending::kSlept);
  CHECK(bench.v().sleeper.sleeps == 1);
  CHECK_FALSE(chip.on);
  CHECK(chip.fired == 0);
  // Armed at the boot and again where the pass arms the bound; and the last thing it was told
  // is *off*, after the modem was taken down and before the sleep.
  REQUIRE(chip.log.size() >= 2);
  CHECK(chip.log.front().on);
  CHECK(chip.log.front().timeout_ms == kWakeBoundMs + kChipMarginMs);
  CHECK_FALSE(chip.log.back().on);
  // Nothing fed it: it was told when the bound was armed and when it was raised, and a wake of
  // a few seconds raises it a handful of times at most - not once a second, not once a tick.
  CHECK(chip.arms <= 6);

  // The boot that follows a wake from sleep arms it again.
  bench.boot();
  CHECK_FALSE(chip.on);  // what a boot finds
  bench.v().begin();
  CHECK(chip.on);
  CHECK(chip.timeout_ms == kWakeBoundMs + kChipMarginMs);
  REQUIRE(bench.v().run().ending == Ending::kSlept);
  CHECK_FALSE(chip.on);
}

TEST_CASE("a sleep the chip refused leaves the chip's watchdog in force") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.backend.answered();
  bench.boot();
  bench.v().begin();
  bench.v().sleeper.refuse = true;
  const Pass& pass = bench.v().run();
  CHECK(pass.ending == Ending::kSleepRefused);
  // Still awake, so the bound still applies - and so does the watchdog under it.
  CHECK(bench.duty().guard().boundApplies());
  CHECK(bench.world.chip_watchdog.on);
  CHECK(bench.world.chip_watchdog.leftMs() ==
        bench.duty().guard().leftOfBoundMs() + kChipMarginMs);
}

TEST_CASE("nothing of the firmware answers: the chip's watchdog ends the wake a minute after its bound, and the boot after is a watchdog wake with its own words, journalled, wakesMidway one more") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.backend.answered();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  const std::uint32_t midway_before = bench.v().wake_counters.totals().midway;

  // The main task blocks in a call to the server - it ticks nothing - **and the second task is
  // dead with it**. Nothing of this firmware asks anything from here.
  bench.world.backend.hangsInCall("heartbeat");
  bench.world.backend.blocked = true;
  bench.boot();
  bench.v().begin();
  bench.world.second_task = nullptr;
  fakes::FakeChipWatchdog& chip = bench.world.chip_watchdog;
  chip.resets = true;
  const std::uint64_t began = bench.v().clock.nowMs();
  bool reset = false;
  try {
    (void)bench.v().run();
  } catch (const fakes::FakeChipWatchdog::Reset&) {
    reset = true;
  }
  chip.resets = false;
  REQUIRE(reset);
  CHECK(chip.fired == 1);
  // Nobody asked for a restart, and nothing slept.
  CHECK(bench.v().restart.asked == 0);
  CHECK_FALSE(bench.v().watch.ended());
  CHECK(bench.v().sleeper.sleeps == 0);
  // At the bound and a minute, within the second the bench's clock moves in.
  const std::uint64_t lasted = bench.v().clock.nowMs() - began;
  CHECK(lasted >= kWakeBoundMs + kChipMarginMs);
  CHECK(lasted < kWakeBoundMs + kChipMarginMs + 2000);

  // -- the boot after: the chip says its watchdog, and the record names nobody -----------------
  bench.world.backend.forget();
  bench.world.backend.answered();
  bench.boot(interfaces::WokeBy::kNotFromSleep, ResetReason::kChipWatchdog);
  bench.v().begin();
  CHECK(bench.v().health.thisBoot().reason == ResetReason::kChipWatchdog);
  CHECK(bench.v().health.thisBoot().requested == Restart::kNotRequested);
  CHECK(bench.duty().wake().wake == Wake::kWatchdog);
  CHECK(bench.duty().wake().chip_watchdog);
  CHECK(std::string(core::cycle::describe(bench.duty().wake())) ==
        "the chip's watchdog: nothing of this firmware answered");
  const Pass& pass = bench.v().run();
  CHECK(pass.reason == Wake::kWatchdog);
  // It is a wake: it reaches its sleep, with the watchdog off again.
  CHECK(pass.ending == Ending::kSlept);
  CHECK_FALSE(chip.on);
  // A fault, as every watchdog is: the interval policy lengthens the sleep after it.
  CHECK(bench.duty().wake().faults_in_a_row == 1);

  // Journalled, with its own words ...
  const std::vector<core::cycle::ChipWatchdogPayload> entries = chipEntries(bench);
  REQUIRE(entries.size() == 1);
  CHECK(entries[0].wakes == pass.wakes);
  CHECK(entries[0].step == 8);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "was ended by the chip's watchdog\n"));
  CHECK(has(journal, "nothing of this firmware answered: no task ended it at its bound; in step 8\n"));
  // ... beside the line every wake that did not reach sleep leaves, which says where it was.
  CHECK(has(journal, "the wake before did not reach sleep (watchdog)"));
  CHECK(has(journal, "the call out: `heartbeat`"));
  // ... counted, once ...
  CHECK(bench.v().wake_counters.totals().midway == midway_before + 1);
  // ... and said by `wake` and by `reboots`.
  const std::string wake = bench.v().runLine("wake");
  INFO(wake);
  CHECK(has(wake, "this wake: the chip's watchdog: nothing of this firmware answered\n"));
  const std::string reboots = bench.v().runLine("reboots");
  INFO(reboots);
  CHECK(has(reboots, "1. the chip's watchdog: nothing of this firmware answered - this boot"));

  // The wake after is a wake like any other, and says nothing of it again.
  const Pass& next = bench.oneWake();
  CHECK(next.reason == Wake::kTimer);
  CHECK(chipEntries(bench).size() == 1);
  CHECK(bench.v().wake_counters.totals().midway == midway_before + 1);
}

TEST_CASE("the chip's watchdog at a boot whose wake before had reached its sleep is still counted and journalled, with no step") {
  // The same watchdog is what ESP-IDF guards a boot with (core/cycle/chip_watchdog.h): a start
  // that hung before `app_main` reads as this reset too. No wake was in a step, so the line
  // about where a wake was is not written - and this one is.
  WakeBench bench;
  bench.modemWorks();
  bench.world.backend.answered();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  const std::uint32_t midway_before = bench.v().wake_counters.totals().midway;
  bench.boot(interfaces::WokeBy::kNotFromSleep, ResetReason::kChipWatchdog);
  bench.v().begin();
  const Pass& pass = bench.v().run();
  CHECK(pass.reason == Wake::kWatchdog);
  CHECK(pass.ending == Ending::kSlept);
  const std::vector<core::cycle::ChipWatchdogPayload> entries = chipEntries(bench);
  REQUIRE(entries.size() == 1);
  CHECK(entries[0].step == 0);
  CHECK(bench.midwayEntries().empty());
  CHECK(bench.v().wake_counters.totals().midway == midway_before + 1);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "nothing of this firmware answered: no task ended it at its bound\n"));
}

// -- a restart that was asked for is not taken for it --------------------------------------------

TEST_CASE("a `reboot` is not taken for the chip's watchdog: a restart that was asked for is a reset, whichever of the two finished it") {
  struct Case {
    Restart who;
    ResetReason chip_says;
    Wake wake;
  };
  // `esp_restart()` arms the chip's watchdog for one second to guard itself, so a restart that
  // was asked for reaches the next boot as a software reset or, where the software reset did
  // not happen, as that watchdog's. The record of who asked is the same record.
  const Case cases[] = {
      {Restart::kConsole, ResetReason::kSoftware, Wake::kReset},
      {Restart::kConsole, ResetReason::kChipWatchdog, Wake::kReset},
      {Restart::kSelfUpdateSwitch, ResetReason::kSoftware, Wake::kReset},
      {Restart::kSelfUpdateSwitch, ResetReason::kChipWatchdog, Wake::kReset},
      {Restart::kSelfUpdateRollback, ResetReason::kSoftware, Wake::kReset},
      {Restart::kSelfUpdateRollback, ResetReason::kChipWatchdog, Wake::kReset},
      // The bound's own restart and the second task's are a watchdog - this firmware's, and
      // with this firmware's words, not the chip's.
      {Restart::kWakeOverrun, ResetReason::kSoftware, Wake::kWatchdog},
      {Restart::kWakeOverrun, ResetReason::kChipWatchdog, Wake::kWatchdog},
      {Restart::kModemCallStuck, ResetReason::kSoftware, Wake::kWatchdog},
      {Restart::kModemCallStuck, ResetReason::kChipWatchdog, Wake::kWatchdog},
  };
  for (const Case& c : cases) {
    CAPTURE(static_cast<int>(c.who));
    CAPTURE(static_cast<int>(c.chip_says));
    bench::CycleBench b;
    b.boot(interfaces::WokeBy::kNotFromSleep, c.chip_says, c.who);
    b.v().begin();
    CHECK(b.v().health.thisBoot().reason == c.chip_says);
    CHECK(b.v().health.thisBoot().requested == c.who);
    CHECK(core::health::askedFor(b.v().health.thisBoot(), c.who));
    CHECK_FALSE(core::health::byChipWatchdog(b.v().health.thisBoot()));
    CHECK(b.wake().wake == c.wake);
    CHECK_FALSE(b.wake().chip_watchdog);
    CHECK(std::string(core::cycle::describe(b.wake())) ==
          std::string(core::cycle::describe(c.wake)));
  }

  // And with nobody's name in the record it is the chip's own: a watchdog, with its words.
  bench::CycleBench b;
  b.boot(interfaces::WokeBy::kNotFromSleep, ResetReason::kChipWatchdog);
  b.v().begin();
  CHECK(core::health::byChipWatchdog(b.v().health.thisBoot()));
  CHECK(b.wake().wake == Wake::kWatchdog);
  CHECK(b.wake().chip_watchdog);
  CHECK(b.wake().faults_in_a_row == 1);
  // The task watchdog's and the interrupt watchdog's are a watchdog too, and not this one.
  b.boot(interfaces::WokeBy::kNotFromSleep, ResetReason::kWatchdog);
  b.v().begin();
  CHECK(b.wake().wake == Wake::kWatchdog);
  CHECK_FALSE(b.wake().chip_watchdog);
  CHECK(std::string(core::cycle::describe(b.wake())) ==
        "a watchdog: the last wake did not reach sleep");
}

TEST_CASE("a `reboot` at the console and the boot after it: `reboots` names who asked where the chip's watchdog finished the restart") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.backend.answered();
  bench.boot(interfaces::WokeBy::kNotFromSleep, ResetReason::kChipWatchdog, Restart::kConsole);
  bench.v().begin();
  CHECK(bench.duty().wake().wake == Wake::kReset);
  const Pass& pass = bench.v().run();
  CHECK(pass.ending == Ending::kSlept);
  // Nothing journalled about a watchdog, and nothing counted.
  CHECK(chipEntries(bench).empty());
  CHECK(bench.v().wake_counters.totals().midway == 0);
  const std::string reboots = bench.v().runLine("reboots");
  INFO(reboots);
  CHECK(has(reboots, "1. the chip's watchdog (asked for on the console) - this boot"));
  CHECK_FALSE(has(reboots, "nothing of this firmware answered"));
}

// -- it fits -------------------------------------------------------------------------------------

TEST_CASE("seventy minutes and the margin fit the chip's watchdog, at the frequency it is counted with") {
  using core::cycle::chipFits;
  using core::cycle::chipTicks;
  using core::cycle::kChipTicksMax;
  using core::cycle::kSlowClockNominalHz;
  using core::cycle::slowClockHz;
  using core::cycle::slowClockHzToUse;

  CHECK(kChipLongestMs == 71u * kMin);
  CHECK(kChipMarginMs == 1u * kMin);
  // The static assertion's own figures (core/cycle/wake_guard.h): at four times nominal.
  CHECK(chipFits(kChipLongestMs, 4u * kSlowClockNominalHz));
  // At nominal the range is 8 h 46 min, and 71 minutes is 579 360 000 ticks of it.
  CHECK(chipTicks(kChipLongestMs, kSlowClockNominalHz) == 579360000ull);
  CHECK(kChipTicksMax / kSlowClockNominalHz == 31580u);
  CHECK(chipFits(31580u * 1000u, kSlowClockNominalHz));
  CHECK_FALSE(chipFits(31581u * 1000u, kSlowClockNominalHz));
  CHECK_FALSE(chipFits(kChipLongestMs, 0));
  // Rounded up: never sooner than asked.
  CHECK(chipTicks(1, 136000) == 136);
  CHECK(chipTicks(1, 136001) == 137);
  CHECK(chipTicks(0, 136000) == 0);

  // The calibration is the clock's period in microseconds, Q13.19: 136 kHz is 7.353 us.
  const std::uint32_t period_136k = static_cast<std::uint32_t>((1000000ull << 19) / 136000u);
  CHECK(slowClockHz(period_136k) >= 136000u);
  CHECK(slowClockHz(period_136k) <= 136001u);
  CHECK(slowClockHz(0) == 0);

  // The measured frequency is used upwards only, and not past twice nominal.
  CHECK(slowClockHzToUse(150000, 136000) == 150000);  // fast: counted as it is
  CHECK(slowClockHzToUse(136000, 136000) == 136000);
  CHECK(slowClockHzToUse(120000, 136000) == 136000);  // slow: nominal, and so a little late
  CHECK(slowClockHzToUse(0, 136000) == 136000);       // no measurement
  CHECK(slowClockHzToUse(272000, 136000) == 272000);
  CHECK(slowClockHzToUse(272001, 136000) == 136000);  // not this oscillator
  // So whatever was measured, the time-out is never counted with less than nominal - never
  // sooner on a clock that is what it says - and the longest one always fits.
  for (std::uint32_t measured = 0; measured <= 600000; measured += 1000) {
    const std::uint32_t hz = slowClockHzToUse(measured, kSlowClockNominalHz);
    CHECK(hz >= kSlowClockNominalHz);
    CHECK(chipFits(kChipLongestMs, hz));
  }
}

TEST_CASE("the chip's watchdog has a journal entry of its own, which reads back and reads as nothing else") {
  std::uint8_t bytes[core::cycle::kChipWatchdogPayloadBytes];
  core::cycle::encodeChipWatchdog(6, 723, 1766844683u, bytes);
  core::update::Entry e;
  e.kind = core::update::kind::kChipWatchdog;
  e.size = core::cycle::kChipWatchdogPayloadBytes;
  for (std::size_t i = 0; i < sizeof bytes; ++i) e.payload[i] = bytes[i];
  core::cycle::ChipWatchdogPayload p;
  REQUIRE(core::cycle::decodeChipWatchdog(e, &p));
  CHECK(p.step == 6);
  CHECK(p.wakes == 723);
  CHECK(p.at_epoch == 1766844683u);
  char first[120];
  char second[120];
  core::cycle::describeChipWatchdog(p, first, sizeof first, second, sizeof second);
  CHECK(std::string(first) == "the wake before wake 723 was ended by the chip's watchdog");
  CHECK(std::string(second) ==
        "nothing of this firmware answered: no task ended it at its bound; in step 6");
  // Another kind, or another size, is not one of these.
  e.kind = core::update::kind::kCallNeverReturned;
  CHECK_FALSE(core::cycle::decodeChipWatchdog(e, &p));
  e.kind = core::update::kind::kChipWatchdog;
  e.size = 12;
  CHECK_FALSE(core::cycle::decodeChipWatchdog(e, &p));
  CHECK_FALSE(core::cycle::decodeChipWatchdog(e, nullptr));
}

TEST_CASE("what the boot found of the chip's watchdog is one line in each of its four cases, inside its buffer") {
  interfaces::ChipWatchdogFound found;
  char line[core::cycle::kChipFoundLineMax];
  const auto said = [&] {
    core::cycle::describeChipFound(found, line, sizeof line);
    CHECK(std::string(line).size() + 1 < sizeof line);
    return std::string(line);
  };
  CHECK(said() == "the chip's watchdog: not tried in this boot");
  found.tried = true;
  CHECK(said() == "the chip's watchdog: not there (armed, it did not read back as armed): an emulator. "
                  "Only this firmware's own two askers end a wake here");
  // The widest figures there are.
  found.there = true;
  found.longest_s = found.nominal_hz = found.measured_hz = found.used_hz = 4294967295u;
  CHECK(said() == "WARNING: the chip's watchdog cannot count 4294967295 s at 4294967295 Hz: it is armed "
                  "for the longest it can and speaks early in a wake raised that far");
  found.fits = true;
  CHECK(said() == "the chip's watchdog: there; 4294967295 s (the longest bound and a minute) fits it at "
                  "4294967295 Hz (slow clock measured 4294967295 Hz, nominal 4294967295)");
}
