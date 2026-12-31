// One connection for a wake's calls, on a whole Walter (task p26-02).
//
// `host_test/core/net/test_one_connection.cpp` is the transport: when a connection is kept, when
// it is not trusted, what a call on one that had gone costs. This is the wake around it:
//
//   * an ordinary wake's calls - config, heartbeat, claim, a result, the observations - open
//     **one** connection on the modelled modem, where the same wake against a server that closes
//     after every answer opens one a call;
//   * the connection is closed from this end before the sleep and before the modem is taken
//     down (every wake of every test is held to both by the bench itself,
//     `host_test/core/cycle/wake_bench.h`), before the restart of an apply, before a radio's
//     update and before every step of a session;
//   * a kept connection the modem said was closed costs nothing and is no failed call;
//   * and `agent calls` says how many connections the calls went over, and of a call made again
//     that it was.
#include <doctest.h>

#include <string>
#include <vector>

#include "agent/agent_bench.h"
#include "agent/session_job.h"
#include "fixtures/manifest_files.h"
#include "sim/quiet_repeater.h"

using bench::AgentBench;
using bench::Candidate;
using bench::SessionJob;
using bench::SlowFlash;
using core::cycle::Pass;
using core::image::Which;
using interfaces::HttpConnections;

namespace {

const char kObservations[] = "/agent/v1/observations";

bool holds(const std::string& text, const std::string& what) {
  return text.find(what) != std::string::npos;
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

// What one wake did with its connections: the calls the server took, and the handshakes.
struct Counted {
  std::size_t calls = 0;
  int opens = 0;
  int hang_ups = 0;
  std::uint64_t awake_ms = 0;
};

// An ordinary wake of a unit in service, with a job to claim and adverts to post: the calls of
// `docs/cycle.md`'s order. The first wake of the bench is a power-on and is not the one counted.
Counted anOrdinaryWake(bool server_keeps, bool modelled_modem) {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater, false);
  bench.modemWorks();
  bench.world.http.server.keeps_connections = server_keeps;
  sim::FakeTlsSocket& socket = bench.world.http.socket;
  if (modelled_modem) {
    socket.modem_reads = true;
    socket.unanswered_beyond_announced = true;
  }
  (void)bench.oneWake();

  advertsWaiting(bench);
  bench.server().queue(bench::ownJob(31, agent::kStateType, "{}").json());
  const std::size_t calls_before = bench.server().calls.size();
  const int opens_before = socket.opens;
  const int hang_ups_before = socket.hang_ups;
  const Pass& pass = bench.oneWake();
  Counted c;
  c.calls = bench.server().calls.size() - calls_before;
  c.opens = socket.opens - opens_before;
  c.hang_ups = socket.hang_ups - hang_ups_before;
  c.awake_ms = pass.spent_ms;
  CHECK(pass.ending == core::cycle::Ending::kSlept);
  CHECK_FALSE(bench.lastResult(31).empty());
  CHECK(bench.server().batches.size() >= 1);
  CHECK_FALSE(socket.isOpen());
  // Nothing went wrong on the way: no call failed, none was made again, the door stayed open.
  CHECK(bench.world.http.http.connections().made_again == 0u);
  CHECK(bench.world.modem.library.left_unanswered == 0);
  CHECK(holds(bench.v().runLine("agent calls"), "no call has failed since the list began"));
  // And no request of the wake said `Connection: close`.
  for (const sim::SeenRequest& seen : bench.world.http.server.requests) CHECK_FALSE(seen.has("Connection"));
  if (modelled_modem) {
    for (const sim::FakeTlsSocket::Read& read : socket.reads) {
      CAPTURE(read.connection);
      CAPTURE(read.at_ms);
      CHECK(read.asked <= read.held);
      CHECK_FALSE(read.unanswered);
    }
  }
  return c;
}

// A unit ready for an update: the golden image on the chip and in the store, a modem that works.
void readyUnit(AgentBench& bench) {
  const Candidate golden("update-golden");
  REQUIRE(bench.world.images.put(Which::kGolden, bench::Slot{0}, golden) == bench::StoreError::kNone);
  bench.world.chip->installOnChip(golden);
  bench.world.chip->radioBoots();
  bench.modemWorks();
}

}  // namespace

