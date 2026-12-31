// A modem left awake by its reset line is remembered across the sleep (task p26-03).
//
// The line stops the modem talking and leaves it awake, about 8 mA for as long as the unit
// sleeps. Two rows of the table of ways down go to sleep with the line alone
// (core/uplink/modem_calls.h, rows 5 and 6). Until this task nothing remembered it: the wake
// from that sleep was row 2 - *never started, and the sleep before left the modem down* - and a
// wake the battery's band or the uplink's backoff kept from the modem left it awake for another
// interval, and the next.
//
// What is held here, each by a test with its name:
//
//   - row 5 and row 6 each write the word;
//   - a wake the band keeps from the modem, with the word: the library started, the take-down
//     asked, no server called, the word taken back - and without the word, nothing started;
//   - the same for a wake the backoff keeps from it;
//   - an ordinary wake takes the word back at the take-down it always ends with;
//   - a take-down that is not answered leaves the word, and takes one restart and no second;
//   - a boot that must not ask asks nothing because of the word;
//   - the word outlives a restart and a sleep, and a power-on takes it;
//   - no bound of an ordinary wake moved.
#include <doctest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "core/cycle/modem_put_down.h"
#include "core/cycle/wake_guard.h"
#include "core/cycle/wake_reason.h"
#include "core/uplink/call_in_hand.h"
#include "core/uplink/modem_calls.h"
#include "fakes/fake_clock.h"
#include "wake_bench.h"

using bench::WakeBench;
using core::cycle::Ending;
using core::cycle::LeftAwake;
using core::cycle::LeftAwakePayload;
using core::cycle::Outcome;
using core::cycle::Pass;
using core::cycle::SleepResult;
using core::cycle::Step;
using core::health::ResetReason;
using core::uplink::WayDown;
using interfaces::WokeBy;

namespace {

bool has(const std::string& text, const std::string& what) {
  return text.find(what) != std::string::npos;
}

// The journal's lines of this task, newest first.
std::vector<LeftAwakePayload> leftAwakeEntries(WakeBench& bench) {
  std::vector<LeftAwakePayload> found;
  core::update::Cursor cursor;
  core::update::Entry e;
  bool more = bench.v().journal.first(&cursor, &e);
  while (more && found.size() < 1024) {
    LeftAwakePayload p;
    if (core::cycle::decodeLeftAwake(e, &p)) found.push_back(p);
    more = bench.v().journal.previous(&cursor, &e);
  }
  return found;
}

std::vector<std::string> reachedSince(const WakeBench& bench, std::size_t from) {
  const std::vector<std::string>& all = bench.world.modem.library.reached;
  return std::vector<std::string>(all.begin() + static_cast<std::ptrdiff_t>(from), all.end());
}

bool remembered(WakeBench& bench) { return bench.v().duty->reason().modemLeftAwake(); }

const std::vector<std::string> kStartAndTakeDown = {"begin", "setOpState"};
const char kStepWhyBand[] = "the band does not allow the modem";
const char kStepWhyBackoff[] = "the uplink's backoff";

// **Row 5, made the way a board makes it**: a unit in service, a wake whose `getSIMState` is not
// answered, the restart, and the boot that only puts the modem down - whose take-down is not
// answered either. That boot has slept when this returns, with the modem awake. The scripts are
// taken off again: the modem answers from here on.
void asleepWithTheModemAwake(WakeBench& bench) {
  bench.modemWorks();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  sim::ModemLibrary& library = bench.world.modem.library;
  library.unanswered = "getSIMState";
  REQUIRE(bench.oneWake().ending == Ending::kPutDown);
  REQUIRE(bench.putDownOwed());
  library.take_down_unanswered = true;
  const SleepResult slept = bench.putDownBoot();
  REQUIRE(slept.slept());
  REQUIRE(bench.v().restart.asked == 0);
  library.unanswered = nullptr;
  library.take_down_unanswered = false;
  REQUIRE(remembered(bench));
}

}  // namespace

// -- where the word is written --------------------------------------------------------------------

