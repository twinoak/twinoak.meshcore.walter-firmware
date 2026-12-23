// A token is enough (task p20-01), on the wake bench with the scripted meshmaster.dk.
//
// **The desk on 22 December 2026.** A new Walter, flashed with a release, a cable in it. What the
// guide had a person type was five things - a name, the APN, the SIM's PIN, the server's URL and
// the token - and four of them are the same on every unit of this firmware: there is one
// MeshMaster, his SIMs want neither an APN nor a PIN, and the name is a label. So `server.url`
// has the default `https://meshmaster.dk` since this task and the one line a person types is
// `set server.token`. What this file holds is what that makes true:
//
//   the default is the server        a unit nobody has typed a URL on is on meshmaster.dk, in
//                                    `get`, in `status` and in `agent url` - and with no token it
//                                    still says nothing to anybody;
//   the token provisions it          the third condition of a self-update's trial is the token
//                                    now, not the URL: with none, no heartbeat can go out at all,
//                                    so the condition does not apply and a unit nobody has
//                                    provisioned confirms its first update instead of rolling it
//                                    back;
//   and the cable is the last step   a token typed and the cable pulled: the wake bound ends that
//                                    wake inside its minute of grace, the boot after it is a unit
//                                    on a mast, and that wake's heartbeat is the first the server
//                                    ever sees - inside ten minutes of the cable, by the host's
//                                    own clock.
#include <doctest.h>

#include <string>

#include "agent/agent_bench.h"
#include "core/settings/keys.h"
#include "fixtures/manifest_files.h"
#include "walter_agent/agent_uplink_check.h"

using bench::AgentBench;
using bench::Candidate;
using core::cycle::Pass;
using core::image::Which;
namespace power = core::power;
namespace upd = core::update;

namespace {

bool has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

// The token a person copies off meshmaster.dk, as docs/provisioning.md's session types it.
constexpr const char* kTypedToken = "mma_hRkQ2x7LpV4nT8yW1sB3dF5gH9jM0cZ";

// A unit out of the factory: the agent built, and **nothing typed**. `server.url` unset is the
// default and `server.token` unset is a unit that makes no call at all.
void nothingTyped(bench::WakeWorld& w) {
  w.kv.erase("srv_url");
  w.kv.erase("srv_token");
}

// How many heartbeats went on the wire, answered or not (test_a_trial_the_last_wake_cannot_sink's
// own counter: a scripted failure is answered before the route is reached).
int heartbeatsSent(AgentBench& bench) {
  int n = 0;
  for (const std::string& call : bench.server().calls) n += call == "/agent/v1/heartbeat";
  return n;
}

// -- what a self-update's trial needs (the helpers of test_a_trial_the_last_wake_cannot_sink) ----

void readyUnit(AgentBench& bench, const Candidate& golden) {
  REQUIRE(bench.world.images.put(Which::kGolden, bench::Slot{0}, golden) == bench::StoreError::kNone);
  bench.world.chip->installOnChip(golden);
  bench.world.chip->radioBoots();
  bench.modemWorks();
}

void primeBattery(AgentBench& bench) {
  (void)bench.v().link.hello();
  upd::BatteryReading reading;
  REQUIRE(bench.v().battery.read(&reading));
}

// The new image in the other slot, offered by the server and taken. It needs a token, because an
// offer is a job and a job is a call - which is the point: the image of a unit's first update may
// just as well have come over the cable, and then there was never a token at all.
void offerSelfImage(AgentBench& bench, const Candidate& image) {
  bench::serveRelease(bench.world.http.server, image, bench::kBase, nullptr, nullptr, nullptr, true);
  bench.server().queue(
      bench::ownJob(21, agent::kOfferType, bench::offerPayload(image, agent::kProductWalter)).json());
  (void)bench.oneWake();
  REQUIRE(bench::member(bench::objectOf(bench.lastResult(21), "data"), "stored") == "true");
  upd::SelfPayload received;
  REQUIRE(bench.v().self.received(&received));
}

}  // namespace

