// The bench can stall a wake on purpose (task p24-05, core/cycle/stall.h).
//
// Three faults, each armed by a line a person types at a cable and each for one wake: a modem
// call that does not return, a main task that blocks outside the modem, and that with the second
// task stood down too. These are whole wakes on the wake bench, each as the bench section walks
// it - armed with a USB host on the port, `sleep 60`, the cable out - and each is ended by the
// layer it is for:
//
//   `stall modem`   the second task, at the call's ceiling     core/uplink/call_in_hand.h
//   `stall main`    the second task, at the wake's bound       core/cycle/wake_watch.h
//   `stall all`     the chip's watchdog, a minute after it     core/cycle/chip_watchdog.h
//
// **And the lines `docs/bench.md` tells a person to look for are read out of that document and
// held to what these wakes printed** (the last three cases): a line of the section that the
// firmware does not print fails here, so the words are not typed twice.
//
// That nothing but the console arms one is rail R27 of tools/check_rails.py.
#include <doctest.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "core/console/parser.h"
#include "core/cycle/call_never_returned.h"
#include "core/cycle/chip_watchdog.h"
#include "core/cycle/stall.h"
#include "core/uplink/call_in_hand.h"
#include "wake_bench.h"

using bench::WakeBench;
using core::console::Verb;
using core::cycle::Ending;
using core::cycle::kChipMarginMs;
using core::cycle::kWakeBoundMs;
using core::cycle::Outcome;
using core::cycle::Pass;
using core::cycle::StallKind;
using core::cycle::Step;
using core::cycle::Wake;
using core::health::ResetReason;
using core::health::Restart;

namespace {

bool has(const std::string& text, const std::string& what) {
  return text.find(what) != std::string::npos;
}

// What a person read at the console, by the line they typed: everything that line printed, each
// time it was typed, in order.
using Said = std::map<std::string, std::string>;

// A unit at a desk that has been in service: one ordinary wake behind it, so that the totals
// have something to be one more than and the server has been heard.
void atTheDesk(WakeBench& bench) {
  bench.modemWorks();
  bench.world.backend.answered();
  REQUIRE(bench.oneWake().ending == Ending::kSlept);
}

// A person plugs the cable in and presses reset: a boot that finds a USB host, which is theirs.
void cableIn(WakeBench& bench) {
  bench.world.usb = true;
  bench.boot(interfaces::WokeBy::kNotFromSleep, ResetReason::kPowerOn);
  bench.v().begin();
  REQUIRE(bench.duty().wake().usb_host);
}

// The bench section's first three lines of every stall: the stall typed, `sleep 60`, the cable
// out. What the two commands printed goes into `said`.
void armAndLeave(WakeBench& bench, const char* line, Said* said) {
  cableIn(bench);
  (*said)[line] += bench.v().runLine(line);
  (*said)["stall"] += bench.v().runLine("stall");
  const int sleeps = bench.v().sleeper.sleeps;
  (void)bench.v().runLine("sleep 60");
  REQUIRE(bench.v().sleeper.sleeps == sleeps + 1);
  bench.world.usb = false;
}

// The boot after, read as the bench section reads it.
void readBack(WakeBench& bench, Said* said) {
  for (const char* line : {"journal", "wake", "reboots", "stall"}) {
    (*said)[line] += bench.v().runLine(line);
  }
}

// -- the document -------------------------------------------------------------------------------

struct Quoted {
  int at = 0;         // the line of the document
  std::string typed;  // the command whose output the words are in
  std::string words;
};

// The fenced blocks of docs/bench.md marked ```<name>: each line is `<what was typed> | <words>`.
std::vector<Quoted> quotedIn(const char* name) {
  const std::filesystem::path path =
      std::filesystem::path(TWINOAK_REPO_ROOT) / "docs" / "bench.md";
  std::ifstream in(path);
  REQUIRE_MESSAGE(in.good(), "cannot read docs/bench.md");
  const std::string fence = std::string("```") + name;
  std::vector<Quoted> out;
  std::string line;
  int number = 0;
  bool inside = false;
  while (std::getline(in, line)) {
    ++number;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::size_t first = line.find_first_not_of(' ');
    const std::string text = first == std::string::npos ? std::string() : line.substr(first);
    if (text.rfind("```", 0) == 0) {
      inside = text == fence;
      continue;
    }
    if (!inside || text.empty()) continue;
    const std::size_t bar = text.find(" | ");
    REQUIRE_MESSAGE(bar != std::string::npos, "docs/bench.md:" << number << " has no ` | `");
    Quoted q;
    q.at = number;
    q.typed = text.substr(0, bar);
    while (!q.typed.empty() && q.typed.back() == ' ') q.typed.pop_back();
    q.words = text.substr(bar + 3);
    out.push_back(q);
  }
  return out;
}

// Every line the section quotes for this stall is in what the firmware printed for that command.
void heldToTheDocument(const char* block, const Said& said, std::size_t at_least) {
  const std::vector<Quoted> quoted = quotedIn(block);
  const std::string which = block;
  CHECK_MESSAGE(quoted.size() >= at_least,
                "docs/bench.md quotes " << quoted.size() << " line(s) in its `" << which
                                        << "` block");
  for (const Quoted& q : quoted) {
    const Said::const_iterator it = said.find(q.typed);
    const bool typed = it != said.end();
    CHECK_MESSAGE(typed, "docs/bench.md:" << q.at << " quotes `" << q.typed
                                          << "`, which this test never typed");
    if (!typed) continue;
    CHECK_MESSAGE(has(it->second, q.words),
                  "docs/bench.md:" << q.at << " says `" << q.typed << "` prints\n    " << q.words
                                   << "\nand it printed\n"
                                   << it->second);
  }
}

}  // namespace

