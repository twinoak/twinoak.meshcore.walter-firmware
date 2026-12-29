// A wake is ended from outside its own task (task p24-02, core/cycle/wake_watch.h).
//
// On 27 December 2026 the unit in service was awake for forty-six hours: its main task was inside
// a modem call that never returned, and the bound on a wake is asked by that task. These tests
// ask the two questions the way the second task does - `WakeWatch::ask()`, once a second, with
// **nothing of the main task turning** - and hold:
//
//   * the bound, by the same rule as `WakeGuard::tick()`: every sequence test_wake_guard.cpp runs
//     through `tick()` comes to the same verdict in the same second through the second asker;
//   * a raised bound is the bound: a wake allowed 46 min 10 s is not ended at five minutes;
//   * a USB host and `stay` hold the bound off and do **not** hold off a modem call past its
//     ceiling;
//   * a call that returns a second inside its ceiling ends nothing;
//   * what the main task tells is never read torn;
//   * and the second task has no way to flash.
//
// Whole wakes ended this way, and the boot after, are test_a_wake_ended_from_outside.cpp.
#include <doctest.h>

#include <atomic>
#include <cstdint>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "checks/no_allocation.h"
#include "core/cycle/wake_cycle.h"
#include "core/cycle/wake_guard.h"
#include "core/cycle/wake_watch.h"
#include "core/health/health.h"
#include "core/told.h"
#include "core/uplink/call_in_hand.h"
#include "core/uplink/modem_calls.h"
#include "fakes/capture.h"
#include "fakes/fake_chip_watchdog.h"
#include "fakes/fake_clock.h"
#include "fakes/fake_modem_reset.h"
#include "fakes/fake_pins.h"
#include "fakes/fake_retained.h"
#include "fakes/fake_sleeper.h"

using core::cycle::Asked;
using core::cycle::kRaisedBoundMax;
using core::cycle::kStayBoundMs;
using core::cycle::kUsbGraceMs;
using core::cycle::kWakeBoundMs;
using core::cycle::WakeGuard;
using core::cycle::WakeWatch;
using core::health::Restart;

namespace {

// A guard, the second asker beside it, and a rule for the modem's calls that tells it which call
// is out: what main/ builds, with fakes under it.
struct WatchBench {
  fakes::FakeClock clock;
  fakes::FakeRetained retained;
  fakes::FakeRestart restart;
  fakes::FakePins pins{clock};
  fakes::FakeSleeper port{clock, pins};
  fakes::FakeModemResetLine line;
  core::health::Health health{retained, clock};
  WakeGuard guard{clock, restart, health};
  WakeWatch watch{clock, restart, health, port};
  core::uplink::ModemCalls calls{line, clock, true};
  // The chip's own watchdog under both askers (task p24-04).
  fakes::FakeChipWatchdog chip{clock};

  WatchBench() {
    health.begin(core::health::ResetReason::kPowerOn, core::health::WakeCause::kNotFromSleep);
    guard.tellOutside(&watch.bound());
    guard.watchedByChip(&chip);
    calls.tellOutside(&watch.call());
  }

  // The second task for `ms`, asking once a second - and nothing else running. True when it
  // ended the wake; the clock is left at the second it did.
  bool seconds(std::uint32_t ms) {
    for (std::uint32_t at = 0; at < ms; at += 1000) {
      const Asked a = watch.ask();
      if (a == Asked::kModemCall || a == Asked::kBound) return true;
      clock.advance(1000);
    }
    const Asked a = watch.ask();
    return a == Asked::kModemCall || a == Asked::kBound;
  }

