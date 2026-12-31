// An entry of `agent calls` with a 2xx says what failed (task p26-04).
//
// On 31 December 2026 the unit in service listed a claim as `http 200` among the calls that did not
// come back 2xx: 1500 bytes of its answer had been read and the receive for the rest was not
// answered. The status was true - the head had come - and the line read as a success filed in the
// wrong place. It now says which failure it was, from the figure the entry has always kept beside
// the status, so an entry written before this one says it too.
#include <doctest.h>

#include <cstring>
#include <string>

#include "agent/agent_bench.h"
#include "walter_agent/call_log.h"

using bench::AgentBench;
using interfaces::HttpOutcome;

namespace {

bool has(const std::string& text, const std::string& what) {
  return text.find(what) != std::string::npos;
}

// The first line of the list that has `words` in it, without its newline; empty when none has.
std::string lineWith(const std::string& said, const std::string& words) {
  const std::size_t at = said.find(words);
  if (at == std::string::npos) return std::string();
  const std::size_t begin = said.rfind('\n', at) + 1;  // npos + 1 is the first line's 0
  return said.substr(begin, said.find('\n', at) - begin);
}

}  // namespace

TEST_CASE("a claim whose answer was not read to its end is listed with its 200 and with what failed") {
  AgentBench bench(nullptr, false);
  bench.modemWorks();
  sim::FakeTlsSocket& socket = bench.world.http.socket;
  socket.modem_reads = true;
  // The claim's answer in two pieces: the first is read, the head in it, and the receive for the
  // second is the one the library gives up on.
  bench.server().on_call = [&bench, &socket](const std::string& path) {
    if (path != "/agent/v1/jobs/claim") return;
    socket.arrivals.assign(1, sim::FakeTlsSocket::Arrival{240, 300});
    bench.world.modem.library.unanswered = "socketReceive";
    bench.world.modem.library.unanswered_after = 1;
  };
  bench.server().queue(bench::ownJob(31, agent::kStateType, "{}").json());
  (void)bench.oneWake();
  REQUIRE(bench.world.modem.library.left_unanswered == 1);

  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  // (Not the newest: the calls after it in that wake asked the modem nothing and say so.)
  const std::string entry = lineWith(said, ": http 200");
  REQUIRE_FALSE(entry.empty());
  CHECK(has(entry, ". claim, wake "));
  CHECK(has(entry, ": http 200, but its answer was not read to its end: the modem did not answer a receive"));
  CHECK(entry.size() < 199);
  // And the record under the list is that call's, with the receive that came back and the one
  // that did not.
  CHECK(has(said, "what the modem said in it (claim)"));
  CHECK(has(said, "a receive returned 300 bytes"));
  CHECK(has(said, "a receive failed after "));

  // **After a sleep** the entry is read back out of the store and says the same.
  bench.boot();
  bench.v().begin();
  CHECK(lineWith(bench.v().runLine("agent calls"), ": http 200") == entry);
}

TEST_CASE("every way a 2xx can have failed is said in words, in one console line") {
  struct Row {
    HttpOutcome outcome;
    const char* words;
  };
  const Row rows[] = {
      {HttpOutcome::kOk, "http 200, but what it brought was refused"},
      {HttpOutcome::kTimeout, "http 200, but its answer was not read to its end: the deadline passed"},
      {HttpOutcome::kMalformed, "http 200, but its answer was not one this unit reads"},
      {HttpOutcome::kClosed, "http 200, but its answer was not read to its end: the connection closed first"},
      {HttpOutcome::kSinkStopped,
       "http 200, but its answer was cut off: longer than this unit takes, or refused on the way"},
      {HttpOutcome::kTooLong, "http 200, but its answer was not one this unit reads"},
      {HttpOutcome::kSocketFailed,
       "http 200, but its answer was not read to its end: the modem stopped answering for the socket"},
      {HttpOutcome::kModemUnanswered,
       "http 200, but its answer was not read to its end: the modem did not answer a receive"},
  };
  for (const Row& row : rows) {
    CAPTURE(row.words);
    AgentBench bench(nullptr, false);
    bench.boot();
    bench.v().begin();
    bench.half().calls.atWake(agent::kWakeAtMost);
    bench.half().calls.record(agent::CallKind::kObservations, 200, row.outcome, 4294967295u);
    const std::string entry = lineWith(bench.v().runLine("agent calls"), "  1. observations, ");
    INFO(entry);
    CHECK(has(entry, row.words));
    // Whole in a console line of 200 bytes, with the longest words an entry can have before it.
    CHECK(entry.size() + std::strlen(", over a kept connection") + 1 < 200);
  }

  // Any other status is what it was: the server's own no, and nothing to add to it.
  AgentBench bench(nullptr, false);
  bench.boot();
  bench.v().begin();
  bench.half().calls.record(agent::CallKind::kClaim, 503, HttpOutcome::kOk, 0);
  CHECK(has(bench.v().runLine("agent calls"), "  1. claim, wake 0, no clock then: http 503\n"));
}
