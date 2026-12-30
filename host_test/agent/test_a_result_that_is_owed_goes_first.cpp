// A result that is owed goes first (task p25-02), on the wake bench with the scripted
// meshmaster.dk, a simulated nRF52840 behind the RAK and a modem library that can leave a call
// unanswered.
//
// **30 December 2026, the unit in service on v0.1.18.** Two applies of v0.1.18 read *failed* on
// meshmaster.dk while the unit ran the image, both trials confirmed. The result a Walter's own
// apply owes was posted after the library's wake had returned, and that wake's last call is
// `observations` - whose receive the library gave up on at every wake, which since task p24-01
// ends all asking for the boot. `owed the result of the Walter's own apply, job 110139, follows
// its trial`, wake after wake.
//
// What this file holds:
//
//   a trial boot, with that fault      the apply's result is posted in that wake, and the post is
//                                      before the claim in the server's own list of calls;
//   the boot after a rollback          the same, for the old image that owes the rollback's result;
//   a wake that owes nothing           makes the calls it made before, in the order it made them:
//                                      one heartbeat, and no pass before it;
//   a result whose post fails          stays owed, and is the first thing after the heartbeat of
//                                      the next wake.
#include <doctest.h>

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
const char kConfig[] = "/agent/v1/config";
const char kResultOf22[] = "/agent/v1/jobs/22/result";
const char kResultOf31[] = "/agent/v1/jobs/31/result";

// The place of a route in the server's list of calls, from `from` on; -1 when it is not there.
int placeOf(const std::vector<std::string>& calls, const std::string& route, int from = 0) {
  for (std::size_t i = static_cast<std::size_t>(from); i < calls.size(); ++i) {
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

// An advert heard by the radio (host_test/agent/test_a_batch_keeps_its_id.cpp's shape), so that
// the wake has an `observations` post to make.
sim::SimRak::Advert heard(std::uint8_t first_key_byte) {
  sim::SimRak::Advert a;
  a.pubkey.assign(32, first_key_byte);
  a.age_s = 30;
  a.snr_q4 = 21;
  a.rssi = -91;
  a.path_len = 0;
  a.app_data.push_back(0x82);
  for (const char* c = "Risskov Garden"; *c != 0; ++c) a.app_data.push_back(static_cast<std::uint8_t>(*c));
  return a;
}

void advertsWaiting(AgentBench& bench) {
  for (std::uint8_t i = 0; i < 3; ++i) {
    bench.world.simrak->observations.push_back(heard(static_cast<std::uint8_t>(0xA0 + i)));
  }
}

// A unit ready for an update: the golden image on the chip and in the store, a modem that works.
void readyUnit(AgentBench& bench) {
  const Candidate golden("update-golden");
  REQUIRE(bench.world.images.put(Which::kGolden, bench::Slot{0}, golden) == bench::StoreError::kNone);
  bench.world.chip->installOnChip(golden);
  bench.world.chip->radioBoots();
  bench.modemWorks();
}

// The Walter's own image offered and applied by two jobs, as *Offer and apply* does it: job 21
// stores it, job 22 switches to it and leaves its result owed in the journal. The board has asked
// for its restart when this returns.
void offeredAndApplied(AgentBench& bench) {
  const Candidate image("self-a");
  bench::serveRelease(bench.world.http.server, image, bench::kBase, nullptr, nullptr, nullptr, true);
  bench.server().queue(
      bench::ownJob(21, agent::kOfferType, bench::offerPayload(image, agent::kProductWalter)).json());
  (void)bench.oneWake();
  REQUIRE(bench::member(bench::objectOf(bench.lastResult(21), "data"), "stored") == "true");
  bench.server().queue(
      bench::ownJob(22, agent::kApplyType,
                    bench::applyPayload(bench::sha256Hex(image.file), agent::kProductWalter))
          .json());
  (void)bench.oneWake();
  REQUIRE(bench.v().restart.asked == 1);
  REQUIRE(bench.lastResult(22).empty());
  REQUIRE(bench.half().firmware.resultOwed());
}

void bootAfterTheRestart(AgentBench& bench) {
  bench.world.own.reboot();
  bench.boot(interfaces::WokeBy::kNotFromSleep, core::health::ResetReason::kSoftware);
  bench.v().begin();
}

// **The unit's fault**: the receive of the `observations` post is the one the library gives up
// on. Thirty seconds, and nothing more is asked of the modem in that boot (task p24-01). The
// script names the call when the server sees the post, so every call before it is answered.
void theObservationsReceiveIsNeverAnswered(AgentBench& bench) {
  bench.server().on_call = [&bench](const std::string& path) {
    if (path == kObservations) {
      bench.world.modem.library.unanswered = "socketReceive";
      bench.world.modem.library.unanswered_after = 0;
    }
  };
}

// Something for the wake to claim, so that there is a claim for the result to come before.
void aJobWaits(AgentBench& bench, long long id = 31) {
  bench.server().queue(bench::ownJob(id, agent::kStateType, "{}").json());
}

}  // namespace

TEST_CASE("a trial boot whose observations receive is not answered posts its apply's result in that wake, and the post precedes the claim in the call log") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater);
  readyUnit(bench);
  offeredAndApplied(bench);

  bootAfterTheRestart(bench);
  REQUIRE(bench.v().self.onTrial());
  advertsWaiting(bench);
  aJobWaits(bench);
  theObservationsReceiveIsNeverAnswered(bench);
  bench.server().calls.clear();

  (void)bench.v().run();
  const std::vector<std::string>& calls = bench.server().calls;
  INFO(listed(calls));

  // The fault happened: the post reached the server, its receive was the one left unanswered, and
  // the modem was reset by its line.
  REQUIRE(placeOf(calls, kObservations) >= 0);
  CHECK(bench.world.modem.library.left_unanswered == 1);
  CHECK(bench.world.modem_line.pulses == 1);

  // The trial was confirmed and the server has the apply's result, from this wake.
  CHECK(bench.v().self.status().state == upd::SelfState::kConfirmed);
  const std::string result = bench.lastResult(22);
  REQUIRE_FALSE(result.empty());
  CHECK(bench::member(bench::objectOf(result, "data"), "outcome") == "committed");
  CHECK_FALSE(bench.half().firmware.resultOwed());

  // And where it went: straight after the first heartbeat, before the claim, the job's own result
  // and `observations`.
  const int first_heartbeat = placeOf(calls, kHeartbeat);
  const int owed = placeOf(calls, kResultOf22);
  REQUIRE(first_heartbeat >= 0);
  REQUIRE(owed >= 0);
  CHECK(owed == first_heartbeat + 1);
  REQUIRE(placeOf(calls, kClaim) >= 0);
  CHECK(owed < placeOf(calls, kClaim));
  CHECK(owed < placeOf(calls, kResultOf31));
  CHECK(owed < placeOf(calls, kObservations));
  // Nothing of this firmware's own after the call that failed: `observations` is the last.
  CHECK(calls.back() == kObservations);
  // The claim still names the job, as it did when the result went after it: a server that held
  // the lease without a result would otherwise hand the apply straight back.
  REQUIRE_FALSE(bench.server().claim_bodies.empty());
  CHECK(bench.server().claim_bodies.back().find("\"holding\":[22]") != std::string::npos);
  CHECK(bench.server().claims_handed_back == 0);
  // What it cost: one heartbeat more than a wake that owes nothing.
  CHECK(countOf(calls, kHeartbeat) == 2);
  CHECK(countOf(calls, kResultOf22) == 1);
}