TEST_CASE("row 5 writes the word: the boot that only puts the modem down was not answered either, and its sleep is remembered") {
  WakeBench bench;
  bench.modemWorks();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  sim::ModemLibrary& library = bench.world.modem.library;
  library.unanswered = "getSIMState";
  // Row 4: the wake restarts and does not sleep, and nothing is remembered of it - the boot
  // after may yet put the modem down.
  REQUIRE(bench.oneWake().ending == Ending::kPutDown);
  CHECK_FALSE(remembered(bench));
  CHECK(leftAwakeEntries(bench).empty());

  // Row 5: that boot's take-down is not answered. The line, the sleep - and the word.
  library.take_down_unanswered = true;
  const SleepResult slept = bench.putDownBoot();
  CHECK(slept.slept());
  CHECK(bench.v().restart.asked == 0);
  CHECK(bench.v().sleeper.sleeps == 1);
  CHECK(bench.world.modem.last_way_down == WayDown::kStartAndAsk);
  CHECK(remembered(bench));

  // Said once, in the journal, with the call that was not answered.
  const std::vector<LeftAwakePayload> entries = leftAwakeEntries(bench);
  REQUIRE(entries.size() == 1);
  CHECK(entries[0].what == LeftAwake::kLeft);
  CHECK(entries[0].way == WayDown::kLineAlready);
  CHECK(entries[0].call == core::uplink::callNumber("setOpState"));
  CHECK(entries[0].wakes == bench.v().duty->reason().info().wakes);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "the modem is awake through this sleep: reset by its line and not put down by a call\n"));
  CHECK(has(journal, "`setOpState` was not answered and there is no restart to take; remembered: "
                     "the next sleep starts its library and asks, whatever kept the wake from the modem\n"));
  // And `reboots` - which a report carries - shows it for as long as it is kept.
  const std::string reboots = bench.v().runLine("reboots");
  INFO(reboots);
  CHECK(has(reboots, std::string(core::cycle::kLeftAwakeLine) + "\n"));

  SUBCASE("and the other half of row 5: the boot after one that did not reach its sleep") {
    WakeBench other;
    other.modemWorks();
    REQUIRE(other.oneWake().ending == Ending::kSlept);
    sim::ModemLibrary& lib = other.world.modem.library;
    lib.unanswered = "getSIMState";
    REQUIRE(other.oneWake().ending == Ending::kPutDown);
    lib.take_down_stuck = true;
    REQUIRE(other.putDownBootEndedByARestart());
    lib.take_down_stuck = false;
    CHECK_FALSE(remembered(other));
    // An ordinary wake after a restart, whose modem does not answer either: no restart is left
    // to take, so it sleeps with the line alone.
    other.bootAfterRestart();
    const Pass& pass = other.v().run();
    CHECK(pass.ending == Ending::kSlept);
    CHECK(other.v().restart.asked == 0);
    CHECK(other.world.modem.last_way_down == WayDown::kLineAlready);
    CHECK(remembered(other));
    const std::vector<LeftAwakePayload> said = leftAwakeEntries(other);
    REQUIRE(said.size() == 1);
    CHECK(said[0].what == LeftAwake::kLeft);
    CHECK(said[0].call == core::uplink::callNumber("getSIMState"));
  }
}

TEST_CASE("row 6 writes the word: a boot that must not ask sleeps with the line alone, and its sleep is remembered") {
  WakeBench bench;
  bench.modemWorks();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  sim::ModemLibrary& library = bench.world.modem.library;
  // Two boots in a row ended from outside, inside a call that never returned (task p24-02).
  library.take_down_stuck = true;
  REQUIRE(bench.wakeEndedByARestart());
  REQUIRE(bench.wakeEndedByARestart(WokeBy::kNotFromSleep, ResetReason::kSoftware));
  CHECK_FALSE(remembered(bench));
  bench.bootAfterRestart();
  const Pass& pass = bench.v().run();
  REQUIRE(bench.v().modem_calls.mustNotBeAsked());
  CHECK(bench.world.modem.last_way_down == WayDown::kByLine);
  CHECK(pass.ending == Ending::kSlept);
  CHECK(remembered(bench));

  const std::vector<LeftAwakePayload> entries = leftAwakeEntries(bench);
  REQUIRE(entries.size() == 1);
  CHECK(entries[0].what == LeftAwake::kLeft);
  CHECK(entries[0].way == WayDown::kByLine);
  CHECK(entries[0].call == core::uplink::kCallNone);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "it must not be asked in this boot; remembered: the next sleep starts its "
                     "library and asks, whatever kept the wake from the modem\n"));

  // **Row 6 is not undone, and the wake from its sleep is what asks**: an ordinary wake that
  // starts the modem, and whose take-down - now answered - takes the word back.
  library.take_down_stuck = false;
  const Pass& next = bench.oneWake();
  CHECK(next.ending == Ending::kSlept);
  CHECK(bench.world.modem.last_way_down == WayDown::kAsk);
  CHECK_FALSE(remembered(bench));
}