  // What the boot after reads.
  core::health::BootRecord bootAfter() {
    core::health::Health next(retained, clock);
    next.begin(core::health::ResetReason::kSoftware, core::health::WakeCause::kNotFromSleep);
    return next.thisBoot();
  }
};

// -- the same sequence through either asker ------------------------------------------------------

struct Op {
  char what;  // a arm, d disarm, u a host on the port, n none, s stay, o stay off, l allow(arg),
              // r raiseFor(arg), p putBack(what r found), t `arg` ms pass
  std::uint32_t arg;
};

constexpr std::int64_t kNeverEnded = -1;

// Runs `script` and answers the second of the clock at which the wake was ended, or kNeverEnded.
// With `second_task` false the main task's loop turns ten times a second and `tick()` asks, as
// test_wake_guard.cpp's bench does and as main/'s loop does - the port read and handed to the
// guard at every turn. With it true **the main task never turns**: nothing ticks the guard,
// nothing tells it about the port, and the second asker is asked once a second.
//
// **And at every asking, the chip's own watchdog is held to its rule** (task p24-04) where
// `chip_seconds` is given: it is in force exactly when the bound applies, and never set to
// speak sooner than the bound and the margin - so whichever asker ends the wake, it had a whole
// minute before the chip would have. `*chip_seconds` counts the askings that found it in force.
std::int64_t endsAt(const std::vector<Op>& script, bool second_task,
                    std::uint32_t* chip_seconds = nullptr) {
  WatchBench b;
  std::uint32_t found = kWakeBoundMs;
  const std::uint32_t step = second_task ? 1000 : 100;
  const auto chipHeld = [&]() {
    if (chip_seconds == nullptr) return;
    // In force exactly where the bound applies. (The guard knows the port as of its last tick,
    // which with the main loop turning is this one.)
    const bool applies = b.guard.boundApplies();
    CHECK(b.chip.on == applies);
    CHECK(b.guard.chipInForce() == applies);
    if (!applies) return;
    ++*chip_seconds;
    // Never sooner than the bound and the margin: what is left of the watchdog is what is left
    // of the bound and a minute, or more.
    CHECK(b.chip.leftMs() >= b.guard.leftOfBoundMs() + core::cycle::kChipMarginMs);
    CHECK_FALSE(b.chip.ranOut());
  };
  const auto ask = [&]() {
    if (second_task) {
      const Asked a = b.watch.ask();
      return a == Asked::kModemCall || a == Asked::kBound;
    }
    b.guard.usbHostIs(b.port.usb);
    const bool ended = b.guard.tick();
    // After the tick, which is what brings the guard's own state up to this moment; and not
    // once the wake has been ended, when the restart has the watchdog.
    if (!ended) chipHeld();
    return ended;
  };
  for (const Op& op : script) {
    switch (op.what) {
      case 'a': b.guard.arm(); break;
      case 'd': b.guard.disarm(); break;
      case 'u': b.port.usb = true; break;
      case 'n': b.port.usb = false; break;
      case 's': b.guard.stayAwake(true); break;
      case 'o': b.guard.stayAwake(false); break;
      case 'l': b.guard.allow(op.arg); break;
      case 'r': found = b.guard.raiseFor(op.arg); break;
      case 'p': b.guard.putBack(found); break;
      case 't':
        for (std::uint32_t at = 0; at < op.arg; at += step) {
          if (ask()) return static_cast<std::int64_t>(b.clock.nowMs() / 1000);
          b.clock.advance(step);
        }
        break;
      default: FAIL("an op the script does not have");
    }
  }
  if (ask()) return static_cast<std::int64_t>(b.clock.nowMs() / 1000);
  CHECK(b.restart.asked == 0);
  return kNeverEnded;
}

constexpr std::uint32_t kMin = 60u * 1000;
// What an apply that rolls back needs of a wake (core/update/radio_update.h, kWholeRunMs with the
// second try of task p18-05): 46 min 10 s.
constexpr std::uint32_t kAllowed = 46u * kMin + 10000;

struct Sequence {
  const char* name;
  std::vector<Op> script;
  std::int64_t ends_s;  // the second it ends in, or kNeverEnded
};

// **Every sequence test_wake_guard.cpp runs through `tick()`**, in that file's order, and the
// task's own beside them.
std::vector<Sequence> sequences() {
  using core::cycle::kBackendBoundMs;
  return {
      {"a disarmed guard never ends anything", {{'t', kWakeBoundMs * 3}}, kNeverEnded},
      {"a wake that hangs is ended at its bound", {{'a', 0}, {'t', kWakeBoundMs + 5000}}, 300},
      {"a USB host holds it off, and the grace ends a minute after the cable",
       {{'a', 0}, {'u', 0}, {'t', kWakeBoundMs * 3}, {'n', 0}, {'t', 2 * kMin}},
       900 + 60},
      {"a host that was never there starts no grace",
       {{'n', 0}, {'a', 0}, {'t', kWakeBoundMs + 5000}}, 300},
      {"stay keeps it awake, and `stay off` puts the bound back",
       {{'a', 0}, {'s', 0}, {'t', kWakeBoundMs * 4}, {'o', 0}, {'t', 5000}}, 1200},
      {"stay is bounded: twelve hours",
       {{'a', 0}, {'s', 0}, {'t', kStayBoundMs + 5000}}, 12 * 3600},
      {"disarming is what a sleep does, and arming again times from then",
       {{'a', 0}, {'t', kWakeBoundMs - 1000}, {'d', 0}, {'t', kWakeBoundMs * 2}, {'a', 0},
        {'t', kWakeBoundMs + 5000}},
       299 + 600 + 300},
      {"the cable goes during a wake armed later: the later of the grace and the bound",
       {{'u', 0}, {'t', 5000}, {'n', 0}, {'a', 0}, {'t', kWakeBoundMs + 5000}}, 5 + 300},
      {"a bound raised for a command and put back: the cable then ends the wake at its grace",
       {{'a', 0}, {'u', 0}, {'t', 8 * kMin}, {'r', kBackendBoundMs}, {'t', 2 * kMin}, {'p', 0},
        {'n', 0}, {'t', 3 * kMin}},
       600 + 60},
      {"without the putting back it stays awake to the raised bound",
       {{'a', 0}, {'u', 0}, {'t', 8 * kMin}, {'l', kBackendBoundMs}, {'t', 2 * kMin}, {'n', 0},
        {'t', kBackendBoundMs}},
       static_cast<std::int64_t>(kBackendBoundMs / 1000)},
      {"putting back lowers no further than the ordinary bound",
       {{'a', 0}, {'r', kRaisedBoundMax}, {'l', 0}, {'p', 0}, {'t', kWakeBoundMs + 5000}}, 300},
      {"a wake allowed 46 min 10 s is not ended at five minutes",
       {{'a', 0}, {'l', kAllowed}, {'t', kAllowed + 5000}}, 46 * 60 + 10},
      {"a bound raised late in a wake is counted from the arming",
       {{'a', 0}, {'t', 4 * kMin}, {'l', kAllowed}, {'t', kAllowed}}, 46 * 60 + 10},
      {"stay with a cable, the cable out, stay off: the grace still holds it",
       {{'a', 0}, {'u', 0}, {'s', 0}, {'t', 10 * kMin}, {'n', 0}, {'t', 10000}, {'o', 0},
        {'t', 2 * kMin}},
       600 + 60},
  };
}

}  // namespace

