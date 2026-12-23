// A wake keeps its beat (task p22-01; `core/cycle/sleep.h`'s `kSleepAtLeastS`, `docs/cycle.md`).
//
// The unit in service slept its hour from the moment a wake **ended**, so its rhythm was the hour
// and the wake: 60.5 minutes, and an hourly reading that stepped over a whole clock hour about
// every two days. A wake is due one interval after the wake before it began. This file is that
// rule through whole wakes, and the sleeps it leaves alone.
#include <doctest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "core/cycle/cycle_bench.h"
#include "core/cycle/wake_bench.h"

using bench::WakeBench;
using core::cycle::Pass;
using core::cycle::SleepRefusal;

namespace {

bool has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

constexpr std::uint32_t kHourS = core::power::kNormalMinutes * 60u;

// One wake whose exchange takes `cost_ms`, and the moment it began on the world's clock.
std::uint64_t wakeOf(WakeBench& bench, std::uint32_t cost_ms) {
  bench.world.backend.cost_ms = cost_ms;
  const std::uint64_t began = bench.world.clock.nowMs();
  const Pass& pass = bench.oneWake();
  REQUIRE(pass.sleep.refusal == SleepRefusal::kNone);
  return began;
}

std::uint64_t apart(std::uint64_t a, std::uint64_t b) { return a > b ? a - b : b - a; }

}  // namespace

TEST_CASE("twenty-four wakes of 30 to 40 seconds on an hour's interval begin sixty minutes apart") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.rak.battery_mv = 3800;  // `normal`: the hour is the band's own
  std::vector<std::uint64_t> began;
  for (std::uint32_t i = 0; i < 24; ++i) {
    // The rest of the wake is the bench's modem and radio, a little over three seconds.
    began.push_back(wakeOf(bench, 27000u + i * 400u));
    const Pass& pass = bench.cycle().last();
    INFO("wake " << i << ", " << pass.spent_ms << " ms");
    CHECK(pass.spent_ms >= 30000);
    CHECK(pass.spent_ms <= 40000);
    CHECK(pass.interval_s == kHourS);
    CHECK(pass.sleep.seconds < kHourS);
    CHECK_FALSE(pass.lengthened);
  }
  began.push_back(bench.world.clock.nowMs());  // where the twenty-fifth would begin
  for (std::size_t i = 1; i < began.size(); ++i) {
    // The timer takes whole seconds, so to the nearest one: half a second either way.
    CHECK_MESSAGE(apart(began[i] - began[i - 1], kHourS * 1000ull) <= 500, i);
  }
}

TEST_CASE("a wake longer than its interval sleeps a minute, and the next wakes are an interval apart") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.rak.battery_mv = 4150;  // `plenty`: a quarter of an hour
  const std::uint32_t quarter_s = core::power::kPlentyMinutes * 60u;
  // A wake that took on twenty minutes of work: the bound is raised as an update raises it.
  bench.boot();
  bench.v().begin();
  bench.v().clock.delayMs(20u * 60u * 1000u);
  bench.world.backend.cost_ms = 50;
  const Pass& pass = bench.v().run();
  REQUIRE(pass.sleep.refusal == SleepRefusal::kNone);
  CHECK(pass.sleep.seconds == core::cycle::kSleepAtLeastS);
  CHECK(bench.v().sleeper.last().seconds == 60);

  const std::uint64_t first = wakeOf(bench, 5000);
  const std::uint64_t second = wakeOf(bench, 5000);
  const std::uint64_t third = wakeOf(bench, 5000);
  CHECK(apart(second - first, quarter_s * 1000ull) <= 500);
  CHECK(apart(third - second, quarter_s * 1000ull) <= 500);
}

TEST_CASE("the sleep is never under a minute, and a wake just inside its interval sleeps the minute too") {
  bench::CycleBench b;
  b.boot();
  const core::cycle::Sleep& sleep = b.duty().sleeper();
  const std::uint64_t now = b.v().clock.nowMs();
  b.v().clock.delayMs(static_cast<std::uint32_t>(100000u - now));  // awake 100 s
  CHECK(sleep.dueIn(900) == 800);
  CHECK(sleep.dueIn(161) == 61);
  CHECK(sleep.dueIn(160) == 60);
  CHECK(sleep.dueIn(159) == 60);
  CHECK(sleep.dueIn(100) == 60);
  CHECK(sleep.dueIn(1) == 60);
}