// -- a wake that is kept from the modem -----------------------------------------------------------

TEST_CASE("a wake kept from the modem by the band, with the word: the library is started, the take-down asked, no server called, the word taken back") {
  WakeBench bench;
  asleepWithTheModemAwake(bench);
  sim::ModemLibrary& library = bench.world.modem.library;
  const std::size_t reached_before = library.reached.size();
  const std::size_t server_before = bench.world.http.server.requests.size();
  const int pulses_before = bench.world.modem_line.pulses;
  const int take_downs_before = bench.world.modem.take_downs;

  bench.world.rak.battery_mv = 3300;  // `critical`: the band leaves the modem alone
  const std::uint64_t began = bench.world.clock.nowMs();
  const Pass& pass = bench.oneWake();
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
  CHECK(std::string(pass.step[static_cast<std::size_t>(Step::kUplink)].why) == kStepWhyBand);

  // The start and the take-down, and nothing else of the library; no server; no pulse.
  CHECK(bench.world.modem.last_way_down == WayDown::kStartAndAsk);
  CHECK(reachedSince(bench, reached_before) == kStartAndTakeDown);
  CHECK(bench.world.modem.take_downs == take_downs_before + 1);
  CHECK(bench.world.http.server.requests.size() == server_before);
  CHECK(bench.world.modem_line.pulses == pulses_before);
  CHECK_FALSE(bench.world.modem.radioOn());
  // It sleeps, in this same boot, and the word is gone.
  CHECK(pass.ending == Ending::kSlept);
  CHECK(bench.v().restart.asked == 0);
  CHECK(bench.v().sleeper.sleeps == 1);
  CHECK_FALSE(remembered(bench));
  // In a wake from deep sleep the library's start resets nothing: the wake is not four seconds
  // longer for it (the simulated library charges a reset only where the library makes one).
  CHECK(bench.world.clock.nowMs() - began - pass.sleep.seconds * 1000ull < 60000);

  // Said once more, where it ends; and `reboots` has no line of it any more.
  const std::vector<LeftAwakePayload> entries = leftAwakeEntries(bench);
  REQUIRE(entries.size() == 2);
  CHECK(entries[0].what == LeftAwake::kDown);
  CHECK(entries[0].way == WayDown::kStartAndAsk);
  CHECK(entries[1].what == LeftAwake::kLeft);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "the modem that was left awake by its reset line is down: the take-down was answered\n"));
  CHECK(has(journal, "its library was started for that alone: nothing else of this boot used the modem; "
                     "nothing is remembered of it now\n"));
  CHECK_FALSE(has(bench.v().runLine("reboots"), "left awake"));

  // The wake after it is row 2 again, and true: nothing is started for a modem that is down.
  const std::size_t reached_then = library.reached.size();
  const Pass& next = bench.oneWake();
  CHECK(next.outcomeOf(Step::kUplink) == Outcome::kSkipped);
  CHECK(bench.world.modem.last_way_down == WayDown::kNothing);
  CHECK(library.reached.size() == reached_then);
  CHECK(leftAwakeEntries(bench).size() == 2);
}

TEST_CASE("a wake kept from the modem by the band, without the word: the library is not started") {
  WakeBench bench;
  bench.modemWorks();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  REQUIRE_FALSE(remembered(bench));
  sim::ModemLibrary& library = bench.world.modem.library;
  const std::size_t reached_before = library.reached.size();
  bench.world.rak.battery_mv = 3300;
  for (int wake = 0; wake < 3; ++wake) {
    INFO(wake);
    const Pass& pass = bench.oneWake();
    CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
    CHECK(pass.ending == Ending::kSlept);
    CHECK(bench.world.modem.last_way_down == WayDown::kNothing);
    CHECK_FALSE(bench.v().modem_calls.wasLeftAwake());
  }
  CHECK(library.reached.size() == reached_before);
  CHECK(bench.world.modem_line.pulses == 0);
  CHECK(leftAwakeEntries(bench).empty());
  CHECK_FALSE(has(bench.v().runLine("reboots"), "left awake"));
}