TEST_CASE("an ordinary wake's calls open one connection, however many the wake makes") {
  for (bool modelled_modem : {true, false}) {
    CAPTURE(modelled_modem);
    const Counted kept = anOrdinaryWake(true, modelled_modem);
    CHECK(kept.calls >= 5u);  // config or heartbeat, claim, a result, the observations...
    CHECK(kept.opens == 1);
    CHECK(kept.hang_ups == 1);  // ... and closed from this end, once, before the sleep

    // The same wake against a server that says `Connection: close` in every answer: a handshake
    // a call, as every wake before this task - and nothing else about the wake is different.
    const Counted closed = anOrdinaryWake(false, modelled_modem);
    CHECK(closed.calls == kept.calls);
    CHECK(closed.opens == static_cast<int>(closed.calls));
    CHECK(closed.hang_ups == 0);
    MESSAGE("an ordinary wake, " << std::string(modelled_modem ? "the modelled modem: " : "the quoted modem: ")
            << kept.calls << " calls, 1 connection and " << kept.awake_ms << " ms awake; with a server that closes, "
            << closed.opens << " connections and " << closed.awake_ms << " ms awake");
    CHECK(kept.awake_ms < closed.awake_ms);
  }
}

TEST_CASE("the connection is closed before the sleep, and before the modem is taken down") {
  // The bench checks both at every sleep and every take-down of every test (wake_bench.h); here
  // it is shown that the check has something to see - the connection *was* open after the wake's
  // last call, and this end closed it.
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater, false);
  bench.modemWorks();
  sim::FakeTlsSocket& socket = bench.world.http.socket;
  int open_at_the_last_call = 0;
  bench.server().on_call = [&](const std::string&) { open_at_the_last_call = socket.isOpen() ? 1 : 0; };
  bool open_at_take_down = true;
  int closes_at_take_down = -1;
  const std::function<void()> held = bench.world.modem.on_take_down;
  bench.world.modem.on_take_down = [&] {
    open_at_take_down = socket.isOpen();
    closes_at_take_down = socket.closes;
    if (held) held();
  };
  const Pass& pass = bench.oneWake();
  CHECK(pass.ending == core::cycle::Ending::kSlept);
  CHECK(open_at_the_last_call == 1);
  CHECK_FALSE(open_at_take_down);
  CHECK(closes_at_take_down == 1);
  CHECK(socket.hang_ups == 1);
  CHECK(socket.closes == 1);
  REQUIRE(socket.spans.size() == 1);
  CHECK_FALSE(socket.spans[0].open);
  // The modem was asked to close it (`AT+SQNSH`) and answered: nothing was left unanswered and
  // nothing is owed by the socket's id for the next wake to wait on.
  CHECK(bench.world.modem.library.left_unanswered == 0);
  CHECK_FALSE(socket.rotation().owes(socket.socket_ids[0]));
  CHECK(bench.world.modem.take_downs >= 1);

  // The next wake opens its own: nothing is kept across a sleep.
  (void)bench.oneWake();
  CHECK(socket.opens == 2);
  CHECK(socket.rotation().owedWaits() == 0u);
}

TEST_CASE("the connection is closed before the restart of an apply") {
  AgentBench bench;
  readyUnit(bench);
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

  sim::FakeTlsSocket& socket = bench.world.http.socket;
  bench.boot();
  int open_at_the_restart = -1;
  int opens_at_the_restart = 0;
  const int opens_before = socket.opens;
  bench.v().restart.on_restart = [&] {
    if (open_at_the_restart < 0) {
      open_at_the_restart = socket.isOpen() ? 1 : 0;
      opens_at_the_restart = socket.opens;
    }
  };
  bench.v().begin();
  (void)bench.v().run();
  REQUIRE(bench.v().restart.asked == 1);
  CHECK(open_at_the_restart == 0);
  // And there was one to close: the claim of this wake went over a connection.
  CHECK(opens_at_the_restart > opens_before);
  CHECK(socket.hang_ups >= 1);
}