TEST_CASE("the grammar of stall: three stalls, off, and alone") {
  struct Row {
    const char* line;
    bool ok;
    bool word;
    std::uint8_t which;
  };
  const Row rows[] = {
      {"stall", true, false, 0},       {"stall off", true, true, 0},
      {"stall modem", true, true, 1},  {"stall main", true, true, 2},
      {"stall all", true, true, 3},    {"stall on", false, false, 0},
      {"stall unanswered", true, true, 4},
      {"stall modem now", false, false, 0}, {"stall everything", false, false, 0},
  };
  for (const Row& row : rows) {
    const core::console::Parsed p = core::console::parseLine(row.line);
    const std::string line = row.line;
    CHECK_MESSAGE(p.ok == row.ok, line << ": " << p.error);
    if (!row.ok) {
      CHECK_MESSAGE(has(p.error, "stall takes 'modem', 'main', 'all', 'unanswered' or 'off'"), line);
      continue;
    }
    CHECK_MESSAGE(p.command.verb == Verb::kStall, line);
    CHECK_MESSAGE(p.command.on == row.word, line);
    CHECK_MESSAGE(p.command.which == row.which, line);
  }
  // The parser's numbers are the kinds, by the words each side prints.
  CHECK(std::string(core::cycle::name(StallKind::kModem)) == "modem");
  CHECK(std::string(core::cycle::name(StallKind::kMain)) == "main");
  CHECK(std::string(core::cycle::name(StallKind::kAll)) == "all");
  CHECK(std::string(core::cycle::name(StallKind::kNone)) == "off");
  CHECK(std::string(core::cycle::name(StallKind::kUnanswered)) == "unanswered");
}