TEST_CASE("a wake kept from the modem by the backoff, with the word: the library is started, the take-down asked, no server called, the word taken back") {
  WakeBench bench;
  bench.modemWorks();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  sim::ModemLibrary& library = bench.world.modem.library;

  // A unit with no coverage: its wakes fail to register, and the backoff grows. In each of them
  // the take-down on the way into the sleep - and only that one, not the one a failed bring-up
  // makes for itself - is not answered: the restart, and the boot that puts the modem down, not
  // answered either. So the unit sleeps with its modem awake **and** inside a backoff.
  bench.world.modem.never_registers = true;
  std::uint32_t tries_before = 0;
  bench.world.modem.on_take_down = [&] {
    if (bench.v().uplink.status().tries > tries_before) library.take_down_unanswered = true;
  };
  bool in_backoff = false;
  for (int wake = 0; wake < 12 && !in_backoff; ++wake) {
    INFO(wake);
    library.take_down_unanswered = false;
    bench.boot();
    bench.v().begin();
    tries_before = bench.v().uplink.status().tries;
    const Pass& pass = bench.v().run();
    REQUIRE(pass.outcomeOf(Step::kUplink) == Outcome::kFailed);
    REQUIRE(pass.ending == Ending::kPutDown);
    const SleepResult slept = bench.putDownBoot();
    REQUIRE(slept.slept());
    REQUIRE(remembered(bench));
    in_backoff = bench.v().uplink.status().interval_wakes > 1;
  }
  REQUIRE(in_backoff);
  bench.world.modem.on_take_down = nullptr;
  library.take_down_unanswered = false;
  CHECK(leftAwakeEntries(bench).size() == 1);  // said once, however many sleeps it lasted

  const std::size_t reached_before = library.reached.size();
  const std::size_t server_before = bench.world.http.server.requests.size();
  const int pulses_before = bench.world.modem_line.pulses;
  const Pass& pass = bench.oneWake();
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
  CHECK(std::string(pass.step[static_cast<std::size_t>(Step::kUplink)].why) == kStepWhyBackoff);
  CHECK(bench.world.modem.last_way_down == WayDown::kStartAndAsk);
  CHECK(reachedSince(bench, reached_before) == kStartAndTakeDown);
  CHECK(bench.world.http.server.requests.size() == server_before);
  CHECK(bench.world.modem_line.pulses == pulses_before);
  CHECK(pass.ending == Ending::kSlept);
  CHECK(bench.v().restart.asked == 0);
  CHECK_FALSE(remembered(bench));
  // The backoff is the uplink's own and was not touched: no try was counted for a take-down.
  CHECK(bench.v().uplink.status().tries == tries_before + 1);
  const std::vector<LeftAwakePayload> entries = leftAwakeEntries(bench);
  REQUIRE(entries.size() == 2);
  CHECK(entries[0].what == LeftAwake::kDown);
  CHECK(entries[0].way == WayDown::kStartAndAsk);
}

// -- a wake that starts the library anyway --------------------------------------------------------

TEST_CASE("an ordinary wake with the word takes it back at its take-down") {
  WakeBench bench;
  asleepWithTheModemAwake(bench);
  sim::ModemLibrary& library = bench.world.modem.library;
  const int begins_before = library.count("begin");
  const Pass& pass = bench.oneWake();
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kDone);
  CHECK(pass.ending == Ending::kSlept);
  // By asking, as every wake does: one start, the wake's own, and none for the take-down.
  CHECK(bench.world.modem.last_way_down == WayDown::kAsk);
  CHECK(library.count("begin") == begins_before + 1);
  CHECK(library.reached.back() == "setOpState");
  CHECK(bench.v().restart.asked == 0);
  CHECK_FALSE(remembered(bench));
  const std::vector<LeftAwakePayload> entries = leftAwakeEntries(bench);
  REQUIRE(entries.size() == 2);
  CHECK(entries[0].what == LeftAwake::kDown);
  CHECK(entries[0].way == WayDown::kAsk);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "asked as every wake that used the modem asks; nothing is remembered of it now\n"));
}

// -- a take-down that is not answered either ------------------------------------------------------