TEST_CASE("the boot after a rollback, with the same fault, posts the rollback's result the same way") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater);
  readyUnit(bench);
  offeredAndApplied(bench);

  // The trial, with a server that answers nothing: rolled back for want of an uplink.
  bootAfterTheRestart(bench);
  REQUIRE(bench.v().self.onTrial());
  bench.server().failWith(503, "300");
  (void)bench.v().run();
  REQUIRE(bench.v().self.status().state == upd::SelfState::kRolledBack);
  bench.server().answerAgain();

  // The old image boots, owing the result.
  bootAfterTheRestart(bench);
  REQUIRE(bench.world.own.runningIndex() == 0);
  REQUIRE_FALSE(bench.v().self.onTrial());
  REQUIRE(bench.half().firmware.owedResultDue());
  CHECK(std::string(bench.half().backend.holdLaidAsideWhy()) == "a result is owed");
  advertsWaiting(bench);
  aJobWaits(bench);
  theObservationsReceiveIsNeverAnswered(bench);
  bench.server().calls.clear();

  (void)bench.v().run();
  const std::vector<std::string>& calls = bench.server().calls;
  INFO(listed(calls));

  REQUIRE(placeOf(calls, kObservations) >= 0);
  CHECK(bench.world.modem.library.left_unanswered == 1);

  const std::string result = bench.lastResult(22);
  REQUIRE_FALSE(result.empty());
  CHECK(bench::member(bench::objectOf(result, "data"), "outcome") == "rolledBack");
  CHECK_FALSE(bench.half().firmware.resultOwed());

  const int first_heartbeat = placeOf(calls, kHeartbeat);
  const int owed = placeOf(calls, kResultOf22);
  REQUIRE(first_heartbeat >= 0);
  REQUIRE(owed >= 0);
  CHECK(owed == first_heartbeat + 1);
  REQUIRE(placeOf(calls, kClaim) >= 0);
  CHECK(owed < placeOf(calls, kClaim));
  CHECK(owed < placeOf(calls, kObservations));
  CHECK(calls.back() == kObservations);
}

