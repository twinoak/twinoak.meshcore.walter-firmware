// A result that becomes owed during a wake is posted in that wake (task p26-04), on the wake
// bench with the scripted meshmaster.dk and a simulated nRF52840 behind the RAK.
//
// `test_a_result_that_is_owed_goes_first.cpp` is the trial that only waited for its heartbeat: its
// result goes straight after the first one. A trial whose **radio** has not said HELLO by then has
// nothing to post yet; it is confirmed later in the same wake, and until this task its result went
// as the third call of the next one. There are two places it can end:
//
//   inside the exchange   the radio answers while the library's wake runs, and the steps behind
//                         the wake confirm;
//   at step 9             the wake's own heartbeat failed, which ends the exchange; the trial asks
//                         for one more (task p14-05), it is answered, and the trial is confirmed.
//
// In both the result is on the server in that wake, **once**, and the next wake posts none. And a
// late post that fails, or that the modem's shut door never lets out, is not tried twice in its
// wake and goes third in the next, as every owed result does.
#include <doctest.h>

#include <functional>
#include <string>
#include <vector>

#include "agent/agent_bench.h"
#include "fixtures/manifest_files.h"
#include "sim/quiet_repeater.h"

using bench::AgentBench;
using bench::Candidate;
using core::image::Which;
namespace upd = core::update;

namespace {

const char kHeartbeat[] = "/agent/v1/heartbeat";
const char kClaim[] = "/agent/v1/jobs/claim";
const char kObservations[] = "/agent/v1/observations";
const char kResultOf22[] = "/agent/v1/jobs/22/result";

int placeOf(const std::vector<std::string>& calls, const std::string& route) {
  for (std::size_t i = 0; i < calls.size(); ++i) {
    if (calls[i] == route) return static_cast<int>(i);
  }
  return -1;
}

int countOf(const std::vector<std::string>& calls, const std::string& route) {
  int n = 0;
  for (const std::string& call : calls) n += call == route;
  return n;
}

std::string listed(const std::vector<std::string>& calls) {
  std::string out;
  for (const std::string& call : calls) out += call + "\n";
  return out;
}

void readyUnit(AgentBench& bench) {
  const Candidate golden("update-golden");
  REQUIRE(bench.world.images.put(Which::kGolden, bench::Slot{0}, golden) == bench::StoreError::kNone);
  bench.world.chip->installOnChip(golden);
  bench.world.chip->radioBoots();
  bench.modemWorks();
}

void bootAfterTheRestart(AgentBench& bench) {
  bench.world.own.reboot();
  bench.boot(interfaces::WokeBy::kNotFromSleep, core::health::ResetReason::kSoftware);
  bench.v().begin();
}

void imageOffered(AgentBench& bench, const Candidate& image) {
  bench::serveRelease(bench.world.http.server, image, bench::kBase, nullptr, nullptr, nullptr, true);
  bench.server().queue(
      bench::ownJob(21, agent::kOfferType, bench::offerPayload(image, agent::kProductWalter)).json());
  (void)bench.oneWake();
  REQUIRE(bench::member(bench::objectOf(bench.lastResult(21), "data"), "stored") == "true");
}

// Offered by job 21, applied by job 22, and the trial image booted owing job 22's result; the
// server's list of calls begins here, with a job for the wake to claim.
void onTrialOwingAResult(AgentBench& bench) {
  readyUnit(bench);
  const Candidate image("self-a");
  imageOffered(bench, image);
  bench.server().queue(
      bench::ownJob(22, agent::kApplyType,
                    bench::applyPayload(bench::sha256Hex(image.file), agent::kProductWalter))
          .json());
  (void)bench.oneWake();
  REQUIRE(bench.v().restart.asked == 1);
  REQUIRE(bench.half().firmware.resultOwed());
  bootAfterTheRestart(bench);
  REQUIRE(bench.v().self.onTrial());
  bench.server().queue(bench::ownJob(31, agent::kStateType, "{}").json());
  bench.server().calls.clear();
}

// The radio stops answering at the wake's first heartbeat and says HELLO again while the claim is
// out: the first pass's steps cannot end the trial, the ones behind the library's wake can.
void theRadioAnswersDuringTheClaim(AgentBench& bench, std::function<void(const std::string&)> also = nullptr) {
  bench.server().on_call = [&bench, also](const std::string& path) {
    if (path == kHeartbeat && countOf(bench.server().calls, kClaim) == 0) bench.world.rak.deaf = true;
    if (path == kClaim) bench.world.rak.deaf = false;
    if (also) also(path);
  };
}

// ... and the trial the exchange leaves open: the wake's heartbeat is refused once, so the exchange
// is over with nothing asked behind it, and the one the trial asks for at step 9 is answered.
void theFirstHeartbeatFails(AgentBench& bench) { bench.server().failNextOn("/heartbeat", 503, 1); }

// The result is with the server, once, from this wake - and the wake after posts none.
void postedOnceAndNotAgain(AgentBench& bench) {
  CHECK(bench.v().self.status().state == upd::SelfState::kConfirmed);
  CHECK(countOf(bench.server().calls, kResultOf22) == 1);
  REQUIRE(bench.server().results[22].size() == 1);
  CHECK(bench::member(bench::objectOf(bench.lastResult(22), "data"), "outcome") == "committed");
  CHECK_FALSE(bench.half().firmware.resultOwed());

  bench.server().calls.clear();
  (void)bench.oneWake();
  INFO(listed(bench.server().calls));
  CHECK(countOf(bench.server().calls, kResultOf22) == 0);
  // ... and it owes nothing, so it makes no first pass either.
  CHECK(countOf(bench.server().calls, kHeartbeat) == 1);
  CHECK(bench.server().results[22].size() == 1);
}

// The wake after a late post that did not go: third call, taken, and then nothing is owed.
void goesThirdInTheNextWake(AgentBench& bench) {
  bench.server().calls.clear();
  (void)bench.oneWake();
  const std::vector<std::string>& calls = bench.server().calls;
  INFO(listed(calls));
  REQUIRE(placeOf(calls, kHeartbeat) >= 0);
  CHECK(placeOf(calls, kResultOf22) == placeOf(calls, kHeartbeat) + 1);
  CHECK(countOf(calls, kResultOf22) == 1);
  CHECK(bench.server().results[22].size() == 1);
  CHECK_FALSE(bench.half().firmware.resultOwed());
}

}  // namespace