TEST_CASE("stall modem: the next wake with no host is ended in its first modem call, at that call's ceiling, by the second task - once") {
  WakeBench bench;
  atTheDesk(bench);
  const std::uint32_t midway_before = bench.v().wake_counters.totals().midway;
  Said said;
  armAndLeave(bench, "stall modem", &said);
  CHECK(has(said["stall modem"], "stall modem: armed, for one wake"));
  CHECK(has(said["stall"], "stall: `modem` is armed"));
  // The sleep did not take it: the take-down of a person's own wake is not stalled.
  CHECK(bench.duty().stall().armed() == StallKind::kModem);

  sim::ModemLibrary& library = bench.world.modem.library;
  const std::size_t reached_before = library.reached.size();
  REQUIRE(bench.wakeEndedByARestart());
  // By the second task, in the first call the wake made, at that call's ceiling to the second.
  CHECK(bench.v().watch.ended());
  const std::uint8_t call = bench.v().watch.endedInCall();
  REQUIRE(call != core::uplink::kCallNone);
  CHECK(bench.v().watch.endedAfterMs() == core::uplink::callCeilingMs(call));
  CHECK(std::string(core::uplink::callName(call)) == "begin");
  // The call was told to the second task and never reached the library: the door stalled.
  CHECK(library.reached.size() == reached_before);
  CHECK(bench.v().restart.asked == 1);
  CHECK(bench.v().sleeper.sleeps == 0);
  // Taken off before it stalled, and the wake's own record says what it was.
  CHECK(bench.duty().stall().armed() == StallKind::kNone);
  const core::cycle::WakeWhere where = bench.duty().progress().now();
  CHECK(where.step == 6);
  CHECK(where.doing == core::cycle::Doing::kStall);
  CHECK(std::string(where.what) == "stall modem");

  // -- the boot after: an ordinary wake that says what the one before was ----------------------
  bench.bootAfterRestart();
  CHECK(bench.v().health.thisBoot().requested == Restart::kModemCallStuck);
  CHECK(bench.duty().stall().armed() == StallKind::kNone);
  const Pass& pass = bench.v().run();
  CHECK(pass.reason == Wake::kWatchdog);
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kDone);
  CHECK(library.reached.size() > reached_before);
  CHECK(pass.ending == Ending::kSlept);
  CHECK(bench.v().restart.asked == 0);
  CHECK(bench.v().wake_counters.totals().midway == midway_before + 1);
  readBack(bench, &said);
  INFO(said["journal"]);
  INFO(said["wake"]);
  INFO(said["reboots"]);
  CHECK(has(said["journal"], "was ended in a modem call: `begin` did not return in 105 s"));
  CHECK(has(said["journal"], "it was in: step 6 (uplink), stalled on purpose by `stall modem`\n"));
  CHECK(has(said["wake"], "ended from outside its own task: `begin` did not return in 105 s"));
  CHECK(has(said["reboots"], "a modem call did not return"));
  CHECK(has(said["stall"], "stall: none armed"));
  heldToTheDocument("stall modem", said, 6);

  // And the wake after that is a timer's, and nobody's business.
  const Pass& next = bench.oneWake();
  CHECK(next.ending == Ending::kSlept);
  CHECK(next.reason == Wake::kTimer);
  CHECK(bench.v().restart.asked == 0);
  CHECK(bench.v().wake_counters.totals().midway == midway_before + 1);
}

