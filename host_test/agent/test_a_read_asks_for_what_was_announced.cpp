// A read asks for what the modem announced, on a whole Walter (task p25-01).
//
// `host_test/core/net/test_announced_reads.cpp` is the loop itself - the sizes it asks for and the
// moments it asks at. This is the wake around it: the unit in service has ended its `observations`
// post in a receive nobody answered at nearly every wake since November 2026, and since v0.1.18
// that receive ends the wake's asking - the door is shut and the modem is reset by its line
// (task p24-01). So what is held here is the thing a person waits for:
//
//   * with a modem that never answers a read asking for more than it held - the reading of
//     30 December (`tasks/phase-25/README.md`) made into a modem - and every answer arriving in
//     the unit's failing shape, all but its last 5 bytes and then those 5, **the observations
//     post is answered and the door stays open**;
//   * the same wake under v0.1.18's rule fails as the unit's does, so that it is this task's
//     change that the first case passes by;
//   * and a server that says nothing costs each call its own deadline, one ask a second, with
//     the door open and the line not pulsed.
#include <doctest.h>

#include <string>
#include <vector>

#include "agent/agent_bench.h"
#include "core/net/announced_reads.h"
#include "sim/quiet_repeater.h"

using bench::AgentBench;

namespace {

bool has(const std::string& text, const std::string& what) {
  return text.find(what) != std::string::npos;
}

// An advert heard by the radio: the shape `host_test/agent/test_a_batch_keeps_its_id.cpp` uses.
sim::SimRak::Advert heard(std::uint8_t first_key_byte, const char* name) {
  sim::SimRak::Advert a;
  a.pubkey.assign(32, first_key_byte);
  a.age_s = 30;
  a.snr_q4 = 21;
  a.rssi = -91;
  a.path_len = 0;
  a.app_data.push_back(0x82);
  for (const char* c = name; *c != 0; ++c) a.app_data.push_back(static_cast<std::uint8_t>(*c));
  return a;
}

// The modem of the reading, with every answer in the unit's failing shape: the first piece
// 245 ms after the request - where v0.1.18's fifth poll is out, as it was on the unit - and the
// last 5 bytes 20 ms behind the rest.
void theModemOfTheReading(AgentBench& bench) {
  sim::FakeTlsSocket& socket = bench.world.http.socket;
  socket.modem_reads = true;
  socket.first_arrival_ms = 245;
  socket.tail_bytes = 5;
  socket.unanswered_beyond_announced = true;
}

void fiveAdvertsWaiting(AgentBench& bench) {
  for (std::uint8_t i = 0; i < 5; ++i) {
    bench.world.simrak->observations.push_back(
        heard(static_cast<std::uint8_t>(0xA0 + i), "Risskov Garden"));
  }
}

// Wake until the server has been posted a batch, or `at_most` wakes have gone by.
void wakeUntilABatch(AgentBench& bench, int at_most = 4) {
  for (int i = 0; i < at_most && bench.server().batches.empty(); ++i) (void)bench.oneWake();
}

}  // namespace