TEST_CASE("the two askers agree: every sequence of test_wake_guard gives the same verdict at the same second through the second asker") {
  for (const Sequence& s : sequences()) {
    CAPTURE(s.name);
    const std::int64_t by_tick = endsAt(s.script, false);
    const std::int64_t by_second_task = endsAt(s.script, true);
    CHECK(by_tick == by_second_task);
    // And both are the second the sequence was written for, so that two askers that were wrong
    // together would not pass.
    CHECK(by_tick == s.ends_s);
  }
}

TEST_CASE("at no second of any sequence of test_wake_guard is the chip's watchdog set to speak sooner than the bound and the margin") {
  std::uint32_t looked_at = 0;
  for (const Sequence& s : sequences()) {
    CAPTURE(s.name);
    std::uint32_t chip_seconds = 0;
    const std::int64_t ended = endsAt(s.script, false, &chip_seconds);
    // The sequence still ends where it ended without the watchdog under it.
    CHECK(ended == s.ends_s);
    looked_at += chip_seconds;
  }
  // And it was looked at: the askings, over all the sequences, that found the watchdog in force
  // - ten a second for every second a bound applied. (A sequence whose wake is under a cable or
  // `stay` from its first tick to its last has none, and is held to *off* at every one.)
  CHECK(looked_at > 50000);
}