// `stall unanswered` (task p25-03): no stall of the wake, and the desk's one way to the boot that
// only puts the modem down (core/cycle/modem_put_down.h, test_modem_put_down.cpp).
TEST_CASE("stall unanswered: the next wake with no host has its first modem call left unanswered, ends in one restart, and the boot after puts the modem down by a call and sleeps - once") {
  WakeBench bench;
  atTheDesk(bench);
  const core::cycle::WakeTotals totals_before = bench.v().wake_counters.totals();
  Said said;
  armAndLeave(bench, "stall unanswered", &said);
  CHECK(has(said["stall unanswered"], "stall unanswered: armed, for one wake"));
  CHECK(has(said["stall"], "stall: `unanswered` is armed"));
  CHECK(bench.duty().stall().armed() == StallKind::kUnanswered);

  sim::ModemLibrary& library = bench.world.modem.library;
  const std::size_t reached_before = library.reached.size();
  const int pulses_before = bench.world.modem_line.pulses;
  const int take_downs_before = bench.world.modem.take_downs;

  // -- the wake: nobody ends it. Its first call is out for thirty seconds and is not answered --
  const Pass& pass = bench.oneWake();
  CHECK(pass.outcomeOf(Step::kUplink) == Outcome::kFailed);
  CHECK(pass.reached == interfaces::Reached::kModemUnanswered);
  CHECK(library.reached.size() == reached_before);  // the library was never entered
  const core::uplink::Unanswered* what = bench.v().uplink.unanswered();
  REQUIRE(what != nullptr);
  CHECK(std::string(what->call) == "begin");
  CHECK(what->took_ms == core::cycle::kStallUnansweredMs);
  CHECK(what->on_purpose);
  CHECK(bench.world.modem_line.pulses == pulses_before + 1);
  CHECK_FALSE(bench.v().watch.ended());
  // Taken off before the call was left, and the wake ends in the one restart.
  CHECK(bench.duty().stall().armed() == StallKind::kNone);
  CHECK(pass.ending == Ending::kPutDown);
  CHECK(bench.v().restart.asked == 1);
  CHECK(bench.v().sleeper.sleeps == 0);
  CHECK(pass.spent_ms - pass.outside_ms <= core::cycle::kWakeBudgetMs);

  // -- the one boot more: the start, the take-down, the sleep ----------------------------------
  const core::cycle::SleepResult slept = bench.putDownBoot();
  const std::vector<std::string> both = {"begin", "setOpState"};
  CHECK(std::vector<std::string>(library.reached.begin() + static_cast<std::ptrdiff_t>(reached_before),
                                 library.reached.end()) == both);
  CHECK(bench.world.modem.take_downs == take_downs_before + 1);
  CHECK(bench.world.modem_line.pulses == pulses_before + 1);
  CHECK_FALSE(bench.world.modem.radioOn());
  CHECK(slept.slept());
  CHECK(bench.v().restart.asked == 0);
  CHECK(bench.duty().stall().armed() == StallKind::kNone);

  // -- the wake after: an ordinary one, and what a person reads in it ---------------------------
  const Pass& next = bench.oneWake();
  CHECK(next.reason == Wake::kTimer);
  CHECK(next.outcomeOf(Step::kUplink) == Outcome::kDone);
  CHECK(next.ending == Ending::kSlept);
  CHECK(bench.v().restart.asked == 0);
  CHECK(bench.put_down_boots == 1);
  // Two wakes were counted, both the timer's, and none as cut short: the boot between is no wake.
  const core::cycle::WakeTotals totals = bench.v().wake_counters.totals();
  CHECK(totals.timer == totals_before.timer + 2);
  CHECK(totals.midway == totals_before.midway);
  readBack(bench, &said);
  INFO(said["journal"]);
  INFO(said["wake"]);
  INFO(said["reboots"]);
  CHECK(has(said["journal"], "the modem did not answer `begin` - on purpose, by `stall unanswered`\n"));
  CHECK(has(said["journal"], "its modem had been reset by its line; one boot more to put it down by a call"));
  CHECK(has(said["journal"], "the library started and the take-down asked, in "));
  CHECK_FALSE(has(said["journal"], "it was in:"));
  CHECK_FALSE(has(said["journal"], "did not reach sleep"));
  CHECK(has(said["reboots"], "to put the modem down by a call, before the sleep"));
  CHECK(has(said["stall"], "stall: none armed"));
  heldToTheDocument("stall unanswered", said, 6);
}

TEST_CASE("stall unanswered waits for a wake that calls the modem, and does nothing at a cable") {
  WakeBench bench;
  atTheDesk(bench);
  cableIn(bench);
  (void)bench.v().runLine("stall unanswered");
  // At the cable: `lte up` is answered as it always was, and the stall stays armed.
  const std::string up = bench.v().runLine("lte up");
  INFO(up);
  CHECK(bench.v().uplink.unanswered() == nullptr);
  CHECK(bench.duty().stall().armed() == StallKind::kUnanswered);
  (void)bench.v().runLine("sleep 60");
  bench.world.usb = false;
  // A wake the band keeps from the modem: nothing is left unanswered, and it is still armed.
  bench.world.rak.battery_mv = 3300;
  CHECK(bench.oneWake().ending == Ending::kSlept);
  CHECK(bench.duty().stall().armed() == StallKind::kUnanswered);
  bench.world.rak.battery_mv = 4100;
  CHECK(bench.oneWake().ending == Ending::kPutDown);
  CHECK(bench.duty().stall().armed() == StallKind::kNone);
}