TEST_CASE("a sleep a person asked for is counted from when they asked") {
  bench::CycleBench b;
  b.world.rak.battery_mv = 3800;
  b.boot();
  b.v().begin();
  REQUIRE(b.duty().readPower());
  (void)b.duty().decide();
  b.v().clock.delayMs(120000);
  SUBCASE("`sleep now` is the whole interval") {
    CHECK(b.duty().sleepNow(true).seconds == kHourS);
  }
  SUBCASE("`sleep <seconds>` is the seconds") {
    CHECK(b.duty().sleepFor(600).seconds == 600);
  }
  SUBCASE("and the wake's own is what is left of it") {
    const core::cycle::SleepResult r = b.duty().sleepNow();
    CHECK(r.interval_s == kHourS);
    CHECK(r.seconds <= kHourS - 120);
    CHECK(r.seconds >= kHourS - 125);
  }
}

TEST_CASE("a fault's doubled sleep is the whole of it, from the wake's end") {
  bench::CycleBench b;
  b.world.rak.battery_mv = 4100;
  b.boot(interfaces::WokeBy::kNotFromSleep, core::health::ResetReason::kPanic);
  b.v().begin();
  REQUIRE(b.duty().readPower());
  REQUIRE(b.duty().decide().fault_doublings == 1);
  b.v().clock.delayMs(120000);
  CHECK(b.duty().sleepNow().seconds == 2 * core::power::kPlentyMinutes * 60u);
}

TEST_CASE("a shortened sleep and a wait are the whole of theirs, from the wake's end") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.rak.battery_mv = 3800;
  bench.world.backend.cost_ms = 30000;
  SUBCASE("a download half done: five minutes") {
    bench.world.rak.battery_mv = 4150;
    const bench::Candidate release{"store-resume"};
    REQUIRE(bench.world.images.open(core::image::Which::kCandidate, core::board::Slot{0}, release) ==
            core::image::StoreError::kNone);
    REQUIRE(bench.world.images.store.write(release.file.data(), core::image::kResumeStep + 4096) ==
            core::image::StoreError::kNone);
    bench.world.images.store.abandonWrite();
    const Pass& pass = bench.oneWake();
    REQUIRE(pass.shortened);
    CHECK(pass.sleep.seconds == core::cycle::kDownloadMinutes * 60u);
  }
  SUBCASE("a wait longer than the interval") {
    bench.world.backend.sentNothing(interfaces::Reached::kWait, 7200);
    const Pass& pass = bench.oneWake();
    REQUIRE(pass.lengthened);
    CHECK(pass.sleep.seconds == 7200);
  }
  SUBCASE("a wait the interval covered and what is left of it does not") {
    bench.world.backend.sentNothing(interfaces::Reached::kWait, kHourS - 5);
    const Pass& pass = bench.oneWake();
    CHECK(pass.lengthened);
    CHECK(pass.sleep.seconds == kHourS - 5);
  }
}

TEST_CASE("the interval and the sleep are both said, where they differ") {
  WakeBench bench;
  bench.modemWorks();
  bench.world.rak.battery_mv = 3800;
  bench.boot();
  bench.v().begin();
  (void)bench.duty().readPower();
  (void)bench.duty().decide();
  bench.v().clock.delayMs(30000);
  const std::uint32_t sleep_s = bench.duty().sleepIfNow();
  REQUIRE(sleep_s < kHourS);
  const std::string line = "  interval 3600 s, counted from this wake's start: a sleep now would be " +
                           std::to_string(sleep_s) + " s\n";
  CHECK(has(bench.v().runLine("status"), line.c_str()));
  CHECK(has(bench.v().runLine("wake"), line.c_str()));

  // The journal's line, whose first sleep after a power cut is always written.
  const core::cycle::SleepResult r = bench.duty().sleepNow();
  REQUIRE(r.journalled);
  const std::string journal = bench.v().runLine("journal");
  INFO(journal);
  CHECK(has(journal, " s of an interval of 3600 s, band normal"));
}

TEST_CASE("an entry an earlier build wrote reads back with its sleep as its interval") {
  core::cycle::Payload p{};
  p.what = core::cycle::Wrote::kSleeping;
  p.interval_s = 3600;
  p.every_s = 9999;  // past the end of what that build wrote
  std::uint8_t bytes[core::cycle::kPayloadBytes];
  core::cycle::encode(p, bytes);
  core::update::Entry e{};
  e.kind = core::update::kind::kDutyCycle;
  for (std::size_t i = 0; i < core::cycle::kPayloadBytes; ++i) e.payload[i] = bytes[i];
  core::cycle::Payload back{};
  e.size = core::cycle::kPayloadBytes;
  REQUIRE(core::cycle::decode(e, &back));
  CHECK(back.every_s == 9999);
  e.size = core::cycle::kPayloadBytesV1;
  REQUIRE(core::cycle::decode(e, &back));
  CHECK(back.interval_s == 3600);
  CHECK(back.every_s == 3600);
}