TEST_CASE("a main loop that never turns again ends its wake at the bound, and the boot after reads who asked") {
  WatchBench b;
  b.guard.arm();
  // Nothing ticks the guard from here: the main task is wherever it is.
  CHECK_FALSE(b.seconds(kWakeBoundMs - 1000));
  CHECK(b.restart.asked == 0);
  CHECK(b.seconds(5000));
  CHECK(b.clock.nowMs() == kWakeBoundMs);
  CHECK(b.restart.asked == 1);
  CHECK(b.watch.ended());
  // It asks once: a board that did not restart is not helped by being asked again each second.
  CHECK(b.watch.ask() == Asked::kEnded);
  CHECK(b.restart.asked == 1);
  // The same record the guard writes: who asked, and nothing beside it.
  const core::health::BootRecord next = b.bootAfter();
  CHECK(next.requested == Restart::kWakeOverrun);
  CHECK(next.detail == 0);
}

TEST_CASE("a main loop that never turns again is ended at a raised bound where one was raised: a wake allowed 46 min 10 s is not ended at five minutes") {
  WatchBench b;
  b.guard.arm();
  b.guard.allow(kAllowed);
  CHECK_FALSE(b.seconds(kWakeBoundMs + 60000));  // six minutes in: past the ordinary bound
  CHECK(b.restart.asked == 0);
  CHECK_FALSE(b.seconds(kAllowed - kWakeBoundMs - 60000 - 1000));
  CHECK(b.clock.nowMs() == kAllowed - 1000);
  CHECK(b.restart.asked == 0);
  CHECK(b.seconds(5000));
  CHECK(b.clock.nowMs() == kAllowed);
  CHECK(b.bootAfter().requested == Restart::kWakeOverrun);
}

TEST_CASE("whichever asks first ends the wake: the guard's own tick, and the second asker finds it ended") {
  WatchBench b;
  b.guard.arm();
  b.clock.advance(kWakeBoundMs);
  CHECK(b.guard.tick());
  CHECK(b.restart.asked == 1);
  // The guard told it, so the second task asks for nothing more.
  CHECK(b.watch.ask() == Asked::kNothing);
  b.clock.advance(10000);
  CHECK(b.watch.ask() == Asked::kNothing);
  CHECK(b.restart.asked == 1);

  // And the other way round: the second asker first, and the guard's next tick answers *ended*
  // without asking again.
  WatchBench c;
  c.guard.arm();
  c.clock.advance(kWakeBoundMs);
  CHECK(c.watch.ask() == Asked::kBound);
  CHECK(c.restart.asked == 1);
  CHECK(c.guard.tick());
  CHECK(c.restart.asked == 1);
  CHECK(c.guard.status().state == core::cycle::Guard::kOverrun);
}

TEST_CASE("a library call that never returns ends its wake at its ceiling, with the call's name in the record the next boot reads") {
  WatchBench b;
  b.guard.arm();
  REQUIRE(b.calls.begin("setOpState"));
  // One command: the library's 30 s and fifteen.
  const std::uint32_t ceiling = core::uplink::callCeilingMs(core::uplink::callNumber("setOpState"));
  CHECK(ceiling == 45000);
  CHECK_FALSE(b.seconds(ceiling - 1000));
  CHECK(b.restart.asked == 0);
  CHECK(b.seconds(5000));
  CHECK(b.clock.nowMs() == ceiling);
  CHECK(b.restart.asked == 1);
  CHECK(b.watch.endedAfterMs() == ceiling);
  CHECK(std::string(core::uplink::callName(b.watch.endedInCall())) == "setOpState");

  const core::health::BootRecord next = b.bootAfter();
  CHECK(next.requested == Restart::kModemCallStuck);
  CHECK(std::string(core::uplink::callName(next.detail)) == "setOpState");
  CHECK(std::string(core::health::name(Restart::kModemCallStuck)) == "a modem call did not return");
}