TEST_CASE("stall main: the next wake with no host blocks at step 5 and is ended at the wake's bound by the second task - once") {
  WakeBench bench;
  atTheDesk(bench);
  const std::uint32_t midway_before = bench.v().wake_counters.totals().midway;
  Said said;
  armAndLeave(bench, "stall main", &said);
  CHECK(has(said["stall main"], "stall main: armed, for one wake"));

  sim::ModemLibrary& library = bench.world.modem.library;
  const std::size_t reached_before = library.reached.size();
  bench.boot(interfaces::WokeBy::kTimer, ResetReason::kDeepSleepWake);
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
  // By the second task, at the bound, and in no modem call: the modem was never touched.
  CHECK(bench.v().watch.ended());
  CHECK(bench.v().watch.endedInCall() == core::uplink::kCallNone);
  const std::uint64_t lasted = bench.v().clock.nowMs() - began;
  CHECK(lasted >= kWakeBoundMs);
  CHECK(lasted < kWakeBoundMs + 2000);
  CHECK(library.reached.size() == reached_before);
  CHECK(bench.v().sleeper.sleeps == 0);
  CHECK(bench.duty().stall().armed() == StallKind::kNone);
  const core::cycle::WakeWhere where = bench.duty().progress().now();
  CHECK(where.step == core::cycle::kStallStep);
  CHECK(where.doing == core::cycle::Doing::kStall);
  CHECK(std::string(where.what) == "stall main");

  bench.bootAfterRestart();
  CHECK(bench.v().health.thisBoot().requested == Restart::kWakeOverrun);
  const Pass& pass = bench.v().run();
  CHECK(pass.reason == Wake::kWatchdog);
  CHECK(pass.ending == Ending::kSlept);
  CHECK(bench.v().restart.asked == 0);
  CHECK(bench.v().wake_counters.totals().midway == midway_before + 1);
  readBack(bench, &said);
  INFO(said["journal"]);
  INFO(said["wake"]);
  INFO(said["reboots"]);
  CHECK(has(said["journal"], "the wake before did not reach sleep (watchdog)"));
  CHECK(has(said["journal"], "it was in: step 5 (band), stalled on purpose by `stall main`\n"));
  CHECK_FALSE(has(said["journal"], "was ended in a modem call"));
  CHECK_FALSE(has(said["wake"], "ended from outside its own task"));
  CHECK(has(said["stall"], "stall: none armed"));
  heldToTheDocument("stall main", said, 5);

  const Pass& next = bench.oneWake();
  CHECK(next.ending == Ending::kSlept);
  CHECK(next.reason == Wake::kTimer);
  CHECK(bench.v().wake_counters.totals().midway == midway_before + 1);
}