TEST_CASE("a trial confirmed after the heartbeat was answered posts its result in that wake, and the next wake posts none") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater);
  onTrialOwingAResult(bench);
  theRadioAnswersDuringTheClaim(bench);

  (void)bench.v().run();
  const std::vector<std::string>& calls = bench.server().calls;
  INFO(listed(calls));
  // Nothing was owed when the first heartbeat was answered, so the claim was made before the post
  // - and the claim named the job, so the server did not hand it out again.
  REQUIRE(placeOf(calls, kClaim) >= 0);
  CHECK(placeOf(calls, kResultOf22) > placeOf(calls, kClaim));
  CHECK(calls.back() == kResultOf22);
  REQUIRE_FALSE(bench.server().claim_bodies.empty());
  CHECK(bench.server().claim_bodies.back().find("\"holding\":[22]") != std::string::npos);
  postedOnceAndNotAgain(bench);
}

TEST_CASE("a trial confirmed at step 9 posts its result in that wake, and the next wake posts none") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater);
  onTrialOwingAResult(bench);
  theFirstHeartbeatFails(bench);

  const core::cycle::Pass& pass = bench.v().run();
  INFO(listed(bench.server().calls));
  // It was step 9's: the exchange had failed, and nothing was claimed in this wake.
  CHECK(pass.exchanged == interfaces::Exchanged::kFailed);
  CHECK(pass.ending == core::cycle::Ending::kSlept);
  CHECK(countOf(bench.server().calls, kHeartbeat) == 2);
  CHECK(countOf(bench.server().calls, kClaim) == 0);
  CHECK(bench.server().calls.back() == kResultOf22);
  CHECK_FALSE(bench.world.http.socket.isOpen());
  postedOnceAndNotAgain(bench);
}