TEST_CASE("with a modem that leaves unanswered any read asking for more than it had announced, an observations post is answered and the door stays open") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater, false);
  bench.modemWorks();
  fiveAdvertsWaiting(bench);
  theModemOfTheReading(bench);

  wakeUntilABatch(bench);
  REQUIRE(bench.server().batches.size() == 1);

  // **Answered**: the batch is the server's and no longer this unit's to send again.
  CHECK(bench.half().loop.pendingBatchCount() == 0u);
  // **The door stayed open**: no call into the library went unanswered, nothing was kept from it,
  // and the modem's line was never pulsed.
  const sim::ModemLibrary& library = bench.world.modem.library;
  CHECK(library.left_unanswered == 0);
  CHECK(library.reached_after_unanswered == 0);
  CHECK(library.not_asked == 0);
  CHECK(bench.world.modem_line.pulses == 0);

  // And how: every read of every call asked for no more than the modem held, and none was asked
  // before a ring. The observations post's own reads are the last connection's, and they are its
  // two pieces - all but 5 bytes, and 5.
  const std::vector<sim::FakeTlsSocket::Read>& reads = bench.world.http.socket.reads;
  REQUIRE(reads.size() >= 2);
  for (const sim::FakeTlsSocket::Read& read : reads) {
    CAPTURE(read.connection);
    CAPTURE(read.at_ms);
    CHECK(read.asked <= read.held);
    CHECK(read.got == read.asked);
    CHECK_FALSE(read.before_a_ring);
    CHECK_FALSE(read.unanswered);
  }

  // Nothing failed, so `agent calls` has no failed call to show - and the call that worked beside
  // it has reads of its rings' own sizes and not one *nothing buffered yet*.
  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  CHECK(has(said, "no call has failed since the list began"));
  CHECK(has(said, "0 receives answered \"nothing buffered yet\""));
  CHECK(has(said, "a receive returned 5 bytes"));
  CHECK_FALSE(has(said, "a receive failed"));
}

TEST_CASE("the same wake under v0.1.18's rule: a read for 1500 meets the answer, nothing answers it, and the door is shut") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater, false);
  bench.modemWorks();
  fiveAdvertsWaiting(bench);
  theModemOfTheReading(bench);
  bench.world.http.socket.as_v0_1_18 = true;

  (void)bench.oneWake();

  const sim::ModemLibrary& library = bench.world.modem.library;
  CHECK(library.left_unanswered == 1);
  CHECK(bench.world.modem_line.pulses == 1);
  // The read that was out when the bytes arrived: for 1500, with less than that in the modem.
  const std::vector<sim::FakeTlsSocket::Read>& reads = bench.world.http.socket.reads;
  REQUIRE_FALSE(reads.empty());
  CHECK(reads.back().unanswered);
  CHECK(reads.back().asked == 1500);
  CHECK(reads.back().held < reads.back().asked);
  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  CHECK(has(said, "the modem did not answer a call and was reset by its line"));
  CHECK(has(said, "a receive failed after 30000 ms: nothing answered, the library gave up on the command"));
}

TEST_CASE("nothing announced and no close: at most one ask a second, and the call ends at its own deadline with the door open and the line not pulsed") {
  AgentBench bench(nullptr, false);
  bench.modemWorks();
  sim::FakeTlsSocket& socket = bench.world.http.socket;
  socket.modem_reads = true;
  socket.unanswered_beyond_announced = true;
  socket.stall = true;  // every request is taken and nothing ever comes back

  (void)bench.oneWake();

  // The door open and the line not pulsed: a call that nothing answers is the server's silence
  // and not the modem's, and the modem answered every command it was sent.
  const sim::ModemLibrary& library = bench.world.modem.library;
  CHECK(library.left_unanswered == 0);
  CHECK(library.not_asked == 0);
  CHECK(bench.world.modem_line.pulses == 0);

  // At most one ask a second on a connection, and none in its first second.
  const std::vector<sim::FakeTlsSocket::Read>& reads = socket.reads;
  REQUIRE_FALSE(reads.empty());
  for (std::size_t i = 0; i < reads.size(); ++i) {
    CAPTURE(i);
    CHECK(reads[i].got == 0);
    if (i == 0 || reads[i].connection != reads[i - 1].connection) {
      CHECK(reads[i].at_ms >= core::net::kUnannouncedAskMs);
    } else {
      CHECK(reads[i].at_ms - reads[i - 1].at_ms >= core::net::kUnannouncedAskMs);
    }
  }

  // Its own deadline: *nothing by the deadline*, and not a word about the modem.
  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  CHECK(has(said, "nothing answered, "));
  CHECK_FALSE(has(said, "the modem did not answer a call"));
  CHECK_FALSE(has(said, "a receive failed"));
}