TEST_CASE("the ceiling is the call's own: `begin` may take three commands, a handler none") {
  using core::uplink::callCeilingMs;
  using core::uplink::callNumber;
  CHECK(callCeilingMs(callNumber("begin")) == 3 * 30000 + 15000);
  CHECK(callCeilingMs(callNumber("socketDial")) == 30000 + 15000);
  CHECK(callCeilingMs(callNumber("setSocketEventHandler")) == 15000);

  WatchBench b;
  REQUIRE(b.calls.begin("begin"));
  CHECK_FALSE(b.seconds(104000));  // long past one command's ceiling
  CHECK(b.restart.asked == 0);
  CHECK(b.seconds(5000));
  CHECK(b.clock.nowMs() == 105000);
  CHECK(std::string(core::uplink::callName(b.bootAfter().detail)) == "begin");
}

TEST_CASE("a call that returns a second inside its ceiling restarts nothing") {
  // No wake is armed, so the bound is not what this is about: the calls are.
  WatchBench b;
  REQUIRE(b.calls.begin("socketDial"));
  CHECK_FALSE(b.seconds(44000));
  CHECK(b.calls.end(true, false) == core::uplink::CallEnd::kAnswered);
  // Nothing is out any more, however long the second task goes on asking inside the bound.
  CHECK_FALSE(b.seconds(120000));
  CHECK(b.restart.asked == 0);
  // The next call is timed from its own beginning, not from the first one's.
  REQUIRE(b.calls.begin("socketSend"));
  CHECK_FALSE(b.seconds(44000));
  CHECK(b.calls.end(false, false) == core::uplink::CallEnd::kRefused);
  CHECK_FALSE(b.seconds(30000));
  CHECK(b.restart.asked == 0);
  // And a call the rule keeps from the library is not out at all.
  REQUIRE(b.calls.begin("getClock"));
  b.clock.advance(30000);
  CHECK(b.calls.end(false, true) == core::uplink::CallEnd::kNotAnswered);
  CHECK_FALSE(b.calls.begin("socketClose"));
  CHECK_FALSE(b.seconds(60000));
  CHECK(b.restart.asked == 0);
}

TEST_CASE("with a USB host on the port the bound ends nothing, and a modem call past its ceiling still ends the wake") {
  WatchBench b;
  b.port.usb = true;
  b.guard.arm();
  CHECK_FALSE(b.seconds(kWakeBoundMs * 3));
  CHECK(b.restart.asked == 0);
  // A person is at the console - and the console is this task, which is now inside a call.
  REQUIRE(b.calls.begin("getNetworkRegState"));
  CHECK_FALSE(b.seconds(44000));
  CHECK(b.restart.asked == 0);
  CHECK(b.seconds(5000));
  CHECK(b.restart.asked == 1);
  const core::health::BootRecord next = b.bootAfter();
  CHECK(next.requested == Restart::kModemCallStuck);
  CHECK(std::string(core::uplink::callName(next.detail)) == "getNetworkRegState");
}

TEST_CASE("with `stay` the bound ends nothing, and a modem call past its ceiling still ends the wake") {
  WatchBench b;
  b.guard.arm();
  b.guard.stayAwake(true);
  CHECK_FALSE(b.seconds(kWakeBoundMs * 4));
  CHECK(b.restart.asked == 0);
  REQUIRE(b.calls.begin("socketReceive"));
  CHECK_FALSE(b.seconds(44000));
  CHECK(b.seconds(5000));
  CHECK(b.restart.asked == 1);
  CHECK(b.bootAfter().requested == Restart::kModemCallStuck);
}

TEST_CASE("a modem call past its ceiling ends a wake nobody armed: the console's own `lte up`") {
  // A boot that found a host runs no wake and arms no bound, and a person's command calls the
  // library all the same.
  WatchBench b;
  b.port.usb = true;
  REQUIRE(b.calls.begin("checkComm"));
  CHECK(b.seconds(45000));
  CHECK(b.bootAfter().requested == Restart::kModemCallStuck);
}