TEST_CASE("the take-down not answered with the word: the word stays and there is no second restart") {
  WakeBench bench;
  asleepWithTheModemAwake(bench);
  sim::ModemLibrary& library = bench.world.modem.library;
  library.take_down_unanswered = true;
  bench.world.rak.battery_mv = 3300;  // kept from the modem by the band

  int restarts = 0;
  int sleeps = 0;
  for (int wake = 0; wake < 5; ++wake) {
    INFO(wake);
    const std::size_t reached_before = library.reached.size();
    // The wake: the start and the take-down, which is not answered - row 4, one restart.
    const Pass& pass = bench.oneWake();
    CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kSkipped);
    CHECK(reachedSince(bench, reached_before) == kStartAndTakeDown);
    REQUIRE(pass.ending == Ending::kPutDown);
    restarts += bench.v().restart.asked;
    CHECK(bench.v().sleeper.sleeps == 0);
    CHECK(remembered(bench));
    // The boot that only puts the modem down, not answered either - row 5: the sleep, and no
    // second restart.
    const SleepResult slept = bench.putDownBoot();
    restarts += bench.v().restart.asked;
    REQUIRE(slept.slept());
    sleeps += bench.v().sleeper.sleeps;
    CHECK(remembered(bench));
  }
  CHECK(restarts == 5);
  CHECK(sleeps == 5);
  CHECK(library.reached_after_unanswered == 0);
  // Said once, where it began; nothing was written for the wakes it lasted.
  const std::vector<LeftAwakePayload> entries = leftAwakeEntries(bench);
  REQUIRE(entries.size() == 1);
  CHECK(entries[0].what == LeftAwake::kLeft);
  CHECK(has(bench.v().runLine("reboots"), core::cycle::kLeftAwakeLine));

  // And the boot that only puts the modem down takes the word back where it is answered.
  const Pass& pass = bench.oneWake();
  REQUIRE(pass.ending == Ending::kPutDown);
  library.take_down_unanswered = false;
  const SleepResult slept = bench.putDownBoot();
  CHECK(slept.slept());
  CHECK_FALSE(remembered(bench));
  REQUIRE(leftAwakeEntries(bench).size() == 2);
  CHECK(leftAwakeEntries(bench)[0].what == LeftAwake::kDown);
}

// -- a boot that must not ask ---------------------------------------------------------------------

TEST_CASE("a boot that must not ask asks nothing with the word") {
  WakeBench bench;
  asleepWithTheModemAwake(bench);
  sim::ModemLibrary& library = bench.world.modem.library;
  // Two boots in a row ended from outside, inside a call that never returned (task p24-02) -
  // with the word kept through both.
  library.take_down_stuck = true;
  REQUIRE(bench.wakeEndedByARestart());
  REQUIRE(bench.wakeEndedByARestart(WokeBy::kNotFromSleep, ResetReason::kSoftware));
  REQUIRE(remembered(bench));
  const std::size_t reached_before = library.reached.size();
  const int pulses_before = bench.world.modem_line.pulses;
  bench.bootAfterRestart();
  const Pass& pass = bench.v().run();
  REQUIRE(bench.v().modem_calls.mustNotBeAsked());
  CHECK(bench.v().modem_calls.wasLeftAwake());
  // Not one call, word or no word: the line, and the sleep.
  CHECK(library.reached.size() == reached_before);
  CHECK(bench.world.modem.last_way_down == WayDown::kByLine);
  CHECK(bench.world.modem_line.pulses == pulses_before + 1);
  CHECK(pass.ending == Ending::kSlept);
  CHECK(bench.v().restart.asked == 0);
  CHECK(remembered(bench));
  CHECK(leftAwakeEntries(bench).size() == 1);  // it was said already

  // The rule alone, in a wake from deep sleep too: *must not ask* comes before the word.
  fakes::FakeClock clock;
  struct Line final : interfaces::ModemResetLine {
    int pulses = 0;
    bool pulse() override {
      ++pulses;
      return true;
    }
  } line;
  core::uplink::ModemCalls rule(line, clock, true);
  rule.leftAwake();
  rule.mustNotAsk();
  CHECK(rule.wayDown(false) == WayDown::kByLine);
  CHECK(line.pulses == 1);
  CHECK_FALSE(rule.downAnswered());
}

// -- what the word outlives -----------------------------------------------------------------------