TEST_CASE("stall all: the next wake with no host blocks, the second task asks nothing, and the chip's watchdog ends it a minute after the bound - once") {
  WakeBench bench;
  atTheDesk(bench);
  const std::uint32_t midway_before = bench.v().wake_counters.totals().midway;
  Said said;
  armAndLeave(bench, "stall all", &said);
  CHECK(has(said["stall all"], "stall all: armed, for one wake"));

  bench.boot(interfaces::WokeBy::kTimer, ResetReason::kDeepSleepWake);
  bench.v().begin();
  fakes::FakeChipWatchdog& chip = bench.world.chip_watchdog;
  chip.resets = true;
  // A restart would be seen: nobody asks for one.
  bench.v().restart.does_not_return = true;
  const std::uint64_t began = bench.v().clock.nowMs();
  bool reset = false;
  bool restarted = false;
  try {
    (void)bench.v().run();
  } catch (const fakes::FakeChipWatchdog::Reset&) {
    reset = true;
  } catch (const fakes::FakeRestart::Restarted&) {
    restarted = true;
  }
  chip.resets = false;
  bench.v().restart.does_not_return = false;
  CHECK_FALSE(restarted);
  REQUIRE(reset);
  CHECK(chip.fired == 1);
  // The second task was there, was asked every second of it, and had been stood down.
  CHECK(bench.v().watch.ask() == core::cycle::Asked::kStoodDown);
  CHECK_FALSE(bench.v().watch.ended());
  CHECK(bench.v().restart.asked == 0);
  CHECK(bench.v().sleeper.sleeps == 0);
  const std::uint64_t lasted = bench.v().clock.nowMs() - began;
  CHECK(lasted >= kWakeBoundMs + kChipMarginMs);
  CHECK(lasted < kWakeBoundMs + kChipMarginMs + 2000);
  CHECK(bench.duty().stall().armed() == StallKind::kNone);
  CHECK(std::string(bench.duty().progress().now().what) == "stall all");

  bench.boot(interfaces::WokeBy::kNotFromSleep, ResetReason::kChipWatchdog);
  bench.v().begin();
  CHECK(bench.v().health.thisBoot().requested == Restart::kNotRequested);
  CHECK(bench.duty().wake().chip_watchdog);
  const Pass& pass = bench.v().run();
  CHECK(pass.reason == Wake::kWatchdog);
  CHECK(pass.ending == Ending::kSlept);
  // The second task of the boot after is its own, and asks as ever.
  CHECK(bench.v().watch.ask() != core::cycle::Asked::kStoodDown);
  CHECK(bench.v().wake_counters.totals().midway == midway_before + 1);
  readBack(bench, &said);
  INFO(said["journal"]);
  INFO(said["wake"]);
  INFO(said["reboots"]);
  CHECK(has(said["journal"], "was ended by the chip's watchdog\n"));
  CHECK(has(said["journal"], "no task ended it at its bound; in step 5\n"));
  CHECK(has(said["journal"], "it was in: step 5 (band), stalled on purpose by `stall all`\n"));
  CHECK(has(said["wake"], "this wake: the chip's watchdog: nothing of this firmware answered\n"));
  CHECK(has(said["stall"], "stall: none armed"));
  heldToTheDocument("stall all", said, 6);

  const Pass& next = bench.oneWake();
  CHECK(next.ending == Ending::kSlept);
  CHECK(next.reason == Wake::kTimer);
  CHECK(bench.v().wake_counters.totals().midway == midway_before + 1);
}

TEST_CASE("an armed stall does nothing while a USB host is on the port, and nothing to cycle now") {
  for (const char* line : {"stall modem", "stall main", "stall all"}) {
    CAPTURE(std::string(line));
    WakeBench bench;
    atTheDesk(bench);
    cableIn(bench);
    (void)bench.v().runLine(line);
    const StallKind armed = bench.duty().stall().armed();
    REQUIRE(armed != StallKind::kNone);
    CHECK_FALSE(bench.duty().stall().wouldStallNow());

    // A person's own modem calls come back.
    sim::ModemLibrary& library = bench.world.modem.library;
    const std::size_t reached_before = library.reached.size();
    const std::string up = bench.v().runLine("lte up");
    CHECK(library.reached.size() > reached_before);
    CHECK(bench.duty().stall().armed() == armed);

    // And `cycle now` is a whole wake, all ten steps, ending in its sleep - with the stall still
    // armed afterwards, for the wake it is for.
    const int sleeps = bench.v().sleeper.sleeps;
    const std::string cycle = bench.v().runLine("cycle now");
    INFO(cycle);
    CHECK(has(cycle, "the wake: asleep"));
    CHECK(bench.v().sleeper.sleeps == sleeps + 1);
    CHECK(bench.v().restart.asked == 0);
    CHECK_FALSE(bench.v().watch.ended());
    CHECK(bench.duty().stall().armed() == armed);
    CHECK(bench.duty().progress().now().doing != core::cycle::Doing::kStall);
  }
}