TEST_CASE("the connection is closed before a radio's update: none is open while the chip is flashed") {
  AgentBench bench;
  readyUnit(bench);
  const Candidate candidate("update-candidate");
  REQUIRE(bench.world.images.put(Which::kCandidate, bench::Slot{0}, candidate) == bench::StoreError::kNone);
  bench.server().queue(
      bench::ownJob(31, agent::kApplyType, bench::applyPayload(bench::sha256Hex(candidate.file))).json());
  SlowFlash slow(bench.world.clock, 60000);
  sim::FakeTlsSocket& socket = bench.world.http.socket;

  bench.boot();
  bench.v().update.setProgress(&slow);
  bench.v().begin();
  const Pass& pass = bench.v().run();
  CHECK(pass.carried == interfaces::Ask::kUpdateRadio);
  REQUIRE(slow.flashes() == 1);
  CHECK(bench::member(bench.lastResult(31), "outcome") == "ok");

  // No connection through the minute of the flash - and there were connections on both sides of
  // it, the lease's extension before and the result after.
  CHECK_FALSE(socket.openDuring(slow.began_ms[0], slow.ended_ms[0]));
  bool one_before = false;
  bool one_after = false;
  for (const sim::FakeTlsSocket::Span& span : socket.spans) {
    CHECK_FALSE(span.open);
    if (span.to_ms <= slow.began_ms[0]) one_before = true;
    if (span.from_ms >= slow.ended_ms[0]) one_after = true;
  }
  CHECK(one_before);
  CHECK(one_after);
  // Every one of them closed from this end: the server would have kept each.
  CHECK(socket.hang_ups == static_cast<int>(socket.spans.size()));
  // The steps of an update are many and the calls between them few: the apply opened a handful
  // of connections and not one a call.
  const HttpConnections c = bench.world.http.http.connections();
  MESSAGE("an apply of the radio: " << c.calls << " calls over " << c.opened << " connections");
  CHECK(c.opened < c.calls);
  CHECK(c.made_again == 0u);
}

TEST_CASE("the connection is closed before every step of a session: none is open while a step is listened to") {
  SessionJob unit;
  bench::Answer three;
  three.lines = 3;
  three.line_bytes = 200;
  unit.scripted.answers["stat"] = three;
  unit.scripted.answers["sweep"] = three;
  unit.server().queue(bench::ownJob(41, agent::kSessionType,
                                    bench::sessionPayload({{"stat", 30}, {"sweep", 30}}))
                          .json());
  const Pass& pass = unit.oneWake();
  INFO(unit.v().out.text);
  CHECK(pass.ending == core::cycle::Ending::kSlept);
  CHECK(bench::member(unit.lastResult(41), "outcome") == "ok");
  // The bench asked at every wait of the firmware inside a step (session_job.h), and there were
  // such waits to ask at.
  CHECK(unit.waits_in_a_step > 0);
  CHECK(unit.waits_with_a_connection == 0);
  CHECK(unit.calls_in_a_step.empty());
  // The lines of each step were posted between the steps, so connections were opened after the
  // first step and closed again before the second.
  const sim::FakeTlsSocket& socket = unit.world.http.socket;
  CHECK(unit.posts(41).size() == 2);
  CHECK(socket.spans.size() >= 3);
  CHECK(socket.hang_ups == static_cast<int>(socket.spans.size()));
  CHECK(unit.world.http.http.connections().made_again == 0u);
}

TEST_CASE("a kept connection the modem said was closed, in a wake: the next call opens a new one and no failed call is recorded") {
  AgentBench bench;
  readyUnit(bench);
  (void)bench.oneWake();
  sim::FakeTlsSocket& socket = bench.world.http.socket;
  // A power cycle of the radio takes five seconds between the claim and the job's result, and
  // this server closes a connection nothing was asked on for three: by the time the result is
  // posted the connection has been closed, and the modem said so.
  socket.server_idle_close_ms = 3000;
  bench.server().queue(bench::ownJob(31, agent::kPowerCycleType, bench::powerCyclePayload(5)).json());
  const HttpConnections before = bench.world.http.http.connections();
  bench.boot();
  bench.v().pins.on_kill_cycle = [&bench] { bench.world.rak.restart(false); };
  bench.v().begin();
  const Pass& pass = bench.v().run();
  CHECK(pass.ending == core::cycle::Ending::kSlept);
  REQUIRE_FALSE(bench.lastResult(31).empty());
  CHECK(bench::member(bench.lastResult(31), "outcome") == "ok");

  const HttpConnections c = bench.world.http.http.connections();
  CHECK(c.found_closed == before.found_closed + 1);
  CHECK(c.made_again == 0u);
  CHECK(c.opened == before.opened + 2);
  // The result was posted once: the request went out on the new connection only.
  int results = 0;
  for (const std::string& call : bench.server().calls) results += call == "/agent/v1/jobs/31/result";
  CHECK(results == 1);
  CHECK(bench.half().calls.count() == 0u);
  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  CHECK(holds(said, "no call has failed since the list began"));
  CHECK(holds(said, "found theirs closed and opened a new one, 0 made again"));
}