TEST_CASE("a wake that owes nothing: its call log is what it was before this task") {
  // The list below was read off `main` at 30c35cb, the commit this task branched from, by running
  // this very case there (tasks/phase-25/reports/02.md): a boot's first wake, then an ordinary one.
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater);
  readyUnit(bench);
  REQUIRE_FALSE(bench.half().firmware.resultOwed());

  advertsWaiting(bench);
  aJobWaits(bench);
  (void)bench.oneWake();
  {
    const std::vector<std::string>& calls = bench.server().calls;
    INFO(listed(calls));
    const std::vector<std::string> before = {kConfig, kHeartbeat, kClaim, kResultOf31, kObservations};
    CHECK(calls == before);
  }

  // And a wake with nothing to do at all: the config call of the boot and one heartbeat.
  bench.server().calls.clear();
  (void)bench.oneWake();
  {
    const std::vector<std::string>& calls = bench.server().calls;
    INFO(listed(calls));
    const std::vector<std::string> before = {kConfig, kHeartbeat};
    CHECK(calls == before);
  }
  CHECK(bench.world.modem.library.left_unanswered == 0);
}

TEST_CASE("a result whose post fails stays owed and is posted first at the next wake") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater);
  readyUnit(bench);
  offeredAndApplied(bench);

  // The trial boot, and a server that takes everything but a result, once.
  bootAfterTheRestart(bench);
  REQUIRE(bench.v().self.onTrial());
  aJobWaits(bench);
  bench.server().failResults(503, 1);
  bench.server().calls.clear();
  (void)bench.v().run();
  {
    const std::vector<std::string>& calls = bench.server().calls;
    INFO(listed(calls));
    CHECK(bench.v().self.status().state == upd::SelfState::kConfirmed);
    // It was tried in its place, the server refused it, and it is still owed. It was not tried a
    // second time in the wake, and the wake went on to its claim.
    const int owed = placeOf(calls, kResultOf22);
    REQUIRE(owed >= 0);
    CHECK(owed == placeOf(calls, kHeartbeat) + 1);
    CHECK(countOf(calls, kResultOf22) == 1);
    CHECK(bench.lastResult(22).empty());
    CHECK(bench.half().firmware.resultOwed());
    CHECK(bench.half().firmware.owedResultDue());
    CHECK(placeOf(calls, kClaim) > owed);
  }

  // The next wake: the first thing after its heartbeat, before its claim.
  aJobWaits(bench, 32);
  bench.server().calls.clear();
  (void)bench.oneWake();
  {
    const std::vector<std::string>& calls = bench.server().calls;
    INFO(listed(calls));
    const int first_heartbeat = placeOf(calls, kHeartbeat);
    const int owed = placeOf(calls, kResultOf22);
    REQUIRE(first_heartbeat >= 0);
    REQUIRE(owed >= 0);
    CHECK(owed == first_heartbeat + 1);
    REQUIRE(placeOf(calls, kClaim) >= 0);
    CHECK(owed < placeOf(calls, kClaim));
    const std::string result = bench.lastResult(22);
    REQUIRE_FALSE(result.empty());
    CHECK(bench::member(bench::objectOf(result, "data"), "outcome") == "committed");
    CHECK_FALSE(bench.half().firmware.resultOwed());
  }

  // And the wake after that owes nothing and makes no first pass.
  bench.server().calls.clear();
  (void)bench.oneWake();
  CHECK(countOf(bench.server().calls, kHeartbeat) == 1);
  CHECK(countOf(bench.server().calls, kResultOf22) == 0);
}

TEST_CASE("a first heartbeat that is not answered: nothing follows it, and the result stays owed") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater);
  readyUnit(bench);
  offeredAndApplied(bench);
  bootAfterTheRestart(bench);
  REQUIRE(bench.v().self.onTrial());
  bench.server().failWith(503, "300");
  aJobWaits(bench);
  bench.server().calls.clear();

  interfaces::BackendAnswer out;
  CHECK(bench.exchange(bench::knowledgeFor(core::power::Band::kPlenty), 1800, &out) ==
        interfaces::Exchanged::kFailed);
  const std::vector<std::string>& calls = bench.server().calls;
  INFO(listed(calls));
  // One heartbeat on the wire and no second pass behind it: the failure is the wake's own.
  CHECK(countOf(calls, kHeartbeat) == 1);
  CHECK(placeOf(calls, kClaim) < 0);
  CHECK(countOf(calls, kResultOf22) == 0);
  CHECK(bench.half().backend.lastReport().heartbeat == mm::StepOutcome::Failed);
  CHECK(bench.half().firmware.resultOwed());
}
