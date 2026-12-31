// What the modem said in the newest failed call, on the unit (task p15-02).
//
// `host_test/core/net/test_call_record.cpp` is the record itself - what it holds, how it is packed,
// how it is printed. This is the other half: the record on a whole Walter, through a wake whose
// call fails the way the unit in service fails one, so that
//
//   * `agent calls` prints it under its list, and the report's `calls` section with it;
//   * it is still there after a sleep, after a restart and after a power cut - one value of the
//     settings store, as the list beside it is;
//   * a call answered 2xx afterwards leaves the kept record the failed one's;
//   * and no byte the server or this board sent is in any line of it (spec/SYSTEM.md S-12).
//
// The shape scripted here is 8 November's, as a board on this firmware meets it: the request goes
// out whole, the modem has nothing for the three asks a silent connection is given, a ring
// announces the answer, the read for it goes unanswered for the library's whole 30 seconds, and the
// close arrives meanwhile (`sim/fake_tls_socket.h`, and
// `tasks/phase-10/FOLLOWUPS.md` for the readings this is built from).
#include <doctest.h>

#include <string>

#include "agent/agent_bench.h"
#include "core/net/call_record.h"
#include "walter_agent/call_log.h"

using bench::AgentBench;

namespace {

bool has(const std::string& text, const std::string& what) {
  return text.find(what) != std::string::npos;
}

// Where the **second** block of `agent calls` begins (task p15-07): the latest call of this boot
// that was answered, or the line saying none has been.
std::size_t answeredAt(const std::string& said) {
  const std::size_t worked = said.find("  what the modem said in the latest call that was answered");
  const std::size_t none = said.find("  no call has been answered in this boot");
  return worked < none ? worked : none;  // npos is the largest of the two
}

// The kept record's own lines of `agent calls`: from the line that names it to where the block
// under it begins. The lines above it count what *this boot* recorded and wrote, and a boot that
// recorded nothing is what two of the cases below are about.
std::string receivingOf(const std::string& said) {
  const std::size_t at = said.find("  what the modem said in it");
  if (at == std::string::npos) return std::string();
  const std::size_t end = answeredAt(said);
  return end == std::string::npos ? said.substr(at) : said.substr(at, end - at);
}

// The modem of 8 November, on every connection this socket makes.
void theStallFromNowOn(AgentBench& bench) {
  sim::FakeTlsSocket& socket = bench.world.http.socket;
  socket.modem_reads = true;
  socket.loses_the_ok = true;
  socket.first_arrival_ms = 3200;    // past three asks a second apart (core/net/announced_reads.h)
  socket.close_gap_ms = 500;
  // ... the close of a server that says `Connection: close`, as meshmaster.dk's answers did on
  // 8 November: since task p26-02 a bench has to ask for that server.
  bench.world.http.server.keeps_connections = false;
}

void theModemBehavesAgain(AgentBench& bench) {
  sim::FakeTlsSocket& socket = bench.world.http.socket;
  socket.loses_the_ok = false;
  socket.first_arrival_ms = 240;
}

// The answer the modem announced and the board asked for whole: the length of the one read that
// was not answered, in the first wake of a case.
std::string lostBytes(AgentBench& bench) {
  for (const sim::FakeTlsSocket::Read& read : bench.world.http.socket.reads) {
    if (read.unanswered) return std::to_string(read.asked);
  }
  FAIL("no read of this bench went unanswered");
  return std::string();
}

}  // namespace