TEST_CASE("the host is asked of the port by the second task itself: a main task that blocked with a cable in leaves no stale answer") {
  WatchBench b;
  // The main task saw a host, told the guard so, and never turned again.
  b.port.usb = true;
  b.guard.usbHostIs(true);
  b.guard.arm();
  CHECK_FALSE(b.seconds(10 * kMin));
  // The cable goes. The guard still says *a person is here*: nobody tells it otherwise.
  b.port.usb = false;
  CHECK(b.guard.status().state == core::cycle::Guard::kUsbHost);
  // The second task asks the port, counts the grace itself, and ends the wake after it.
  CHECK_FALSE(b.seconds(kUsbGraceMs - 1000));
  CHECK(b.restart.asked == 0);
  CHECK(b.seconds(5000));
  CHECK(b.clock.nowMs() == 10 * kMin + kUsbGraceMs);
  CHECK(b.restart.asked == 1);
}

TEST_CASE("the health record written from outside: the five boots are kept, and a slot that does not read back is not a lost record") {
  WatchBench b;
  // Three boots of history first.
  for (int i = 0; i < 3; ++i) {
    core::health::Health h(b.retained, b.clock);
    h.begin(core::health::ResetReason::kDeepSleepWake, core::health::WakeCause::kTimer);
  }
  core::health::Health health(b.retained, b.clock);
  health.begin(core::health::ResetReason::kDeepSleepWake, core::health::WakeCause::kTimer);
  const std::uint32_t boots = health.boots();
  b.clock.advance(42000);
  health.noteRestartFromOutside(Restart::kModemCallStuck, 4);
  {
    core::health::Health next(b.retained, b.clock);
    next.begin(core::health::ResetReason::kSoftware, core::health::WakeCause::kNotFromSleep);
    CHECK(next.recordSurvived());
    CHECK(next.boots() == boots + 1);
    CHECK(next.thisBoot().requested == Restart::kModemCallStuck);
    CHECK(next.thisBoot().detail == 4);
    CHECK(next.thisBoot().previous_uptime_s == 42);
    CHECK(next.at(1).reason == core::health::ResetReason::kDeepSleepWake);
    // The detail is that boot's alone: the one after it carries none.
    core::health::Health after(b.retained, b.clock);
    after.begin(core::health::ResetReason::kDeepSleepWake, core::health::WakeCause::kTimer);
    CHECK(after.thisBoot().detail == 0);
    CHECK(after.at(1).detail == 4);
  }
  // The main task was stopped half-way through its own write of the slot: nothing reads back,
  // and the object's own copy is what the record is written from.
  core::health::Health torn(b.retained, b.clock);
  torn.begin(core::health::ResetReason::kDeepSleepWake, core::health::WakeCause::kTimer);
  const std::uint32_t torn_boots = torn.boots();
  b.retained.powerCut();
  torn.noteRestartFromOutside(Restart::kModemCallStuck, 28);
  core::health::Health next(b.retained, b.clock);
  next.begin(core::health::ResetReason::kSoftware, core::health::WakeCause::kNotFromSleep);
  CHECK(next.boots() == torn_boots + 1);
  CHECK(next.thisBoot().detail == 28);
  // A detail is read only with the one who writes one: a `reboot` typed at the console after a
  // record that carried one says nothing of a call.
  next.noteRestart(Restart::kConsole);
  core::health::Health typed(b.retained, b.clock);
  typed.begin(core::health::ResetReason::kSoftware, core::health::WakeCause::kNotFromSleep);
  CHECK(typed.thisBoot().requested == Restart::kConsole);
  CHECK(typed.thisBoot().detail == 0);
}