TEST_CASE("the word survives a restart and a sleep, and a power-on clears it") {
  SUBCASE("a wake from that sleep that is ended from outside does not take it") {
    WakeBench bench;
    asleepWithTheModemAwake(bench);
    // A wake from that sleep that the bound ends: a restart, and the word is still there.
    bench.world.modem.library.take_down_stuck = true;
    REQUIRE(bench.wakeEndedByARestart());
    CHECK(remembered(bench));
    bench.world.modem.library.take_down_stuck = false;
  }
  SUBCASE("the record, boot by boot: no kind of boot takes it but a power-on") {
    WakeBench bench;
    bench.modemWorks();
    (void)bench.oneWake();
    core::health::BootRecord from_sleep{};
    from_sleep.reason = ResetReason::kDeepSleepWake;
    {
      core::cycle::WakeReason wake(bench.world.retained, bench.world.clock);
      wake.begin(from_sleep, WokeBy::kTimer, false, nullptr);
      CHECK_FALSE(wake.modemLeftAwake());
      CHECK(wake.modemGoesToSleepAwake());
      CHECK_FALSE(wake.modemGoesToSleepAwake());  // written once
      CHECK(wake.modemLeftAwake());
    }
    const ResetReason kinds[] = {ResetReason::kDeepSleepWake, ResetReason::kSoftware,
                                 ResetReason::kPanic,         ResetReason::kWatchdog,
                                 ResetReason::kChipWatchdog,  ResetReason::kResetPin,
                                 ResetReason::kUsb,           ResetReason::kBrownout,
                                 ResetReason::kDeepSleepWake};
    for (const ResetReason kind : kinds) {
      INFO(static_cast<int>(kind));
      core::health::BootRecord boot{};
      boot.reason = kind;
      for (const bool cable : {false, true}) {
        core::cycle::WakeReason wake(bench.world.retained, bench.world.clock);
        wake.begin(boot, kind == ResetReason::kDeepSleepWake ? WokeBy::kTimer : WokeBy::kNotFromSleep,
                   cable, nullptr);
        CHECK(wake.recordSurvived());
        CHECK(wake.modemLeftAwake());
      }
    }
    // The boot that only puts the modem down reads it too, and leaves it.
    {
      core::cycle::WakeReason wake(bench.world.retained, bench.world.clock);
      wake.begin(from_sleep, WokeBy::kTimer, false, nullptr);
      wake.endingInSleep(40, 3600);
      wake.restartingToPutDown(false);
      core::health::BootRecord restart{};
      restart.reason = ResetReason::kSoftware;
      core::cycle::WakeReason one(bench.world.retained, bench.world.clock);
      REQUIRE(one.beginPutDown(restart, false));
      CHECK(one.modemLeftAwake());
    }
    // A power-on starts the modem with the board: the word is over, record or no record.
    {
      core::health::BootRecord on{};
      on.reason = ResetReason::kPowerOn;
      core::cycle::WakeReason wake(bench.world.retained, bench.world.clock);
      wake.begin(on, WokeBy::kNotFromSleep, false, nullptr);
      CHECK_FALSE(wake.modemLeftAwake());
      core::cycle::WakeReason after(bench.world.retained, bench.world.clock);
      after.begin(from_sleep, WokeBy::kTimer, false, nullptr);
      CHECK_FALSE(after.modemLeftAwake());
    }
    // And only an answer takes it back: said true once.
    {
      core::cycle::WakeReason wake(bench.world.retained, bench.world.clock);
      wake.begin(from_sleep, WokeBy::kTimer, false, nullptr);
      CHECK_FALSE(wake.modemWentDownByAsking());
      CHECK(wake.modemGoesToSleepAwake());
      CHECK(wake.modemWentDownByAsking());
      CHECK_FALSE(wake.modemLeftAwake());
    }
  }
  SUBCASE("a power-on of the whole bench: the first wake reads no word, and its modem is asked as row 3 asks") {
    WakeBench bench;
    asleepWithTheModemAwake(bench);
    bench.world.rak.battery_mv = 3300;
    const Pass& pass = bench.firstWake();
    CHECK(pass.ending == Ending::kSlept);
    CHECK_FALSE(bench.v().modem_calls.wasLeftAwake());
    CHECK_FALSE(remembered(bench));
    CHECK(bench.world.modem.last_way_down == WayDown::kStartAndAsk);  // row 3, as before
    CHECK(leftAwakeEntries(bench).size() == 1);  // no line for a word a power-on took
  }
}