TEST_CASE("agent calls: how many connections the calls went over, and a call made again says so in one line") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater, false);
  bench.modemWorks();
  (void)bench.oneWake();
  bench.alreadyHeard();
  {
    const HttpConnections c = bench.world.http.http.connections();
    const std::string said = bench.v().runLine("agent calls");
    INFO(said);
    char line[200];
    std::snprintf(line, sizeof line,
                  "  this boot: %lu call(s) to a server over %lu connection(s) opened; %lu went over a kept "
                  "connection, 0 found theirs closed and opened a new one, 0 made again\n",
                  static_cast<unsigned long>(c.calls), static_cast<unsigned long>(c.opened),
                  static_cast<unsigned long>(c.over_kept));
    CHECK(holds(said, line));
    CHECK(c.opened == 1u);
    CHECK(c.over_kept + 1 == c.calls);
  }

  // The observations post is taken by the server and never answered. It goes out on the wake's
  // kept connection, no byte of an answer comes, and it is made once more on a new connection -
  // where nothing answers it either, and that is the call's end.
  advertsWaiting(bench);
  bench.server().silenceRoute("/observations");
  const HttpConnections before = bench.world.http.http.connections();
  const int requests_before = static_cast<int>(bench.world.http.server.requests.size());
  (void)bench.oneWake();
  const HttpConnections after = bench.world.http.http.connections();
  CHECK(after.made_again == before.made_again + 1);
  int posts = 0;
  for (std::size_t i = static_cast<std::size_t>(requests_before); i < bench.world.http.server.requests.size(); ++i) {
    posts += bench.world.http.server.requests[i].path == kObservations;
  }
  CHECK(posts == 2);  // once, and once more: never a third time

  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  CHECK(holds(said, ", made again: nothing answered, "));
  CHECK(holds(said, "observations, wake "));
  CHECK(holds(said, "    made again: on the kept connection no byte of an answer came in "));
  CHECK(holds(said, "    it went over a connection opened for it\n"));
  CHECK(holds(said, "  each over a connection opened for it, unless it says \"over a kept connection\"\n"));
  // Every line whole: none ran into the console's 200 bytes.
  std::size_t from = 0;
  while (from < said.size()) {
    std::size_t end = said.find('\n', from);
    if (end == std::string::npos) end = said.size();
    CHECK(end - from < 199u);
    from = end + 1;
  }
}

TEST_CASE("a call that fails on a kept connection after a byte of its answer is listed as over a kept connection") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater, false);
  bench.modemWorks();
  (void)bench.oneWake();
  bench.alreadyHeard();
  // The second request of the next wake - its heartbeat, over the connection the config left
  // open - is cut off in the middle of its answer.
  sim::FakeTlsSocket& socket = bench.world.http.socket;
  socket.drop_at_request = socket.requests + 1;
  socket.drop_after_body_bytes = 1;
  const HttpConnections before = bench.world.http.http.connections();
  (void)bench.oneWake();
  const HttpConnections after = bench.world.http.http.connections();
  CHECK(after.made_again == before.made_again);
  REQUIRE(bench.half().calls.count() >= 1u);
  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  // (`http 200`: the head had come, and the body was cut off behind it.)
  CHECK(holds(said, "heartbeat, wake "));
  CHECK(holds(said, ", over a kept connection: http 200, but its answer was not read to its end: "
                    "the connection closed first\n"));
  CHECK(holds(said, "    it went over a connection kept from the call before it\n"));
  CHECK_FALSE(holds(said, "made again:"));
}

TEST_CASE("an observations post whose answer was lost on the kept connection is made again in the same wake, under the same id") {
  // The failure of 16 November 2026 (`test_a_batch_keeps_its_id.cpp`): the server took the batch
  // and its answer never reached this board. The post is the last call of a wake, so it goes
  // over the wake's kept connection; no byte of an answer comes; it is made once more. The
  // second copy carries the same `clientId`, which is what makes it one batch at the server
  // (meshmaster.dk's `spec/API.md`: a duplicate stores nothing) - and this wake ends with the
  // batch answered and nothing waiting.
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater, false);
  bench.modemWorks();
  advertsWaiting(bench);
  bench.server().loseTheAnswerToObservations(1);
  for (int i = 0; i < 4 && bench.server().batches.empty(); ++i) (void)bench.oneWake();

  REQUIRE(bench.server().batches.size() == 2);
  const std::string id = bench::member(bench.server().batches[0], "clientId");
  REQUIRE_FALSE(id.empty());
  CHECK(bench::member(bench.server().batches[1], "clientId") == id);
  CHECK(bench.server().batches[1] == bench.server().batches[0]);
  CHECK(bench.half().loop.pendingBatchCount() == 0u);
  CHECK(bench.world.http.http.connections().made_again == 1u);
  // Not a failed call: the list has nothing, and the count above it says what happened.
  CHECK(bench.half().calls.count() == 0u);
  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  CHECK(holds(said, "no call has failed since the list began"));
  CHECK(holds(said, ", 1 made again\n"));
}