TEST_CASE("what the main task tells is never read torn: a reader on another thread sees whole readings or none") {
  // Six words that are always written as the same number six times. A reading with two different
  // numbers in it is a torn one.
  core::Told<6> told;
  std::atomic<bool> stop{false};
  std::atomic<std::uint32_t> written{0};
  std::thread writer([&] {
    for (std::uint32_t i = 1; i <= 200000 && !stop.load(); ++i) {
      const std::uint32_t words[6] = {i, i, i, i, i, i};
      told.tell(words);
      written.store(i);
    }
    stop.store(true);
  });
  std::uint32_t whole = 0;
  std::uint32_t refused = 0;
  std::uint32_t torn = 0;
  std::uint32_t last = 0;
  bool backwards = false;
  while (!stop.load()) {
    std::uint32_t got[6] = {};
    if (!told.read(got)) {
      ++refused;
      continue;
    }
    ++whole;
    for (int i = 1; i < 6; ++i) torn += got[i] != got[0] ? 1 : 0;
    if (got[0] < last) backwards = true;
    last = got[0];
  }
  writer.join();
  CHECK(torn == 0);
  CHECK_FALSE(backwards);
  CHECK(whole > 0);
  MESSAGE("told: " << written.load() << " writes, " << whole << " whole readings, " << refused
                   << " refused, " << torn << " torn");

  // And the guard's own words come back as they went in, to the bit.
  core::cycle::BoundTold bound;
  core::cycle::BoundState in;
  in.armed = true;
  in.staying = true;
  in.bound_ms = kRaisedBoundMax;
  in.armed_at_ms = 0x123456789ABCull;
  in.staying_since_ms = 0xFEDCBA987654ull;
  bound.tell(in);
  core::cycle::BoundState out;
  REQUIRE(bound.read(&out));
  CHECK(out == in);
  core::uplink::CallInHand call;
  call.went(28, 0x1122334455ull);
  core::uplink::InHand hand;
  REQUIRE(call.read(&hand));
  CHECK(hand.number == 28);
  CHECK(hand.began_ms == 0x1122334455ull);
  call.cameBack();
  REQUIRE(call.read(&hand));
  CHECK(hand.number == core::uplink::kCallNone);
}

TEST_CASE("no flash is written from the second task: nothing it is made of names a journal, a store or a partition") {
  // What the second task runs is these files and what they call: the asker, the words it reads,
  // the call table, and the task itself. It is given a clock, a restart, the record of why boots
  // happen (retained memory) and the port - and no file of it may name anything that writes
  // flash or prints.
  const char* const files[] = {
      "components/core/cycle/wake_watch.cpp",
      "components/core/include/core/cycle/wake_watch.h",
      "components/core/include/core/told.h",
      "components/core/include/core/uplink/call_in_hand.h",
      "components/core/uplink/call_in_hand.cpp",
      "components/platform/wake_watch_task.cpp",
      "components/platform/include/platform/wake_watch_task.h",
  };
  const char* const forbidden[] = {
      "journal",   "Journal", "flash",    "Flash",  "nvs",     "KeyValue", "partition",
      "printf",    "puts",    "fflush",   "stdout", "console", "Console",  "Store",
      "esp_ota",   "ESP_LOG", "settings", "malloc",
  };
  for (const char* file : files) {
    CAPTURE(file);
    std::ifstream in(std::string(TWINOAK_REPO_ROOT) + "/" + file);
    REQUIRE(in.good());
    std::string line;
    bool in_block_comment = false;
    std::size_t lines = 0;
    while (std::getline(in, line)) {
      ++lines;
      const std::string code = checks::codeOnly(line, &in_block_comment);
      for (const char* word : forbidden) {
        const bool found = code.find(word) != std::string::npos;
        CHECK_MESSAGE(!found, file << ":" << lines << " names `" << word << "`: " << line);
      }
      // The includes are code too, and the helper blanks what is between the quotes.
      const std::string included = checks::includedBy(line);
      for (const char* word : forbidden) {
        const bool found = included.find(word) != std::string::npos;
        CHECK_MESSAGE(!found, file << ":" << lines << " includes `" << included << "`");
      }
    }
    CHECK(lines > 20);
  }
  // And the only thing the asker stores into is the record of why boots happen, in retained
  // memory: ending a wake writes that one slot and nothing else.
  WatchBench b;
  b.guard.arm();
  REQUIRE(b.calls.begin("socketDial"));
  const int stores_before = b.retained.stores;
  b.clock.advance(45000);
  CHECK(b.watch.ask() == Asked::kModemCall);
  CHECK(b.retained.stores == stores_before + 1);
}
