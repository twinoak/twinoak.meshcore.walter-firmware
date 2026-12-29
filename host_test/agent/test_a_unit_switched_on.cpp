// A unit that is switched on checks in at once (task p24-03; `core/cycle/wake_reason.h`'s
// `kSwitchedOnSleepS`, `walter_agent/agent_backend.h`'s `LaidAside::kSwitchedOn`,
// `docs/cycle.md`).
//
// On 29 December 2026 two units were switched on after five days off and meshmaster.dk heard
// nothing from either; the same day the unit in service was restarted by its module's button,
// twice, and each time it brought its modem up, sent nothing - *a wait still owed, 49 s*, then
// *104 s*, *(the time away: nothing measured it)* - and slept a quarter of an hour. A failed call
// leaves a wait behind, and a power-on has nothing to measure the time away with.
//
// So, over the real `AgentBackend` and the real library: **a power-on owes no wait**, and until the
// server has answered once the sleep is **a minute, three times at the most**. The other half of
// the file is everything that did not change: a watchdog, a crash, a restart that was asked for, a
// band without the modem, a unit without a token, and a wait the server itself named.
#include <doctest.h>

#include <string>

#include "agent/agent_bench.h"

using bench::AgentBench;
using core::cycle::Pass;
using core::cycle::Wake;
using core::health::ResetReason;
namespace cyc = core::cycle;
namespace power = core::power;

namespace {

bool has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

constexpr std::uint32_t kPlentyS = power::kPlentyMinutes * 60u;

// Heartbeats put on the wire, answered or not.
int heartbeatsSent(AgentBench& bench) {
  int n = 0;
  for (const std::string& call : bench.server().calls) n += call == "/agent/v1/heartbeat";
  return n;
}

// How many entries the journal has about the first of the short sleeps.
int switchedOnEntries(AgentBench& bench) {
  int found = 0;
  core::update::Cursor cursor;
  core::update::Entry e;
  bool more = bench.v().journal.first(&cursor, &e);
  while (more) {
    cyc::Payload p;
    if (cyc::decode(e, &p) && p.what == cyc::Wrote::kSwitchedOn) ++found;
    more = bench.v().journal.previous(&cursor, &e);
  }
  return found;
}

// A unit in service, so that the policy's interval is the band's and not a unit being built's.
void inService(bench::WakeWorld& w) { w.inService(); }

// The wait the unit of 29 December owed, in its store: a call the server refused for 104 seconds.
void aWaitOf104Seconds(AgentBench& bench) {
  bench.modemWorks();
  bench.server().failWith(503, "104");
  interfaces::BackendAnswer out;
  REQUIRE(bench.exchange(bench::knowledgeFor(power::Band::kPlenty), 1800, &out) ==
          interfaces::Exchanged::kFailed);
  REQUIRE(bench.half().loop.state().holdForMs > 100u * 1000u);
  bench.server().answerAgain();
}

// The switch, off and on again: RTC memory is gone, and the first wake of the boot after.
const Pass& switchedOffAndOn(AgentBench& bench) {
  bench.world.powerCut();
  const Pass& pass = bench.firstWake();
  REQUIRE(pass.reason == Wake::kPowerOn);
  return pass;
}

// A whole wake after a restart, whatever sort it was.
const Pass& wakeAfter(AgentBench& bench, ResetReason reset,
                      core::health::Restart asked = core::health::Restart::kNotRequested) {
  bench.boot(interfaces::WokeBy::kNotFromSleep, reset, asked);
  bench.v().begin();
  return bench.v().run();
}

}  // namespace

// -- a power-on owes no wait -----------------------------------------------------------------------