TEST_CASE("the third condition with no token: not configured, and a token is what opens it") {
  // The object the rule lives in (walter_agent/agent_uplink_check.h). Before this task an empty
  // host was the only way to *not applicable*; `server.url` has a default now, so the console
  // hands every unit a host and the question the condition asks is the token.
  agent::AgentUplinkCheck check;
  check.setServer(core::settings::kDefaultServerHost, 443);
  check.tokenIs(false);
  CHECK(check.check() == upd::UplinkVerdict::kNotConfigured);
  // Even after a wake that failed: with no token no heartbeat was ever posted, and *the server
  // was not reached* would be a finding about a call nobody made (task p14-05's distinction).
  check.heartbeatFailed();
  CHECK(check.check() == upd::UplinkVerdict::kNotConfigured);

  // A person types the token. Now the condition applies, and the three answers are the readings
  // of what the wake's heartbeats came to.
  check.tokenIs(true);
  CHECK(check.check() == upd::UplinkVerdict::kFailed);  // the failure above is news now
  CHECK(check.check() == upd::UplinkVerdict::kNotTried);
  check.heartbeatOk();
  CHECK(check.check() == upd::UplinkVerdict::kReached);

  // And `erase confirm` takes it away again: the unit is a unit out of the factory once more.
  check.tokenIs(false);
  CHECK(check.check() == upd::UplinkVerdict::kNotConfigured);
  // A URL this firmware cannot take apart is still the other way to it.
  check.tokenIs(true);
  check.setServer("", 443);
  CHECK(check.check() == upd::UplinkVerdict::kNotConfigured);
}

TEST_CASE("a unit with the default URL and no token makes no call") {
  AgentBench bench(nullptr, false, nothingTyped);
  bench.modemWorks();
  bench.v().begin();  // what main/ does before the wake, and what hands the seam `server.url`

  // The default is the server, everywhere a URL is printed.
  CHECK_FALSE(bench.v().settings.isSet(core::settings::Key::kServerUrl));
  CHECK(std::string(bench.v().settings.serverUrl()) == "https://meshmaster.dk");
  CHECK(std::string(bench.v().settings.serverHost()) == "meshmaster.dk");
  CHECK(has(bench.v().runLine("get server.url"), "server.url unset (https://meshmaster.dk)"));
  CHECK(has(bench.v().runLine("status"), "backend: meshmaster.dk:443"));
  const std::string url = bench.v().runLine("agent url");
  CHECK(has(url, "agent url: https://meshmaster.dk"));
  CHECK(has(url, "server.token unset"));
  CHECK(has(url, "not configured: no token, so no call is made"));

  // And nothing goes out: a whole wake, with a modem that works and a server that is there. The
  // wake says why in the one word the record, the journal's flag and `wake`'s letter come from.
  const Pass& pass = bench.oneWake();
  CHECK(pass.ending == core::cycle::Ending::kSlept);
  CHECK(pass.reached == interfaces::Reached::kNotConfigured);
  CHECK(bench.server().calls.empty());
  CHECK(heartbeatsSent(bench) == 0);
  CHECK(bench.half().server.uplinkCounters().calls == 0);
}

TEST_CASE("a trial on a unit with no token: the condition does not apply and the image confirms") {
  // The first `self apply` of a unit nobody has provisioned. Without this task's change the
  // agent's check would answer *nothing was sent* at every look of the window - no heartbeat can
  // go out with no token - and a good image would go on the bad list at the end of it.
  AgentBench bench;
  readyUnit(bench, Candidate("update-golden"));
  offerSelfImage(bench, Candidate("self-a"));
  // The image is in the other slot and this unit has no token: the state of one whose first
  // image came over the cable, and of one handed on with `erase confirm`.
  bench.world.kv.erase("srv_token");

  primeBattery(bench);
  upd::SwitchRequest request{};
  REQUIRE(bench.v().self.switchNow(request) == upd::SelfReason::kNone);
  bench.world.own.reboot();
  bench.boot(interfaces::WokeBy::kNotFromSleep, core::health::ResetReason::kSoftware);
  bench.v().begin();
  REQUIRE(bench.v().self.onTrial());
  CHECK_FALSE(bench.v().settings.isSet(core::settings::Key::kServerToken));

  const int before = heartbeatsSent(bench);
  const Pass& pass = bench.v().run();
  CHECK(pass.on_trial);
  CHECK_FALSE(bench.v().self.onTrial());
  CHECK(bench.v().self.status().state == upd::SelfState::kConfirmed);
  CHECK(bench.v().self.status().uplink == upd::Condition::kNotApplicable);
  // Confirmed on the first two, and nothing was sent to say so: there was nothing to send with.
  CHECK(heartbeatsSent(bench) == before);
}