// -- bounds ---------------------------------------------------------------------------------------

TEST_CASE("no bound of an ordinary wake moved for a modem left awake") {
  CHECK(core::cycle::kWakeBoundMs == 5u * 60 * 1000);
  CHECK(core::cycle::kChipMarginMs == 60u * 1000);
  CHECK(core::cycle::kPutDownBoundMs == 180000);
  // The start a wake makes for the take-down alone is the call row 3 already makes, with the
  // ceiling it already has.
  CHECK(core::uplink::callCeilingMs(core::uplink::callNumber("begin")) == 105000);
  CHECK(core::uplink::callCeilingMs(core::uplink::callNumber("setOpState")) == 45000);

  WakeBench bench;
  asleepWithTheModemAwake(bench);
  bench.world.rak.battery_mv = 3300;
  bench.boot();
  bench.v().begin();
  CHECK(bench.v().duty->guard().bound() == core::cycle::kWakeBoundMs);
  CHECK(bench.world.chip_watchdog.timeout_ms ==
        core::cycle::kWakeBoundMs + core::cycle::kChipMarginMs);
  const Pass& pass = bench.v().run();
  CHECK(pass.ending == Ending::kSlept);
  CHECK(pass.spent_ms - pass.outside_ms <= core::cycle::kWakeBudgetMs);
}

// -- the rule alone, and the journal's entry ------------------------------------------------------

TEST_CASE("the ways down, row 7: never started, in a wake from deep sleep whose sleep left the modem awake - started and asked") {
  fakes::FakeClock clock;
  struct Line final : interfaces::ModemResetLine {
    int pulses = 0;
    bool pulse() override {
      ++pulses;
      return true;
    }
  } line;

  // Row 2 without the word, row 7 with it; rows 1, 3 and 4 as they were, word or no word.
  {
    core::uplink::ModemCalls rule(line, clock, true);
    CHECK(rule.wayDown(false) == WayDown::kNothing);
    CHECK_FALSE(rule.downAnswered());
    rule.leftAwake();
    CHECK(rule.wayDown(false) == WayDown::kStartAndAsk);
    CHECK(rule.lastWayDown() == WayDown::kStartAndAsk);
    CHECK(rule.wayDown(true) == WayDown::kAsk);
  }
  {
    core::uplink::ModemCalls rule(line, clock, false);
    rule.leftAwake();
    CHECK(rule.wayDown(false) == WayDown::kStartAndAsk);
  }

  // *Down by its answer* is the take-down's answer and no other call's.
  {
    core::uplink::ModemCalls rule(line, clock, true);
    rule.leftAwake();
    REQUIRE(rule.wayDown(false) == WayDown::kStartAndAsk);
    REQUIRE(rule.begin("begin"));
    CHECK(rule.end(true, false) == core::uplink::CallEnd::kAnswered);
    CHECK_FALSE(rule.downAnswered());  // the start is not the take-down
    REQUIRE(rule.begin("setOpState"));
    (void)rule.end(true, false);
    CHECK(rule.downAnswered());
    // The next way down starts from *not yet*.
    CHECK(rule.wayDown(true) == WayDown::kAsk);
    CHECK_FALSE(rule.downAnswered());
    REQUIRE(rule.begin("setOpState"));
    (void)rule.end(false, false);  // refused: an answer, and not a modem that is down
    CHECK_FALSE(rule.downAnswered());
  }
  {
    // A `setOpState` that brings the radio up is not a take-down: nothing asked for a way down.
    core::uplink::ModemCalls rule(line, clock, true);
    REQUIRE(rule.begin("setOpState"));
    (void)rule.end(true, false);
    CHECK_FALSE(rule.downAnswered());
    // A start that is not answered has no take-down behind it; the line, and row 4.
    core::uplink::ModemCalls other(line, clock, true);
    other.leftAwake();
    REQUIRE(other.wayDown(false) == WayDown::kStartAndAsk);
    REQUIRE(other.begin("begin"));
    CHECK(other.end(false, true) == core::uplink::CallEnd::kNotAnswered);
    CHECK_FALSE(other.downAnswered());
    CHECK(other.wayDown(false) == WayDown::kLineAlready);
    CHECK(other.linePulses() == 1);
  }
}

