// A unit being built wakes every five minutes (task p21-01; `core/power/interval_policy.h`'s
// `kBeingBuiltMinutes`, `core/cycle/duty_cycle.h`'s `beingBuilt()`, `docs/power.md`).
//
// On 23 December 2026 two units were given their radios' base and first image from meshmaster.dk
// with no cable after the token, and it took three presses of the reset button on each: a radio
// with no application has no gauge, the band is `no-reading`, and that band sleeps an hour. So
// everything pressed on the page waited up to an hour for the unit, or for a hand.
//
// The rule is two questions, asked of the store and of the settings where the interval is chosen
// and not of a flag anybody has to clear: **a token**, so a wake can reach the server at all, and
// **no golden image in the radio's slot**, so the radio has never been installed by this unit. The
// policy is a pure function and only takes the answer
// (`host_test/core/power/test_interval_policy.cpp` is the table); this file is the two questions
// through a whole wake - what the heartbeat promises, what the console says, and what the journal
// writes down.
#include <doctest.h>

#include <string>

#include "agent/agent_bench.h"
#include "core/image/store_bench.h"

using bench::AgentBench;
using bench::Candidate;
using core::cycle::Pass;
using core::image::Which;

namespace {

bool has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

// A unit out of the factory with **nothing typed**: no URL, no token. `server.url` has a default
// and `server.token` unset is a unit that makes no call at all (task p20-01).
void nothingTyped(bench::WakeWorld& w) {
  w.kv.erase("srv_url");
  w.kv.erase("srv_token");
}

constexpr std::uint32_t kFiveMinutes = core::power::kBeingBuiltMinutes * 60u;

}  // namespace

TEST_CASE("a unit with a token and no golden image wakes every five minutes and says why") {
  // The unit of 23 December, as far as this bench can carry it: a token typed, and no golden image
  // for the radio's slot. The radio of this bench answers, so the band is a real `plenty` - which
  // is the harder case, because `plenty`'s own quarter of an hour is the shortest band there is.
  AgentBench bench(nullptr, /*with_chip=*/false);
  bench.modemWorks();
  const Pass& pass = bench.oneWake();

  REQUIRE(pass.band == core::power::Band::kPlenty);
  CHECK(pass.interval_s == kFiveMinutes);
  CHECK(pass.decision.being_built);
  CHECK(pass.decision.band_minutes == core::power::kPlentyMinutes);
  CHECK(bench.duty().beingBuilt());

  // **The heartbeat says it**, so meshmaster.dk's *expected back* and its health are right.
  REQUIRE(bench.server().heartbeats.size() == 1);
  CHECK(has(bench.server().heartbeats[0], "\"nextCheckInS\":300"));
  CHECK(bench.server().lastAccepted() == 300);

  // **The unit says why**, in the same words in all three places.
  const std::string status = bench.v().runLine("status");
  INFO(status);
  CHECK(has(status, "next wake: 5 min, band plenty (being built)"));
  const std::string said = bench.v().runLine("wake");
  INFO(said);
  CHECK(has(said, "being built: a token and no golden image: this unit wakes every 5 min"));
  const std::string power = bench.v().runLine("power");
  INFO(power);
  CHECK(has(power, "from being built: a token and no golden image and not the band's 15 min"));
}

TEST_CASE("the journal's duty-cycle line names the five minutes where the wake had news to write") {
  // A wake with news - the first sleep after a power cut is always news - writes the duty cycle's
  // own entry, and the entry carries the flag. It is **not** news on its own: a line every five
  // minutes would wrap the journal's 1024 entries in three and a half days.
  AgentBench bench(nullptr, /*with_chip=*/false);
  bench.modemWorks();
  (void)bench.oneWake();
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, "duty cycle, sleeping for 300 s"));
  CHECK(has(journal, "being built: a token and no golden image"));
}