TEST_CASE("an armed stall does nothing under stay, and nothing in a boot a cable was pulled from") {
  WakeBench bench;
  atTheDesk(bench);
  cableIn(bench);
  (void)bench.v().runLine("stall main");
  // The cable goes, in the boot that found one: that boot stays a person's.
  bench.world.usb = false;
  bench.v().sleeper.usb = false;
  CHECK_FALSE(bench.duty().stall().wouldStallNow());
  bench.duty().stall().atStep(core::cycle::kStallStep);  // returns
  CHECK(bench.duty().stall().armed() == StallKind::kMain);

  // A boot that finds no host, with `stay` typed before the cable went in the wake before it:
  // `stay` does not cross a boot, so this is the direct question.
  bench.boot(interfaces::WokeBy::kTimer, ResetReason::kDeepSleepWake);
  bench.v().begin();
  CHECK(bench.duty().stall().wouldStallNow());
  bench.duty().guard().stayAwake(true);
  CHECK_FALSE(bench.duty().stall().wouldStallNow());
  bench.duty().stall().atStep(core::cycle::kStallStep);  // returns
  CHECK(bench.duty().stall().armed() == StallKind::kMain);
  // And a step that is not the fifth never stalls, whatever is armed.
  bench.duty().guard().stayAwake(false);
  for (std::uint8_t step = 1; step <= 10; ++step) {
    if (step != core::cycle::kStallStep) bench.duty().stall().atStep(step);
  }
  CHECK(bench.duty().stall().armed() == StallKind::kMain);
}

TEST_CASE("stall off takes it off, and the wake after is an ordinary one") {
  WakeBench bench;
  atTheDesk(bench);
  cableIn(bench);
  (void)bench.v().runLine("stall all");
  CHECK(bench.duty().stall().armed() == StallKind::kAll);
  // One at a time: arming another replaces it.
  (void)bench.v().runLine("stall modem");
  CHECK(bench.duty().stall().armed() == StallKind::kModem);
  const std::string off = bench.v().runLine("stall off");
  CHECK(has(off, "stall off: none armed"));
  CHECK(bench.duty().stall().armed() == StallKind::kNone);
  CHECK(has(bench.v().runLine("stall"), "stall: none armed"));
  (void)bench.v().runLine("sleep 60");
  bench.world.usb = false;
  const Pass& pass = bench.oneWake();
  CHECK(pass.ending == Ending::kSlept);
  CHECK(bench.v().restart.asked == 0);
}

TEST_CASE("an armed stall crosses a sleep and a reset, and an emptied retained record has none") {
  WakeBench bench;
  atTheDesk(bench);
  cableIn(bench);
  (void)bench.v().runLine("stall main");
  // A reset with the cable still in: the stall is still armed, and still does nothing.
  cableIn(bench);
  CHECK(bench.duty().stall().armed() == StallKind::kMain);
  CHECK(has(bench.v().runLine("stall"), "stall: `main` is armed"));
  // A power cut: RTC memory is gone, and the stall with it.
  bench.world.powerCut();
  cableIn(bench);
  CHECK(bench.duty().stall().armed() == StallKind::kNone);
  bench.world.usb = false;
  CHECK(bench.oneWake().ending == Ending::kSlept);

  // And the record forgotten on purpose - the bench's own way to empty it - has none either.
  cableIn(bench);
  (void)bench.v().runLine("stall all");
  CHECK(bench.duty().stall().armed() == StallKind::kAll);
  bench.duty().progress().forget();
  bench.world.usb = false;
  bench.boot(interfaces::WokeBy::kTimer, ResetReason::kDeepSleepWake);
  bench.v().begin();
  CHECK(bench.duty().stall().armed() == StallKind::kNone);
  CHECK(bench.v().run().ending == Ending::kSlept);
}