TEST_CASE("a power-on boot whose stored state owes 104 s sends its heartbeat in that wake") {
  AgentBench bench(nullptr, false, inService);
  aWaitOf104Seconds(bench);
  const int before = heartbeatsSent(bench);
  const Pass& pass = switchedOffAndOn(bench);

  CHECK(pass.reached == interfaces::Reached::kAnswered);
  CHECK(heartbeatsSent(bench) == before + 1);
  CHECK(bench.half().backend.holdLaidAsideMs() > 100u * 1000u);
  CHECK(std::string(bench.half().backend.holdLaidAsideWhy()) == "this Walter was switched on");
  CHECK(has(bench.v().runLine("agent state"),
            " s of a wait was laid aside: this Walter was switched on\n"));
}

TEST_CASE("a power-on lays the wait aside and nothing else of the library's state") {
  AgentBench bench(nullptr, false, inService);
  aWaitOf104Seconds(bench);
  const mm::WakeState saved = bench.half().loop.state();
  bench.world.powerCut();
  bench.boot(interfaces::WokeBy::kNotFromSleep, ResetReason::kPowerOn);
  const mm::WakeState now = bench.half().loop.state();
  CHECK(now.holdForMs == 0);
  CHECK(now.backoffMs == saved.backoffMs);
  CHECK(now.consecutiveFailures == saved.consecutiveFailures);
  CHECK(now.counters.httpFailures == saved.counters.httpFailures);
  CHECK(now.pollIntervalS == saved.pollIntervalS);
}

TEST_CASE("a watchdog boot, a crash boot, a brown-out and a boot after `reboot` with the same state send nothing") {
  AgentBench bench(nullptr, false, inService);
  aWaitOf104Seconds(bench);
  const int before = heartbeatsSent(bench);
  Wake expected = Wake::kUnknown;
  const Pass* pass = nullptr;
  SUBCASE("the chip's watchdog") {
    expected = Wake::kWatchdog;
    pass = &wakeAfter(bench, ResetReason::kWatchdog);
  }
  SUBCASE("this firmware's own bound on a wake") {
    expected = Wake::kWatchdog;
    pass = &wakeAfter(bench, ResetReason::kSoftware, core::health::Restart::kWakeOverrun);
  }
  SUBCASE("a panic") {
    expected = Wake::kCrash;
    pass = &wakeAfter(bench, ResetReason::kPanic);
  }
  SUBCASE("a brown-out") {
    expected = Wake::kCrash;
    pass = &wakeAfter(bench, ResetReason::kBrownout);
  }
  SUBCASE("a person's `reboot`") {
    expected = Wake::kReset;
    pass = &wakeAfter(bench, ResetReason::kSoftware, core::health::Restart::kConsole);
  }
  REQUIRE(pass != nullptr);
  REQUIRE(pass->reason == expected);
  CHECK(pass->reached == interfaces::Reached::kWait);
  CHECK(heartbeatsSent(bench) == before);
  CHECK(bench.half().backend.holdLaidAsideMs() == 0);
}

TEST_CASE("a power-on whose modem finds no network: the wake a minute later owes the old wait no more") {
  // The exchange that saves the library's state is never reached in the first wake, so the wait
  // has to be out of the store before it.
  AgentBench bench(nullptr, false, inService);
  aWaitOf104Seconds(bench);
  const int before = heartbeatsSent(bench);
  bench.modemSilent();
  const Pass& first = switchedOffAndOn(bench);
  REQUIRE(first.reached == interfaces::Reached::kNoUplink);
  CHECK(first.sleep.seconds == cyc::kSwitchedOnSleepS);
  CHECK(heartbeatsSent(bench) == before);

  bench.modemWorks();
  const Pass& second = bench.oneWake();
  CHECK(second.reached == interfaces::Reached::kAnswered);
  CHECK(heartbeatsSent(bench) == before + 1);
}

// -- a minute, until the server has answered -------------------------------------------------------