TEST_CASE("a unit with no token sleeps as before") {
  // No token is no call, whatever `server.url` says, so waking such a unit every five minutes buys
  // nothing and costs the pack twelve times the wakes. The band's own interval, and the console
  // says nothing about being built.
  AgentBench bench(nullptr, /*with_chip=*/false, nothingTyped);
  bench.modemWorks();
  const Pass& pass = bench.oneWake();

  REQUIRE(pass.band == core::power::Band::kPlenty);
  CHECK(pass.interval_s == core::power::kPlentyMinutes * 60u);
  CHECK_FALSE(pass.decision.being_built);
  CHECK_FALSE(bench.duty().beingBuilt());
  CHECK(bench.server().heartbeats.empty());  // nothing was sent: there is nothing to send with
  CHECK(has(bench.v().runLine("status"), "next wake: 15 min, band plenty;"));
  CHECK_FALSE(has(bench.v().runLine("wake"), "being built"));
}

TEST_CASE("the wake after the first install has committed sleeps by the battery again") {
  // The whole reason the rule asks the store: there is nothing for anybody to clear. A golden
  // image in the slot is what a committed first install leaves, and the very next wake is the
  // band's own.
  AgentBench bench(nullptr, /*with_chip=*/false);
  bench.modemWorks();
  REQUIRE(bench.oneWake().interval_s == kFiveMinutes);

  bench.world.inService();
  const Pass& after = bench.oneWake();
  CHECK(after.band == core::power::Band::kPlenty);
  CHECK(after.interval_s == core::power::kPlentyMinutes * 60u);
  CHECK_FALSE(after.decision.being_built);
  CHECK_FALSE(bench.duty().beingBuilt());
  // ... and what is left of it from this wake's start, which is the beat (task p22-01).
  CHECK(bench.server().lastAccepted() < after.interval_s);
  CHECK(bench.server().lastAccepted() > after.interval_s - 30u);
}

TEST_CASE("a set wake.interval wins over the five minutes, through a whole wake") {
  AgentBench bench(nullptr, /*with_chip=*/false);
  bench.modemWorks();
  char err[96] = {};
  REQUIRE(bench.v().settings.put(core::settings::def(core::settings::Key::kWakeInterval), "45", err,
                                 sizeof err));
  const Pass& pass = bench.oneWake();
  CHECK(pass.interval_s == 45u * 60u);
  CHECK(pass.decision.overridden);
  CHECK_FALSE(pass.decision.being_built);
  CHECK(has(bench.v().runLine("status"), "next wake: 45 min, band plenty (wake.interval);"));
}

TEST_CASE("a sinking pack keeps its own interval while the unit is being built") {
  // `saving` and `critical` are readings, and a half-built unit is not a reason to spend twelve
  // times the attaches on a pack that is on the steep part of the curve. `no-reading` is not a
  // reading - it is the absence of the one thing that could report it - which is the case the task
  // was written for and the case the first test above covers.
  AgentBench bench(nullptr, /*with_chip=*/false);
  bench.world.rak.battery_mv = 3500;
  bench.modemWorks();
  const Pass& pass = bench.oneWake();
  REQUIRE(pass.band == core::power::Band::kSaving);
  CHECK(pass.interval_s == core::power::kSavingMinutes * 60u);
  CHECK_FALSE(pass.decision.being_built);
  // The question itself still answers yes - the unit *is* being built - and it is the band that
  // keeps its interval, which is what `wake` says and `power` does not.
  CHECK(bench.duty().beingBuilt());
}

TEST_CASE("a radio that answers nothing: the band is no-reading and the five minutes are in force") {
  // The state the two units of 23 December were in between the base and the first install: a radio
  // with a bootloader and no application answers neither HELLO nor POWER_GET, so there is no gauge
  // at all - and an hour of that is what the reset button was pressed to get out of.
  AgentBench bench(nullptr, /*with_chip=*/false);
  bench.modemWorks();
  bench.world.rak.deaf = true;  // a radio whose firmware is gone, which is one with no application
  const Pass& pass = bench.oneWake();
  REQUIRE(pass.band == core::power::Band::kUnknown);
  CHECK(pass.interval_s == kFiveMinutes);
  CHECK(pass.decision.being_built);
  CHECK(pass.decision.band_minutes == core::power::kUnknownMinutes);
  REQUIRE_FALSE(bench.server().heartbeats.empty());
  CHECK(has(bench.server().heartbeats.back(), "\"nextCheckInS\":300"));
  CHECK(has(bench.v().runLine("status"), "next wake: 5 min, band no-reading (being built)"));
}
