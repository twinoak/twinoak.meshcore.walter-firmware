// The heartbeat's `nextCheckInS` and the sleep (task p22-01, `docs/cycle.md`).
//
// The sleep is the interval less the wake, and the heartbeat goes out before the wake is over. So
// the two are apart by what the wake still did after it, and what the heartbeat promises is when
// the next wake begins.
#include <doctest.h>

#include <cstdint>
#include <string>

#include "agent/agent_bench.h"

using bench::AgentBench;
using core::cycle::Pass;

namespace {

constexpr std::uint32_t kHourS = core::power::kNormalMinutes * 60u;

std::uint32_t proposed(const std::string& heartbeat) {
  const std::string key = "\"nextCheckInS\":";
  const std::size_t at = heartbeat.find(key);
  REQUIRE(at != std::string::npos);
  return static_cast<std::uint32_t>(std::stoul(heartbeat.substr(at + key.size())));
}

}  // namespace

TEST_CASE("nextCheckInS is when the next wake is due, and the sleep is that less what the wake still did") {
  AgentBench bench(nullptr, false);
  bench.world.inService();
  bench.world.rak.battery_mv = 3800;
  bench.modemWorks();
  const Pass& pass = bench.oneWake();
  REQUIRE(bench.server().heartbeats.size() == 1);
  const std::uint32_t said = proposed(bench.server().heartbeats[0]);
  const std::uint32_t slept = bench.v().sleeper.last().seconds;
  const std::uint64_t next_began = bench.world.clock.nowMs();
  const std::uint64_t slept_from = next_began - slept * 1000ull;
  const std::uint64_t after_ms = slept_from - bench.server().heartbeats_at_ms[0];
  MESSAGE("said " << said << " s, slept " << slept << " s; the wake was " << pass.spent_ms
                  << " ms, " << after_ms << " ms of it after the heartbeat");
  CHECK(said < kHourS);
  // **They are not one number**: this is the shortest wake there is, and it is not over when the
  // heartbeat is.
  CHECK(said >= slept);
  // The proposal is taken when the exchange begins and the heartbeat arrives a call later, so the
  // promise is kept to within that call.
  const std::uint64_t promised = bench.server().heartbeats_at_ms[0] + said * 1000ull;
  CHECK(promised + 1000 >= next_began);
  CHECK(promised <= next_began + 5000);
}

TEST_CASE("the server's hour over an hour's band is no longer sleep: the beat is kept") {
  // meshmaster.dk answers the longer of the proposal and its own setting, an hour. The proposal is
  // the hour less the wake, so the answer is always the longer - and it is the hour the unit is on.
  AgentBench bench(nullptr, false);
  bench.world.inService();
  bench.world.rak.battery_mv = 3800;
  bench.modemWorks();
  bench.server().accept(kHourS);
  const Pass& pass = bench.oneWake();
  CHECK_FALSE(pass.lengthened);
  CHECK(pass.interval_s == kHourS);
  CHECK(pass.sleep.seconds < kHourS);
}

TEST_CASE("the server's hour over a full battery's quarter: wakes begin an hour apart") {
  // The unit in service: `plenty`, so it proposes fifteen minutes, and the hour is the server's.
  AgentBench bench(nullptr, false);
  bench.world.inService();
  bench.modemWorks();
  bench.server().accept(kHourS);
  std::uint64_t before = 0;
  for (int i = 0; i < 6; ++i) {
    const std::uint64_t began = bench.world.clock.nowMs();
    const Pass& pass = bench.oneWake();
    REQUIRE(pass.band == core::power::Band::kPlenty);
    CHECK(pass.lengthened);
    CHECK(pass.interval_s == kHourS);
    if (i > 0) {
      const std::uint64_t gap = began - before;
      CHECK_MESSAGE(gap + 500 >= kHourS * 1000ull, gap);
      CHECK_MESSAGE(gap <= kHourS * 1000ull + 500, gap);
    }
    before = began;
  }
}