TEST_CASE("a late post the server refuses is not tried twice in its wake, and goes third in the next") {
  for (bool at_step_9 : {false, true}) {
    CAPTURE(at_step_9);
    sim::QuietRepeater repeater;
    AgentBench bench(&repeater);
    onTrialOwingAResult(bench);
    if (at_step_9) {
      theFirstHeartbeatFails(bench);
    } else {
      theRadioAnswersDuringTheClaim(bench);
    }
    // Job 31's own result is taken before it; the refusal is for the one that comes late.
    bool seen = false;
    const std::function<void(const std::string&)> before = bench.server().on_call;
    bench.server().on_call = [&bench, &seen, before](const std::string& path) {
      if (path == kResultOf22 && !seen) {
        seen = true;
        bench.server().failResults(503, 1);
      }
      if (before) before(path);
    };

    (void)bench.v().run();
    INFO(listed(bench.server().calls));
    CHECK(bench.v().self.status().state == upd::SelfState::kConfirmed);
    CHECK(countOf(bench.server().calls, kResultOf22) == 1);
    CHECK(bench.server().results[22].empty());
    CHECK(bench.half().firmware.resultOwed());
    goesThirdInTheNextWake(bench);
  }
}

TEST_CASE("a late post behind a receive that was not answered is not made, and goes third in the next wake") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater);
  onTrialOwingAResult(bench);
  // An advert to post, and the `observations` receive the library gives up on: since task p24-01
  // nothing more is asked of the modem in that boot.
  sim::SimRak::Advert advert;
  advert.pubkey.assign(32, 0xA1);
  advert.age_s = 30;
  advert.snr_q4 = 21;
  advert.rssi = -91;
  advert.path_len = 0;
  advert.app_data = {0x82, 'R', 'i', 's'};
  bench.world.simrak->observations.push_back(advert);
  theRadioAnswersDuringTheClaim(bench, [&bench](const std::string& path) {
    if (path == kObservations) {
      bench.world.modem.library.unanswered = "socketReceive";
      bench.world.modem.library.unanswered_after = 0;
    }
  });

  (void)bench.v().run();
  INFO(listed(bench.server().calls));
  REQUIRE(placeOf(bench.server().calls, kObservations) >= 0);
  CHECK(bench.world.modem.library.left_unanswered == 1);
  CHECK(bench.v().self.status().state == upd::SelfState::kConfirmed);
  CHECK(countOf(bench.server().calls, kResultOf22) == 0);
  CHECK(bench.half().firmware.resultOwed());
  bench.server().on_call = nullptr;
  bench.world.modem.library.unanswered = nullptr;
  goesThirdInTheNextWake(bench);
}

TEST_CASE("a trial switched to at the console owes the server nothing, however late it ends") {
  for (bool at_step_9 : {false, true}) {
    CAPTURE(at_step_9);
    sim::QuietRepeater repeater;
    AgentBench bench(&repeater);
    readyUnit(bench);
    imageOffered(bench, Candidate("self-a"));
    upd::SwitchRequest request{};
    // The switch looks at the battery, which is read off the link.
    (void)bench.v().link.hello();
    upd::BatteryReading reading;
    REQUIRE(bench.v().battery.read(&reading));
    REQUIRE(bench.v().self.switchNow(request) == upd::SelfReason::kNone);
    bootAfterTheRestart(bench);
    REQUIRE(bench.v().self.onTrial());
    bench.server().queue(bench::ownJob(31, agent::kStateType, "{}").json());
    bench.server().calls.clear();
    if (at_step_9) {
      theFirstHeartbeatFails(bench);
    } else {
      theRadioAnswersDuringTheClaim(bench);
    }
    (void)bench.v().run();
    INFO(listed(bench.server().calls));
    CHECK(bench.v().self.status().state == upd::SelfState::kConfirmed);
    int results = 0;
    for (const std::string& call : bench.server().calls) {
      results += call.find("/result") != std::string::npos && call.find("/31/") == std::string::npos;
    }
    CHECK(results == 0);
  }
}