TEST_CASE("a power-on wake whose heartbeat failed sleeps 60 s, and so do the next two; the fourth sleeps the policy's interval") {
  AgentBench bench(nullptr, false, inService);
  bench.modemWorks();
  bench.server().away(true);

  const Pass* pass = &switchedOffAndOn(bench);
  const std::uint32_t bound = pass->bound_ms;
  for (unsigned more = 2;; --more) {
    INFO("minutes left after this one: " << more);
    // Each of these wakes really asked: a wait of the library's own, longer than the minute from
    // the second failure on, would have made the next wake one that sends nothing.
    CHECK(pass->exchanged == interfaces::Exchanged::kFailed);
    CHECK(pass->sleep.refusal == cyc::SleepRefusal::kNone);
    CHECK(pass->sleep.seconds == 60);
    CHECK(pass->interval_s == 60);
    CHECK(pass->bound_ms == bound);  // no bound of a wake moves
    char line[224] = {};
    (void)cyc::recordLine(*pass, line, sizeof line);
    INFO(line);
    CHECK(has(line, "next 1 min"));
    CHECK(has(line, (", switched on and not heard yet: " + std::to_string(more) + " more").c_str()));
    if (more == 0) break;
    pass = &bench.oneWake();
  }
  CHECK(bench.duty().reason().switchedOnSleepsLeft() == 0);

  const Pass& fourth = bench.oneWake();
  CHECK(fourth.exchanged == interfaces::Exchanged::kFailed);
  CHECK(fourth.interval_s == kPlentyS);
  CHECK(fourth.sleep.seconds > kPlentyS - 120u);
  CHECK(fourth.switched_on == 0);
  // The backoff those wakes ran up is the library's again, and goes on from where it was.
  CHECK(bench.half().loop.state().consecutiveFailures >= 4);

  // The journal says it at the first of them and not again.
  CHECK(switchedOnEntries(bench) == 1);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "duty cycle, switched on, not heard by the server yet: a minute, 2 more; "
                     "woke by power-on"));
}

TEST_CASE("a power-on wake whose heartbeat was answered sleeps the policy's interval, on the beat") {
  AgentBench bench(nullptr, false, inService);
  bench.modemWorks();
  const Pass& pass = switchedOffAndOn(bench);

  CHECK(pass.reached == interfaces::Reached::kAnswered);
  CHECK(pass.interval_s == kPlentyS);
  CHECK(pass.sleep.interval_s == kPlentyS);
  CHECK(pass.sleep.seconds < kPlentyS);  // less the wake, which is the beat (task p22-01)
  CHECK(pass.sleep.seconds > kPlentyS - 120u);
  CHECK(pass.switched_on == 0);
  CHECK(switchedOnEntries(bench) == 0);
  // The heartbeat went out saying the ordinary interval and not the minute.
  CHECK(bench.server().lastAccepted() > kPlentyS - 120u);

  // And it is settled: a later wake that fails is an ordinary wake that failed.
  bench.server().away(true);
  const Pass& later = bench.oneWake();
  CHECK(later.exchanged == interfaces::Exchanged::kFailed);
  CHECK(later.interval_s == kPlentyS);
}

TEST_CASE("the second wake is answered: the third minute is never slept") {
  AgentBench bench(nullptr, false, inService);
  bench.modemWorks();
  bench.server().away(true);
  REQUIRE(switchedOffAndOn(bench).sleep.seconds == 60);
  bench.server().away(false);
  const Pass& second = bench.oneWake();
  CHECK(second.reached == interfaces::Reached::kAnswered);
  CHECK(second.interval_s == kPlentyS);
  CHECK(bench.duty().reason().switchedOnSleepsLeft() == 0);
}

TEST_CASE("any call that came back 2xx is the server answering, the heartbeat or not") {
  AgentBench bench(nullptr, false, inService);
  bench.modemWorks();
  bench.server().failRoute("/heartbeat", 500);
  const Pass& pass = switchedOffAndOn(bench);
  REQUIRE(pass.exchanged == interfaces::Exchanged::kFailed);
  REQUIRE(bench.half().server.uplinkCounters().ok > 0);  // the config call
  CHECK(pass.interval_s == kPlentyS);
  CHECK(pass.switched_on == 0);
}