// docs/bench.md, section 35, the block marked ```left awake: each line is `<what was typed> |
// <words>`, and the words are in what the firmware prints for that command on this walk.
TEST_CASE("the bench section's lines of a modem left awake are the firmware's own") {
  WakeBench bench;
  asleepWithTheModemAwake(bench);
  std::map<std::string, std::string> said;
  said["journal"] += bench.v().runLine("journal");
  said["reboots"] += bench.v().runLine("reboots");
  bench.world.rak.battery_mv = 3300;
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
  said["journal"] += bench.v().runLine("journal");

  std::ifstream in(std::filesystem::path(TWINOAK_REPO_ROOT) / "docs" / "bench.md");
  REQUIRE_MESSAGE(in.good(), "cannot read docs/bench.md");
  std::string line;
  int number = 0;
  int held = 0;
  bool inside = false;
  while (std::getline(in, line)) {
    ++number;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::size_t first = line.find_first_not_of(' ');
    const std::string text = first == std::string::npos ? std::string() : line.substr(first);
    if (text.rfind("```", 0) == 0) {
      inside = text == "```left awake";
      continue;
    }
    if (!inside || text.empty()) continue;
    const std::size_t bar = text.find(" | ");
    REQUIRE_MESSAGE(bar != std::string::npos, "docs/bench.md:" << number << " has no ` | `");
    std::string typed = text.substr(0, bar);
    while (!typed.empty() && typed.back() == ' ') typed.pop_back();
    const std::string words = text.substr(bar + 3);
    const bool printed = has(said[typed], words);
    CHECK_MESSAGE(printed, "docs/bench.md:" << number << ": `" << typed << "` did not print: " << words);
    ++held;
  }
  CHECK(held == 4);
}

TEST_CASE("the journal's line of a modem left awake reads back, reads as nothing else, and fits a console line") {
  LeftAwakePayload p;
  p.what = LeftAwake::kLeft;
  p.way = WayDown::kLineAlready;
  p.call = core::uplink::callNumber("setOpState");
  p.wakes = 4000000000u;
  std::uint8_t bytes[core::cycle::kLeftAwakePayloadBytes];
  core::cycle::encodeLeftAwake(p, bytes);
  core::update::Entry e{};
  e.kind = core::update::kind::kModemLeftAwake;
  e.size = core::cycle::kLeftAwakePayloadBytes;
  std::memcpy(e.payload, bytes, sizeof bytes);
  LeftAwakePayload back;
  REQUIRE(core::cycle::decodeLeftAwake(e, &back));
  CHECK(back.what == p.what);
  CHECK(back.way == p.way);
  CHECK(back.call == p.call);
  CHECK(back.wakes == p.wakes);

  core::update::Entry other = e;
  other.kind = core::update::kind::kModemPutDown;
  CHECK_FALSE(core::cycle::decodeLeftAwake(other, &back));
  core::cycle::PutDownPayload not_this;
  CHECK_FALSE(core::cycle::decodePutDown(e, &not_this));
  other = e;
  other.size = core::cycle::kLeftAwakePayloadBytes - 1;
  CHECK_FALSE(core::cycle::decodeLeftAwake(other, &back));

  // Every way it reads, at its longest: inside the console's own buffers, and a console line.
  const LeftAwake whats[] = {LeftAwake::kLeft, LeftAwake::kDown};
  const WayDown ways[] = {WayDown::kAsk, WayDown::kByLine, WayDown::kLineAlready,
                          WayDown::kStartAndAsk};
  for (const LeftAwake what : whats) {
    for (const WayDown way : ways) {
      p.what = what;
      p.way = way;
      p.call = core::uplink::callNumber("setNetworkSelectionMode");
      char first[120] = {};
      char second[180] = {};
      core::cycle::describeLeftAwake(p, first, sizeof first, second, sizeof second);
      INFO(first);
      INFO(second);
      CHECK(std::strlen(first) > 20);
      CHECK(std::strlen(second) > 20);
      CHECK(std::strlen(first) < sizeof first - 1);
      CHECK(std::strlen(second) < sizeof second - 1);
      CHECK(std::strlen(second) + 8 < 200);
    }
  }
  CHECK(std::strlen(core::cycle::kLeftAwakeLine) + 1 < 200);
}