TEST_CASE("a token typed at the cable, and the first check-in is the wake after it") {
  // A Walter with a release on it, the cable in, and one line typed. `with_chip` off: the radio
  // here answers HELLO and POWER_GET, which is the unit of §17 and not the factory RAK - what is
  // being timed is the Walter's side of the cable.
  AgentBench bench(nullptr, false, [](bench::WakeWorld& w) {
    nothingTyped(w);
    w.usb = true;  // the cable is in: a boot that finds a host runs no wake cycle
  });
  bench.modemWorks();
  bench.v().begin();
  REQUIRE(bench.duty().wake().usb_host);
  REQUIRE(bench.server().calls.empty());

  // How long the person spends at the port before typing it. Both ends of it end the same way,
  // and the second is the one the bound has already passed in.
  std::uint32_t at_the_port_s = 0;
  SUBCASE("a session of seconds") { at_the_port_s = 5; }
  SUBCASE("a session of minutes") { at_the_port_s = 8 * 60; }
  bench.world.clock.advance(static_cast<std::uint64_t>(at_the_port_s) * 1000u);
  (void)bench.duty().tick();

  const std::string said = bench.v().runLine((std::string("set server.token ") + kTypedToken).c_str());
  CHECK(has(said, "ok server.token"));
  CHECK(has(said, "the first check-in is the wake after the cable goes"));
  CHECK(!has(said, "mma_hRk"));
  // Nothing has gone out: a person at a cable is the wake, and the console sends nothing.
  CHECK(bench.server().calls.empty());

  // The cable goes.
  const std::uint64_t cable_out_ms = bench.world.clock.nowMs();
  bench.world.usb = false;
  bench.v().sleeper.usb = false;
  bool ended = false;
  for (int second = 0; second < 600 && !ended; ++second) {
    ended = bench.duty().tick();
    if (!ended) bench.world.clock.advance(1000);
  }
  REQUIRE(ended);  // the bound ended the wake, as it ends every wake with no host on the port
  CHECK(bench.v().restart.asked == 1);

  // The boot after it is a unit on a mast: no host, so main/ runs the wake cycle (main.cpp).
  bench.boot(interfaces::WokeBy::kNotFromSleep, core::health::ResetReason::kSoftware,
             core::health::Restart::kWakeOverrun);
  bench.v().begin();
  REQUIRE_FALSE(bench.duty().wake().usb_host);
  const Pass& pass = bench.v().run();
  CHECK(pass.ending == core::cycle::Ending::kSlept);
  CHECK(bench.server().heartbeats.size() == 1);
  CHECK(heartbeatsSent(bench) == 1);

  // And it was inside ten minutes of the cable going, by this host's own clock. Read off the
  // moment the server took it: the pass above ends in a sleep, and the fake sleeper has wound the
  // clock on by an hour of it by the time this line runs.
  REQUIRE(bench.server().heartbeats_at_ms.size() == 1);
  const std::uint64_t since_cable_ms = bench.server().heartbeats_at_ms[0] - cable_out_ms;
  CHECK_MESSAGE(since_cable_ms <= 10u * 60 * 1000,
                "ms from the cable to the first heartbeat: " << since_cable_ms);
  MESSAGE("a session of " << at_the_port_s << " s: the first heartbeat came "
                          << since_cable_ms / 1000u << " s after the cable went");
}