TEST_CASE("a wait the server named after the power-on is the server's: it is slept, and it is counted") {
  AgentBench bench(nullptr, false, inService);
  bench.modemWorks();
  bench.server().failWith(503, "300");
  const Pass& pass = switchedOffAndOn(bench);
  CHECK(pass.sleep.seconds >= 295);
  CHECK(pass.sleep.seconds <= 300);
  CHECK(pass.lengthened);
  CHECK(bench.duty().reason().switchedOnSleepsLeft() == 2);
  CHECK(switchedOnEntries(bench) == 0);  // it was not a minute
}

TEST_CASE("a unit being built sleeps the shorter of the two: the minute, and then its five") {
  AgentBench bench(nullptr, false);  // a token and no golden image
  bench.modemWorks();
  bench.server().away(true);
  CHECK(switchedOffAndOn(bench).sleep.seconds == 60);
  CHECK(bench.oneWake().sleep.seconds == 60);
  CHECK(bench.oneWake().sleep.seconds == 60);
  CHECK(bench.oneWake().interval_s == power::kBeingBuiltMinutes * 60u);
}

// -- where nothing changed ---------------------------------------------------------------------------

TEST_CASE("in a band whose next wake may not use the modem a power-on wake sleeps what it slept before") {
  AgentBench bench(nullptr, false, inService);
  bench.modemWorks();
  bench.server().away(true);
  std::uint32_t minutes = 0;
  SUBCASE("critical: no modem at all") {
    bench.world.rak.battery_mv = 3300;
    minutes = power::kCriticalMinutes;
  }
  SUBCASE("saving: this wake's modem was the one of four") {
    bench.world.rak.battery_mv = 3500;
    minutes = power::kSavingMinutes;
  }
  const Pass& pass = switchedOffAndOn(bench);
  REQUIRE(pass.decision.band_minutes == minutes);
  CHECK(pass.interval_s == minutes * 60u);
  CHECK(pass.sleep.interval_s == minutes * 60u);
  CHECK(pass.switched_on == 0);
  CHECK(switchedOnEntries(bench) == 0);
}

TEST_CASE("on a unit with no token a power-on wake sleeps what it slept before") {
  AgentBench bench(nullptr, false, [](bench::WakeWorld& w) {
    w.inService();
    w.kv.erase("srv_token");
  });
  bench.modemWorks();
  const Pass& pass = switchedOffAndOn(bench);
  CHECK(pass.reached == interfaces::Reached::kNotConfigured);
  CHECK(pass.interval_s == kPlentyS);
  CHECK(pass.sleep.interval_s == kPlentyS);
  CHECK(pass.switched_on == 0);
}

TEST_CASE("a sleep a person typed is the seconds they typed, and spends none of the three") {
  AgentBench bench(nullptr, false, inService);
  bench.modemWorks();
  bench.world.powerCut();
  bench.boot(interfaces::WokeBy::kNotFromSleep, ResetReason::kPowerOn);
  bench.v().begin();
  CHECK(bench.duty().sleepFor(600).seconds == 600);
  CHECK(bench.duty().reason().switchedOnSleepsLeft() == cyc::kSwitchedOnSleeps);
}

TEST_CASE("a restart begins none of them: a watchdog wake that fails sleeps by the policy") {
  AgentBench bench(nullptr, false, inService);
  bench.modemWorks();
  bench.server().away(true);
  bench.world.powerCut();
  const Pass& pass = wakeAfter(bench, ResetReason::kWatchdog);
  REQUIRE(pass.exchanged == interfaces::Exchanged::kFailed);
  CHECK(pass.switched_on == 0);
  CHECK(pass.interval_s >= kPlentyS);  // doubled, as a fault's interval is
}