TEST_CASE("stall modem waits for a wake that calls the modem") {
  // A wake the band keeps from the modem makes no call through the door, so there is nothing to
  // stall: the stall stays armed, the wake sleeps, and the first wake that does call is the one.
  WakeBench bench;
  atTheDesk(bench);
  Said said;
  armAndLeave(bench, "stall modem", &said);
  bench.world.rak.battery_mv = 3300;  // critical: no modem in this wake
  sim::ModemLibrary& library = bench.world.modem.library;
  const std::size_t reached_before = library.reached.size();
  const Pass& quiet = bench.oneWake();
  CHECK(quiet.ending == Ending::kSlept);
  REQUIRE(library.reached.size() == reached_before);
  CHECK(bench.v().restart.asked == 0);
  CHECK(bench.duty().stall().armed() == StallKind::kModem);
  // The battery is back, and the wake that starts the modem is the one.
  bench.world.rak.battery_mv = 4100;
  REQUIRE(bench.wakeEndedByARestart());
  CHECK(bench.v().watch.endedInCall() != core::uplink::kCallNone);
  CHECK(bench.duty().stall().armed() == StallKind::kNone);
}

TEST_CASE("the retained record carries a stall in three bits and nothing else of it moves") {
  // The record's own shape: 24 bytes as before, the two bits in the flags byte, and a wake's
  // every other write leaves them alone.
  fakes::FakeClock clock;
  fakes::FakeRetained retained;
  core::cycle::WakeProgress progress(retained, clock);
  CHECK(progress.stallArmed() == 0);  // not begun: none
  CHECK_FALSE(progress.armStall(2));
  progress.begin();
  CHECK(progress.stallArmed() == 0);
  CHECK(progress.armStall(3));
  CHECK(progress.armStall(4));        // the fourth kind (task p25-03)
  CHECK_FALSE(progress.armStall(8));  // three bits
  CHECK(progress.armStall(3));
  CHECK(progress.stallArmed() == 3);
  std::uint8_t bytes[core::cycle::kProgressBytes] = {};
  REQUIRE(retained.load(interfaces::RetainedSlot::kWakeProgress, bytes, sizeof bytes));
  CHECK((bytes[0] & core::cycle::kProgressStallMask) == 0x30);
  // As the wake goes: a step, a call, a job, the sleep.
  progress.atStep(4);
  progress.callIsOut("heartbeat");
  progress.callCameBack();
  progress.jobIsRunning("status", 2);
  progress.jobEnded();
  progress.waitingOnLink(true);
  progress.waitingOnLink(false);
  clock.advance(3000);
  progress.stillAwake();
  progress.reachedSleep();
  CHECK(progress.stallArmed() == 3);
  CHECK(progress.now().reached_sleep);
  // The boot after carries it into its own record, and that wake's record is otherwise new.
  core::cycle::WakeProgress next(retained, clock);
  next.begin();
  CHECK(next.before().reached_sleep);
  CHECK(next.stallArmed() == 3);
  CHECK_FALSE(next.now().reached_sleep);
  CHECK(next.now().step == 0);
  // The stall itself: taken off and written down in one.
  next.atStep(5);
  next.stalledBy("stall all");
  CHECK(next.stallArmed() == 0);
  const core::cycle::WakeWhere where = next.now();
  CHECK(where.doing == core::cycle::Doing::kStall);
  CHECK(where.step == 5);
  CHECK(where.endedMidway());
  char line[96] = {};
  (void)core::cycle::describeWhere(where, line, sizeof line);
  CHECK(std::string(line) == "step 5 (band), stalled on purpose by `stall all`");
  // And the boot after that has none.
  core::cycle::WakeProgress after(retained, clock);
  after.begin();
  CHECK(after.stallArmed() == 0);
  CHECK(after.before().doing == core::cycle::Doing::kStall);
}