TEST_CASE("agent calls says what the modem said in the newest failed call") {
  AgentBench bench(nullptr, false);
  bench.modemWorks();
  theStallFromNowOn(bench);
  (void)bench.oneWake();

  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  // The list is still the list: a call that did not come back 2xx, with nothing answered.
  CHECK(has(said, "did not come back 2xx"));
  // Since task p24-01 a command the library gave up on is the last thing asked of the modem in
  // that boot, and the call it happened in says so; the calls after it say the same and ask
  // nothing, so the record under the list stays the one of the call the modem went silent in.
  CHECK(has(said, "nothing answered, the modem did not answer a call and was reset by its line"));
  CHECK(bench.world.modem_line.pulses == 1);
  // And under it, what the modem said in it - which nothing of this firmware could say before.
  const std::string record = receivingOf(said);
  REQUIRE_FALSE(record.empty());
  CHECK(has(record, "what the modem said in it (config)"));
  CHECK(has(record, "on socket "));
  CHECK(has(record, "bytes sent"));
  CHECK(has(record, "3 receives answered \"nothing buffered yet\""));
  const std::string lost = lostBytes(bench);
  CHECK(has(record, "a ring: the modem announced " + lost + " bytes"));
  CHECK(has(record, "a receive failed after 30000 ms"));
  CHECK(has(record, "nothing answered, the library gave up on the command"));
  CHECK(has(record, "it asked for " + lost + " bytes, with " + lost +
                        " announced and not yet read; the library's response held a receive's "
                        "answer counting " + lost + " bytes"));
  CHECK(has(record, "the other end closed"));
  // And nothing after the failed receive: one command, and the call is given up (task p15-05).
  CHECK_FALSE(has(record, "asked again"));

  // Not a byte of what the server or this board sent: the token, the host, the route, the body.
  CHECK_FALSE(has(record, "Bearer"));
  CHECK_FALSE(has(record, bench.v().settings.serverToken()));
  CHECK_FALSE(has(record, "/agent/v1/"));
  CHECK_FALSE(has(record, "{"));
  CHECK_FALSE(has(record, "\"ok\""));

  // One value of the store, under a key of its own.
  CHECK(bench.world.kv.has(core::net::kCallRecordKey));

  // **A sleep.** The next boot reads it back out of the store, with nothing of its own recorded.
  bench.boot();
  bench.v().begin();
  const std::string after_sleep = receivingOf(bench.v().runLine("agent calls"));
  CHECK(after_sleep == record);

  // **A restart**, which is a boot that did not come from sleep.
  bench.boot(interfaces::WokeBy::kNotFromSleep, core::health::ResetReason::kSoftware);
  bench.v().begin();
  CHECK(receivingOf(bench.v().runLine("agent calls")) == record);

  // **A power cut**, which takes RTC memory and leaves the settings store - which is why this is
  // not in RTC memory, and RTC memory has no slot left for it either.
  bench.world.powerCut();
  bench.boot(interfaces::WokeBy::kNotFromSleep, core::health::ResetReason::kPowerOn);
  bench.v().begin();
  CHECK(receivingOf(bench.v().runLine("agent calls")) == record);
}

TEST_CASE("a call answered 2xx after a failed one leaves the kept record the failed one's") {
  AgentBench bench(nullptr, false);
  bench.modemWorks();
  theStallFromNowOn(bench);
  (void)bench.oneWake();
  const std::string failed = receivingOf(bench.v().runLine("agent calls"));
  REQUIRE_FALSE(failed.empty());
  const std::string stored_then = bench.world.kv.raw(core::net::kCallRecordKey);
  REQUIRE_FALSE(stored_then.empty());

  // The modem answers again, and a wake goes through.
  theModemBehavesAgain(bench);
  (void)bench.oneWake();
  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  // Nothing of the good wake is in the record: it is the failed call's, to the character.
  CHECK(receivingOf(said) == failed);
  CHECK(has(failed, "a receive failed after 30000 ms"));
  // And the value itself was not rewritten: byte for byte what the failed call left there, so a
  // wake whose calls all came back 2xx spent no flash on this key.
  CHECK(bench.world.kv.raw(core::net::kCallRecordKey) == stored_then);
}

TEST_CASE("the report's `calls` section carries the record, inside the section's bytes") {
  AgentBench bench(nullptr, false);
  bench.modemWorks();
  theStallFromNowOn(bench);
  (void)bench.oneWake();
  // The modem answers again, so that the wake which claims the report gets through.
  theModemBehavesAgain(bench);
  bench.server().queue(
      bench::ownJob(28399, agent::kReportType, "{\"sections\":[\"calls\"]}").json());
  (void)bench.oneWake();

  const std::string data = bench.lastData(28399);
  REQUIRE_FALSE(data.empty());
  INFO(data);
  CHECK(has(data, "\"name\":\"calls\""));
  CHECK(has(data, "\"unknown\":[]"));
  // The section is the lines of `agent calls`, the record among them - and whole: a section cut
  // because the result was full is named `cut`, and this one is not.
  CHECK(has(data, "agent calls: "));
  CHECK(has(data, "what the modem said in it"));
  CHECK(has(data, "a ring: the modem announced " + lostBytes(bench) + " bytes"));
  CHECK(has(data, "a receive failed after 30000 ms"));
  CHECK(has(data, "\"cut\":false"));
  CHECK_FALSE(has(data, "Bearer"));
}

TEST_CASE("a unit whose calls have all come back 2xx says there is no record yet") {
  AgentBench bench(nullptr, false);
  bench.modemWorks();
  (void)bench.oneWake();
  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  CHECK(has(said, "no call has failed since the list began"));
  CHECK_FALSE(bench.world.kv.has(core::net::kCallRecordKey));
  // The kept record is not read in that case: there is no entry for it to belong to, and a line
  // about a record nobody has is noise.
  CHECK(receivingOf(said).empty());
  // What there **is** since task p15-07: the latest call of this boot that was answered, which on
  // this wake is every call it made.
  CHECK(has(said, "what the modem said in the latest call that was answered"));
}

TEST_CASE("forgetting the list forgets the record with it") {
  AgentBench bench(nullptr, false);
  bench.modemWorks();
  theStallFromNowOn(bench);
  (void)bench.oneWake();
  REQUIRE(bench.world.kv.has(core::net::kCallRecordKey));

  bench.half().calls.forget();
  CHECK_FALSE(bench.world.kv.has(core::net::kCallRecordKey));
  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  CHECK(has(said, "no call has failed since the list began"));
}
